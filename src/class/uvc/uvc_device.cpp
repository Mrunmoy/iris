// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_device.cpp
/// @brief UVC camera function: request routing and isochronous frame packetizer.

#include "iris/class/uvc/uvc_device.hpp"

#include <algorithm>

namespace iris::uvc
{
namespace
{

// ── file-local ───────────────────────────────────────────────

// USB-2.0 Table 9-2: bmRequestType D6..5 type, D4..0 recipient.
constexpr uint8_t k_type_mask = 0x60U;
constexpr uint8_t k_type_class = 0x20U;
constexpr uint8_t k_recipient_mask = 0x1FU;
constexpr uint8_t k_recipient_interface = 0x01U;
constexpr uint8_t k_get_cur_request_type = 0xA1U;

// UVC 1.5 Table 4-7 bRequestErrorCode values.
constexpr uint8_t k_error_none = 0x00U;
constexpr uint8_t k_error_invalid_control = 0x06U;
constexpr uint8_t k_error_invalid_request = 0x07U;

// UVC 1.5 §4.1.2 GET_INFO: D0 supports GET.
constexpr uint8_t k_info_get_supported = 0x01U;

constexpr uint16_t k_scr_sof_mask = 0x07FFU;

} // namespace

// ── construction ─────────────────────────────────────────────

uvc_device::uvc_device(pal::device_controller& controller, const uvc_device_config& config) noexcept
    : m_controller(controller)
    , m_config(config)
    , m_negotiator(config.vs_interface, config.version)
{
}

// ── control_handler ──────────────────────────────────────────

core::result<size_t> uvc_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if ((setup.bm_request_type & k_type_mask) != k_type_class ||
        (setup.bm_request_type & k_recipient_mask) != k_recipient_interface)
    {
        return core::error::unsupported;
    }
    const uint8_t interface_number = static_cast<uint8_t>(setup.w_index & 0xFFU);
    if (interface_number == m_config.vs_interface)
    {
        // UVC 1.5 §4.3.1.1: every VS interface control (Probe, Commit, and the rejected rest)
        // is validated by the negotiator, which records the Table 4-7 code.
        const core::result<size_t> result = m_negotiator.handle_request(setup, data);
        m_error_code = m_negotiator.last_error_code();
        return result;
    }
    if (interface_number == m_config.vc_interface)
    {
        return handle_vc_request(setup, data);
    }
    return core::error::unsupported;
}

void uvc_device::on_configuration_changed(const uint8_t /*configuration_value*/) noexcept
{
    // Any configuration change closes the endpoints; outstanding payloads complete cancelled.
    m_streaming = false;
    if (!m_inflight)
    {
        finish_frame(false);
    }
}

core::error uvc_device::on_interface_changed(const uint8_t interface_number,
                                             const uint8_t alternate_setting) noexcept
{
    if (interface_number != m_config.vs_interface)
    {
        return core::error::ok;
    }
    if (alternate_setting == 0U)
    {
        // UVC 1.5 §2.4.3: alternate setting zero releases the isochronous bandwidth.
        m_streaming = false;
        if (!m_inflight)
        {
            finish_frame(false);
        }
        return core::error::ok;
    }
    // UVC 1.5 §4.3.1.1: the host commits stream parameters before selecting bandwidth.
    if (!m_negotiator.committed())
    {
        return core::error::invalid_state;
    }
    m_streaming = true;
    m_fid = false;
    m_error_flag = false;
    return core::error::ok;
}

void uvc_device::on_transfer_complete(const pal::dcd_event& event) noexcept
{
    if (!m_inflight || !(event.endpoint == m_config.vs_ep_in))
    {
        return;
    }
    m_inflight = false;
    if (!m_streaming || event.status != pal::transfer_status::completed || m_frame.empty())
    {
        finish_frame(false);
        return;
    }
    ++m_packets_sent;
    m_offset += m_chunk;
    m_chunk = 0U;
    if (m_offset >= m_frame.size())
    {
        finish_frame(true);
        return;
    }
    if (submit_next() != core::error::ok)
    {
        finish_frame(false);
    }
}

// ── streaming ────────────────────────────────────────────────

core::error uvc_device::submit_frame(const std::span<const uint8_t> frame_bytes, const uint32_t pts,
                                     const uint32_t scr_stc, const uint16_t scr_sof) noexcept
{
    if (!m_streaming)
    {
        return core::error::invalid_state;
    }
    if (!m_frame.empty() || m_inflight)
    {
        return core::error::busy;
    }
    if (frame_bytes.empty() || (scr_sof & ~k_scr_sof_mask) != 0U)
    {
        return core::error::invalid_argument;
    }
    const uint32_t max_frame = m_negotiator.commit().dw_max_video_frame_size;
    if (max_frame != 0U && frame_bytes.size() > max_frame)
    {
        return core::error::invalid_length;
    }
    m_frame = frame_bytes;
    m_offset = 0U;
    m_chunk = 0U;
    m_pts = pts;
    m_scr_stc = scr_stc;
    m_scr_sof = scr_sof;
    const core::error err = submit_next();
    if (err != core::error::ok)
    {
        m_frame = {};
        m_error_flag = false;
    }
    return err;
}

