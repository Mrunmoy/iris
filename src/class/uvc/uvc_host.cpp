// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_host.cpp
/// @brief UVC host class driver: descriptor discovery, Probe/Commit, and frame reassembly.

#include "iris/class/uvc/uvc_host.hpp"

#include "iris/class/uvc/descriptors.hpp"
#include "iris/core/byte_order.hpp"
#include "iris/usb/ch9.hpp"

#include <algorithm>

namespace iris::uvc
{
namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr uint16_t k_bcd_uvc_11 = 0x0110U;
constexpr uint16_t k_bcd_uvc_15 = 0x0150U;

// UVC 1.5 §4.3.1.1: class request to a VideoStreaming interface.
constexpr uint8_t k_class_out_interface = 0x21U;
constexpr uint8_t k_class_in_interface = 0xA1U;
// USB-2.0 Table 9-2: standard, host-to-device, interface recipient.
constexpr uint8_t k_standard_out_interface = 0x01U;

// UVC 1.5 Table 4-75 bmHint D0: keep dwFrameInterval fixed.
constexpr uint16_t k_hint_frame_interval = 0x0001U;

// USB-2.0 Table 9-13: bmAttributes transfer type and wMaxPacketSize fields.
constexpr uint8_t k_ep_type_mask = 0x03U;
constexpr uint8_t k_ep_type_isochronous = 0x01U;
constexpr uint16_t k_mps_size_mask = 0x07FFU;
constexpr uint8_t k_mps_mult_shift = 11U;
constexpr uint16_t k_mps_mult_mask = 0x0003U;

// Descriptor sizes from UVC 1.5 Tables 3-3/3-14 and the payload Tables 3-1/3-2.
constexpr size_t k_vc_header_min = 12U;
constexpr size_t k_input_header_min = 13U;
constexpr size_t k_format_uncompressed_min = 27U;
constexpr size_t k_format_mjpeg_min = 11U;
constexpr size_t k_frame_min = 26U;
constexpr size_t k_frame_continuous = 38U;

[[nodiscard]] uint16_t read16(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    const core::result<uint16_t> value = core::load_le16(bytes, offset);
    return value.has_value() ? value.value() : uint16_t{0U};
}

[[nodiscard]] uint32_t read32(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    const core::result<uint32_t> value = core::load_le32(bytes, offset);
    return value.has_value() ? value.value() : uint32_t{0U};
}

[[nodiscard]] core::error map_status(const pal::hcd_transfer_status status) noexcept
{
    switch (status)
    {
        case pal::hcd_transfer_status::completed: return core::error::ok;
        case pal::hcd_transfer_status::stalled: return core::error::stall;
        case pal::hcd_transfer_status::cancelled: return core::error::cancelled;
        case pal::hcd_transfer_status::timeout: return core::error::timeout;
        case pal::hcd_transfer_status::crc_error: return core::error::crc_error;
        case pal::hcd_transfer_status::babble: return core::error::babble;
        case pal::hcd_transfer_status::data_toggle_error: return core::error::data_toggle_mismatch;
        case pal::hcd_transfer_status::failed: return core::error::transaction_error;
    }
    return core::error::transaction_error;
}

} // namespace

// ── class callbacks ──────────────────────────────────────────

core::error uvc_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (m_phase != phase::unbound || m_control_inflight || m_iso_inflight)
    {
        return core::error::busy;
    }
    if (binding.interface_class != k_cc_video || binding.interface_sub_class != k_sc_videocontrol)
    {
        return core::error::unsupported;
    }
    reset_discovery();
    m_vc_interface = binding.interface_number;
    const core::error err = parse_configuration(binding.config_descriptor);
    if (err != core::error::ok)
    {
        reset_discovery();
        return err;
    }
    m_binding = binding;
    m_binding.config_descriptor = {};
    m_error = core::error::ok;
    m_phase = phase::idle;
    return core::error::ok;
}

void uvc_host::on_unbound(const host::interface_binding& binding) noexcept
{
    if (m_phase == phase::unbound || binding.device_address != m_binding.device_address ||
        binding.interface_number != m_binding.interface_number)
    {
        return;
    }
    m_phase = phase::unbound;
    // Ownership returns through the (cancelled) completions; flags clear there.
    if (m_control_inflight)
    {
        const core::error err = m_host.cancel_class_transfer(m_control_handle);
        if (err != core::error::ok && err != core::error::not_found)
        {
            m_error = err;
        }
    }
    if (m_iso_inflight)
    {
        const core::error err = m_host.cancel_class_transfer(m_iso_handle);
        if (err != core::error::ok && err != core::error::not_found)
        {
            m_error = err;
        }
    }
    m_in_frame = false;
    m_buffer = {};
    m_frame_ready = false;
}

void uvc_host::on_transfer_complete(const pal::hcd_transfer_handle handle,
                                    const pal::hcd_transfer_status status,
                                    const uint32_t actual_length) noexcept
{
    if (m_control_inflight && handle == m_control_handle)
    {
        m_control_inflight = false;
        if (m_phase != phase::unbound)
        {
            on_control_complete(status, actual_length);
        }
        return;
    }
    if (m_iso_inflight && handle == m_iso_handle)
    {
        m_iso_inflight = false;
        if (m_phase == phase::streaming)
        {
            on_iso_complete(status, actual_length);
        }
    }
}

// ── streaming ────────────────────────────────────────────────

core::error uvc_host::start_stream(const uint8_t format_index, const uint8_t frame_index,
                                   const uint32_t frame_interval,
                                   const std::span<uint8_t> frame_buffer) noexcept
{
    if (m_phase != phase::idle || m_control_inflight || m_iso_inflight)
    {
        return core::error::invalid_state;
    }
    if (frame_buffer.empty() || frame_interval == 0U || format_index == 0U || frame_index == 0U)
    {
        return core::error::invalid_argument;
    }
    if (m_frame_count != 0U)
    {
        const bool known = std::any_of(
            m_frames.begin(), m_frames.begin() + static_cast<std::ptrdiff_t>(m_frame_count),
            [format_index, frame_index](const uvc_frame_info& frame)
            { return frame.format_index == format_index && frame.frame_index == frame_index; });
        if (!known)
        {
            return core::error::not_found;
        }
    }
    m_buffer = frame_buffer;
    m_in_frame = false;
    m_have_last_fid = false;
    m_frame_ready = false;
    m_drop = drop_reason::none;
    m_selected_alt = 0U;
    m_error = core::error::ok;

    // UVC 1.5 §4.3.1.1.1 (stream negotiation): SET_CUR(PROBE) carries the host's request.
    probe_commit_controls probe{};
    probe.version = m_version;
    probe.bm_hint = k_hint_frame_interval;
    probe.b_format_index = format_index;
    probe.b_frame_index = frame_index;
    probe.dw_frame_interval = frame_interval;
    probe.dw_clock_frequency = 0U;
    const core::error encoded = probe.encode(m_control_buffer);
    if (encoded != core::error::ok)
    {
        return encoded;
    }
    return submit_probe_commit(k_set_cur, k_vs_probe_control, phase::probe_set);
}

core::error uvc_host::stop_stream() noexcept
{
    if (m_phase == phase::probe_set || m_phase == phase::probe_get ||
        m_phase == phase::commit_set || m_phase == phase::select_alt || m_phase == phase::stopping)
    {
        return core::error::busy;
    }
    if (m_phase != phase::streaming)
    {
        return core::error::invalid_state;
    }
    if (m_iso_inflight)
    {
        const core::error err = m_host.cancel_class_transfer(m_iso_handle);
        if (err != core::error::ok && err != core::error::not_found)
        {
            m_error = err;
        }
    }
    m_in_frame = false;
    // UVC 1.5 §2.4.3: alternate setting zero returns the isochronous bandwidth.
    const usb::setup_packet setup{k_standard_out_interface, usb::ch9::k_request_set_interface, 0U,
                                  m_vs_interface, 0U};
    const core::error err = control(setup, phase::stopping);
    if (err != core::error::ok)
    {
        fail(err);
    }
    return err;
}