core::result<std::span<const uint8_t>> uvc_device::next_payload_packet() noexcept
{
    if (m_frame.empty() || m_offset >= m_frame.size())
    {
        return core::error::invalid_state;
    }
    payload_header header{};
    header.bm_header_info = k_header_eoh;
    if (m_fid)
    {
        header.bm_header_info |= k_header_fid;
    }
    if (m_config.include_pts)
    {
        header.bm_header_info |= k_header_pts;
        header.dw_presentation_time = m_pts;
    }
    if (m_config.include_scr)
    {
        header.bm_header_info |= k_header_scr;
        header.scr_source_time_clock = m_scr_stc;
        header.scr_sof_counter = m_scr_sof;
    }
    if (m_error_flag)
    {
        header.bm_header_info |= k_header_error;
    }
    const size_t header_length = header.header_length();
    const size_t capacity = payload_capacity();
    if (capacity <= header_length)
    {
        return core::error::invalid_length;
    }
    const size_t remaining = m_frame.size() - m_offset;
    const size_t chunk = std::min(remaining, capacity - header_length);
    // UVC 1.5 §2.4.3.3 D1: EOF marks the payload that carries the last bytes of the frame.
    if (m_config.emit_eof && chunk == remaining)
    {
        header.bm_header_info |= k_header_eof;
    }
    const core::error err = header.encode(m_packet);
    if (err != core::error::ok)
    {
        return err;
    }
    std::copy_n(m_frame.begin() + static_cast<std::ptrdiff_t>(m_offset), chunk,
                m_packet.begin() + static_cast<std::ptrdiff_t>(header_length));
    m_chunk = chunk;
    return std::span<const uint8_t>{m_packet.data(), header_length + chunk};
}

void uvc_device::flag_stream_error() noexcept
{
    m_error_flag = true;
}

// ── file-local helpers ───────────────────────────────────────

core::result<size_t> uvc_device::handle_vc_request(const usb::setup_packet& setup,
                                                   const std::span<uint8_t> data) noexcept
{
    // UVC 1.5 §4.2.1.2: interface control, entity zero, selector in wValue[15:8].
    const uint8_t entity = static_cast<uint8_t>((setup.w_index >> 8U) & 0xFFU);
    const uint8_t selector = static_cast<uint8_t>((setup.w_value >> 8U) & 0xFFU);
    if (entity != 0U || selector != k_vc_request_error_code_control ||
        (setup.w_value & 0xFFU) != 0U)
    {
        m_error_code = k_error_invalid_control;
        return core::error::stall;
    }
    if (setup.bm_request_type != k_get_cur_request_type || setup.w_length != 1U || data.empty() ||
        (setup.b_request != k_get_cur && setup.b_request != k_get_info))
    {
        m_error_code = k_error_invalid_request;
        return core::error::stall;
    }
    // Table 4-7: the control resets to "No error" after any successful request, itself included.
    data[0] = setup.b_request == k_get_cur ? m_error_code : k_info_get_supported;
    m_error_code = k_error_none;
    return size_t{1U};
}

size_t uvc_device::payload_capacity() const noexcept
{
    size_t capacity = std::min<size_t>(m_config.max_payload_bytes, k_max_payload_bytes);
    // UVC 1.5 Table 4-75: a payload transfer never exceeds the committed dwMaxPayloadTransferSize.
    const uint32_t committed = m_negotiator.commit().dw_max_payload_transfer_size;
    if (m_negotiator.committed() && committed != 0U)
    {
        capacity = std::min<size_t>(capacity, committed);
    }
    return capacity;
}

core::error uvc_device::submit_next() noexcept
{
    const core::result<std::span<const uint8_t>> packet = next_payload_packet();
    if (!packet.has_value())
    {
        return packet.err();
    }
    const core::error err = m_controller.submit_transfer(
        m_config.vs_ep_in, std::span<uint8_t>{m_packet.data(), packet.value().size()});
    if (err != core::error::ok)
    {
        m_chunk = 0U;
        return err;
    }
    m_inflight = true;
    return core::error::ok;
}

void uvc_device::finish_frame(const bool sent) noexcept
{
    if (m_frame.empty())
    {
        return;
    }
    const uint32_t bytes = static_cast<uint32_t>(m_offset);
    m_frame = {};
    m_offset = 0U;
    m_chunk = 0U;
    m_error_flag = false;
    // UVC 1.5 §2.4.3.3 D0: the next frame carries the other Frame ID, also after an abort so the
    // host can resynchronise on the toggle.
    m_fid = !m_fid;
    if (sent)
    {
        ++m_frames_sent;
    }
    if (m_listener != nullptr)
    {
        if (sent)
        {
            m_listener->on_frame_sent(bytes);
        }
        else
        {
            m_listener->on_frame_aborted(bytes);
        }
    }
}

} // namespace iris::uvc