// ── discovery ────────────────────────────────────────────────

core::error uvc_host::parse_configuration(const std::span<const uint8_t> bytes) noexcept
{
    bool in_vc = false;
    bool in_vs = false;
    bool header_found = false;
    bool vs_found = false;
    uint8_t alternate = 0U;
    for (size_t offset = 0U; offset < bytes.size();)
    {
        if (bytes.size() - offset < 2U || bytes[offset] < 2U ||
            bytes[offset] > bytes.size() - offset)
        {
            return core::error::malformed;
        }
        const uint8_t length = bytes[offset];
        const std::span<const uint8_t> d = bytes.subspan(offset, length);
        offset += length;
        const uint8_t type = d[1];
        if (type == usb::ch9::k_descriptor_interface)
        {
            if (length < 9U)
            {
                return core::error::malformed;
            }
            alternate = d[3];
            in_vc = d[2] == m_vc_interface && d[5] == k_cc_video && d[6] == k_sc_videocontrol;
            in_vs = header_found && d[2] == m_vs_interface && d[5] == k_cc_video &&
                    d[6] == k_sc_videostreaming;
            vs_found = vs_found || (in_vs && alternate == 0U);
            continue;
        }
        if (type == k_cs_interface && alternate == 0U && (in_vc || in_vs))
        {
            if (length < 3U)
            {
                return core::error::malformed;
            }
            if (in_vc && d[2] == static_cast<uint8_t>(vc_subtype::header))
            {
                // UVC 1.5 Table 3-3: bcdUVC at 3, bInCollection at 11, baInterfaceNr from 12.
                if (length < k_vc_header_min || d[11] == 0U || length < k_vc_header_min + d[11])
                {
                    return core::error::malformed;
                }
                m_bcd_uvc = read16(d, 3U);
                if (m_bcd_uvc == k_bcd_uvc_11)
                {
                    m_version = uvc_version::v1_1;
                }
                else if (m_bcd_uvc == k_bcd_uvc_15)
                {
                    m_version = uvc_version::v1_5;
                }
                else
                {
                    return core::error::unsupported;
                }
                m_vs_interface = d[12];
                header_found = true;
            }
            else if (in_vs)
            {
                const core::error err = parse_vs_descriptor(d);
                if (err != core::error::ok)
                {
                    return err;
                }
            }
            continue;
        }
        if (type == usb::ch9::k_descriptor_endpoint && in_vs && alternate != 0U)
        {
            if (length < 7U)
            {
                return core::error::malformed;
            }
            const usb::endpoint_address address{d[2]};
            const bool iso = (d[3] & k_ep_type_mask) == k_ep_type_isochronous;
            const bool matches =
                !m_vs_endpoint.is_valid() || m_vs_endpoint.raw() == 0U || address == m_vs_endpoint;
            if (iso && matches && address.dir() == usb::direction::in &&
                m_alt_count < m_alts.size())
            {
                const uint16_t raw = read16(d, 4U);
                uvc_alt_setting& alt = m_alts[m_alt_count++];
                alt.alternate_setting = alternate;
                alt.endpoint = address;
                alt.max_packet_size = static_cast<uint16_t>(raw & k_mps_size_mask);
                alt.transactions_per_microframe =
                    static_cast<uint8_t>(((raw >> k_mps_mult_shift) & k_mps_mult_mask) + 1U);
                alt.interval = d[6];
            }
        }
    }
    if (!header_found || !vs_found)
    {
        return core::error::not_found;
    }
    if (m_alt_count == 0U)
    {
        // Bulk-only streaming interfaces are not handled by this isochronous driver.
        return core::error::unsupported;
    }
    return core::error::ok;
}

core::error uvc_host::parse_vs_descriptor(const std::span<const uint8_t> d) noexcept
{
    const size_t length = d.size();
    switch (static_cast<vs_subtype>(d[2]))
    {
        case vs_subtype::input_header:
            // UVC 1.5 Table 3-14: bEndpointAddress at offset 6.
            if (length < k_input_header_min)
            {
                return core::error::malformed;
            }
            m_vs_endpoint = usb::endpoint_address{d[6]};
            return core::error::ok;
        case vs_subtype::format_uncompressed:
        case vs_subtype::format_mjpeg:
        {
            const bool uncompressed = d[2] == static_cast<uint8_t>(vs_subtype::format_uncompressed);
            if (length < (uncompressed ? k_format_uncompressed_min : k_format_mjpeg_min) ||
                d[3] == 0U)
            {
                return core::error::malformed;
            }
            if (m_format_count == m_formats.size())
            {
                return core::error::ok;
            }
            uvc_format_info& format = m_formats[m_format_count++];
            format = {};
            format.format_index = d[3];
            format.subtype = d[2];
            format.num_frames = d[4];
            if (uncompressed)
            {
                std::copy_n(d.begin() + 5, format.guid.size(), format.guid.begin());
                format.bits_per_pixel = d[21];
            }
            return core::error::ok;
        }
        case vs_subtype::frame_uncompressed:
        case vs_subtype::frame_mjpeg:
        {
            // Uncompressed/MJPEG payload Table 3-2: bFrameIntervalType at 25, intervals from 26.
            if (length < k_frame_min || m_format_count == 0U || d[3] == 0U)
            {
                return core::error::malformed;
            }
            const uint8_t interval_type = d[25];
            const size_t needed =
                interval_type == 0U ? k_frame_continuous : k_frame_min + 4U * interval_type;
            if (length < needed)
            {
                return core::error::malformed;
            }
            if (m_frame_count == m_frames.size())
            {
                return core::error::ok;
            }
            uvc_frame_info& frame = m_frames[m_frame_count++];
            frame = {};
            frame.format_index = m_formats[m_format_count - 1U].format_index;
            frame.frame_index = d[3];
            frame.width = read16(d, 5U);
            frame.height = read16(d, 7U);
            frame.max_frame_buffer_bytes = read32(d, 17U);
            frame.default_interval = read32(d, 21U);
            frame.interval_type = interval_type;
            const size_t count = interval_type == 0U
                                     ? size_t{3U}
                                     : std::min<size_t>(interval_type, frame.intervals.size());
            for (size_t i = 0U; i < count; ++i)
            {
                frame.intervals[i] = read32(d, k_frame_min + 4U * i);
            }
            frame.interval_count = static_cast<uint8_t>(count);
            return core::error::ok;
        }
    }
    // Still image, color matching, and other descriptors are not needed for streaming.
    return core::error::ok;
}

// ── requests ─────────────────────────────────────────────────

core::error uvc_host::control(const usb::setup_packet& setup, const phase next) noexcept
{
    m_setup = setup;
    pal::hcd_transfer_request request{};
    request.device_address = m_binding.device_address;
    request.root_port = m_binding.root_port;
    request.device_speed = m_binding.bus_speed;
    request.split = m_binding.split;
    request.max_packet_size = m_binding.ep0_mps;
    request.type = usb::transfer_type::control;
    request.endpoint = usb::endpoint_address{};
    request.setup = &m_setup;
    request.buffer = std::span<uint8_t>{m_control_buffer}.first(setup.w_length);
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_control_handle = result.value();
    m_control_inflight = true;
    m_phase = next;
    return core::error::ok;
}

core::error uvc_host::submit_probe_commit(const uint8_t request, const uint8_t selector,
                                          const phase next) noexcept
{
    const uint16_t length = static_cast<uint16_t>(static_cast<size_t>(m_version));
    const usb::setup_packet setup{
        request == k_set_cur ? k_class_out_interface : k_class_in_interface, request,
        static_cast<uint16_t>(selector << 8U), m_vs_interface, length};
    return control(setup, next);
}

core::error uvc_host::submit_iso() noexcept
{
    pal::hcd_transfer_request request{};
    request.device_address = m_binding.device_address;
    request.root_port = m_binding.root_port;
    request.device_speed = m_binding.bus_speed;
    request.split = m_binding.split;
    request.type = usb::transfer_type::isochronous;
    request.endpoint = m_alt.endpoint;
    request.max_packet_size = m_alt.max_packet_size;
    request.transactions_per_microframe = m_alt.transactions_per_microframe;
    request.interval = m_alt.interval;
    request.buffer = std::span<uint8_t>{m_packet}.first(
        std::min<size_t>(m_alt.payload_capacity(), m_packet.size()));
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_iso_handle = result.value();
    m_iso_inflight = true;
    return core::error::ok;
}

void uvc_host::on_control_complete(const pal::hcd_transfer_status status,
                                   const uint32_t actual_length) noexcept
{
    const core::error mapped = map_status(status);
    if (m_phase == phase::stopping)
    {
        m_phase = phase::idle;
        m_selected_alt = 0U;
        m_buffer = {};
        if (mapped != core::error::ok)
        {
            m_error = mapped;
        }
        return;
    }
    if (mapped != core::error::ok)
    {
        fail(mapped);
        return;
    }
    core::error err = core::error::ok;
    switch (m_phase)
    {
        case phase::probe_set:
            err = submit_probe_commit(k_get_cur, k_vs_probe_control, phase::probe_get);
            break;
        case phase::probe_get:
        {
            const size_t length = static_cast<size_t>(m_version);
            if (actual_length != length)
            {
                err = core::error::invalid_length;
                break;
            }
            const core::result<probe_commit_controls> decoded = probe_commit_controls::decode(
                std::span<const uint8_t>{m_control_buffer}.first(length), m_version);
            if (!decoded.has_value())
            {
                err = decoded.err();
                break;
            }
            m_negotiated = decoded.value();
            // UVC 1.5 §2.4.3: pick the lowest-bandwidth alternate able to carry
            // dwMaxPayloadTransferSize in one service interval.
            const uvc_alt_setting* best = nullptr;
            for (size_t i = 0U; i < m_alt_count; ++i)
            {
                const uvc_alt_setting& alt = m_alts[i];
                if (alt.payload_capacity() >= m_negotiated.dw_max_payload_transfer_size &&
                    (best == nullptr || alt.payload_capacity() < best->payload_capacity()))
                {
                    best = &alt;
                }
            }
            if (best == nullptr)
            {
                err = core::error::bandwidth_exceeded;
                break;
            }
            m_alt = *best;
            // Commit echoes the negotiated block still held in the control buffer.
            err = submit_probe_commit(k_set_cur, k_vs_commit_control, phase::commit_set);
            break;
        }
        case phase::commit_set:
        {
            const usb::setup_packet setup{k_standard_out_interface,
                                          usb::ch9::k_request_set_interface,
                                          m_alt.alternate_setting, m_vs_interface, 0U};
            err = control(setup, phase::select_alt);
            break;
        }
        case phase::select_alt:
            m_selected_alt = m_alt.alternate_setting;
            m_phase = phase::streaming;
            err = submit_iso();
            break;
        case phase::unbound:
        case phase::idle:
        case phase::streaming:
        case phase::stopping: break;
    }
    if (err != core::error::ok)
    {
        fail(err);
    }
}

// ── reassembly ───────────────────────────────────────────────

void uvc_host::on_iso_complete(const pal::hcd_transfer_status status,
                               const uint32_t actual_length) noexcept
{
    if (status == pal::hcd_transfer_status::cancelled)
    {
        return;
    }
    if (status == pal::hcd_transfer_status::completed)
    {
        process_payload(std::span<const uint8_t>{m_packet}.first(
            std::min<size_t>(actual_length, m_packet.size())));
    }
    else if (m_in_frame && m_drop == drop_reason::none)
    {
        // USB-2.0 §5.6.4: isochronous data is never retried, so the frame is incomplete.
        m_drop = drop_reason::error;
    }
    const core::error err = submit_iso();
    if (err != core::error::ok)
    {
        fail(err);
    }
}

void uvc_host::process_payload(const std::span<const uint8_t> packet) noexcept
{
    if (packet.empty())
    {
        return;
    }
    const core::result<payload_header> decoded = payload_header::decode(packet);
    if (!decoded.has_value())
    {
        if (m_in_frame && m_drop == drop_reason::none)
        {
            m_drop = drop_reason::error;
        }
        return;
    }
    const payload_header& header = decoded.value();
    const bool fid = header.fid();
    // UVC 1.5 §2.4.3.3 D0: a toggled FID starts a new frame even when EOF was not sent.
    if (m_in_frame && fid != m_current.fid)
    {
        end_frame(false);
    }
    if (!m_in_frame)
    {
        if (m_have_last_fid && fid == m_last_fid)
        {
            // Tail of a frame already closed (or dropped): wait for the next FID toggle.
            return;
        }
        begin_frame(fid);
    }
    if (header.error() && m_drop == drop_reason::none)
    {
        m_drop = drop_reason::error;
    }
    if (header.has_pts() && !m_current.has_pts)
    {
        m_current.has_pts = true;
        m_current.pts = header.dw_presentation_time;
    }
    const std::span<const uint8_t> payload = packet.subspan(header.header_length());
    if (m_drop == drop_reason::none && !payload.empty())
    {
        if (payload.size() > m_buffer.size() - m_current.size)
        {
            m_drop = drop_reason::overflow;
        }
        else
        {
            std::copy(payload.begin(), payload.end(),
                      m_buffer.begin() + static_cast<std::ptrdiff_t>(m_current.size));
            m_current.size += static_cast<uint32_t>(payload.size());
        }
    }
    if (header.eof())
    {
        end_frame(true);
    }
}

void uvc_host::begin_frame(const bool fid) noexcept
{
    m_in_frame = true;
    m_current = {};
    m_current.fid = fid;
    // Never overwrite a frame the application still holds.
    m_drop = m_frame_ready ? drop_reason::busy : drop_reason::none;
}

void uvc_host::end_frame(const bool eof) noexcept
{
    m_in_frame = false;
    m_have_last_fid = true;
    m_last_fid = m_current.fid;
    m_current.eof = eof;
    switch (m_drop)
    {
        case drop_reason::error: ++m_error_frames; return;
        case drop_reason::overflow: ++m_overflow_frames; return;
        case drop_reason::busy: ++m_busy_frames; return;
        case drop_reason::none: break;
    }
    if (m_current.size == 0U)
    {
        return;
    }
    m_last = m_current;
    m_frame_ready = true;
    ++m_frames_received;
    if (m_listener != nullptr)
    {
        m_listener->on_frame(std::span<const uint8_t>{m_buffer.data(), m_last.size}, m_last);
    }
}

// ── state ────────────────────────────────────────────────────

void uvc_host::fail(const core::error error) noexcept
{
    m_error = error;
    m_in_frame = false;
    if (m_phase != phase::unbound)
    {
        m_phase = phase::idle;
    }
}

void uvc_host::reset_discovery() noexcept
{
    m_version = uvc_version::v1_5;
    m_bcd_uvc = 0U;
    m_vc_interface = 0U;
    m_vs_interface = 0U;
    m_vs_endpoint = usb::endpoint_address{};
    m_format_count = 0U;
    m_frame_count = 0U;
    m_alt_count = 0U;
    m_selected_alt = 0U;
    m_negotiated = {};
}

} // namespace iris::uvc
