// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/uac/uac_host.hpp"

#include "iris/usb/descriptors.hpp"

#include <algorithm>

namespace iris::uac
{
// ── file-local ───────────────────────────────────────────────
namespace
{
[[nodiscard]] core::error completion_error(pal::hcd_transfer_status status) noexcept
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
        case pal::hcd_transfer_status::failed: return core::error::io_error;
    }
    return core::error::io_error;
}
} // namespace
// ── construction ─────────────────────────────────────────────
uac_host::uac_host(host::host_stack_core& host, std::span<uint8_t> mic_rx_ring) noexcept
    : m_host(host)
    , m_mic_ring(mic_rx_ring)
{
}

// ── stack callbacks ───────────────────────────────────────────
core::error uac_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (m_bound || m_control_handle.value != 0U || m_speaker_handle.value != 0U ||
        m_mic_handle.value != 0U)
    {
        return core::error::busy;
    }
    if (binding.interface_class != 1U || binding.interface_sub_class != 1U ||
        binding.alternate_setting != 0U)
    {
        return core::error::unsupported;
    }
    m_speaker = {};
    m_mic = {};
    m_feature_id = 0U;
    m_clock_id = 0U;
    m_uac2 = binding.interface_protocol == 0x20U;
    const std::span<const uint8_t> bytes = binding.config_descriptor;
    uint8_t interface_number = 0xFFU;
    uint8_t alternate = 0U;
    uint8_t subclass = 0U;
    bool in_function = false;
    bool in_ac = false;
    uint16_t function_end = 256U;
    std::array<bool, 256U> collection{};
    bool has_collection = false;
    // UAC1 §4.3.1 collection and UAC2 §4.6 IAD delimit the AC function.
    for (size_t offset = 0U; offset < bytes.size();)
    {
        if (bytes.size() - offset < 2U)
        {
            return core::error::malformed;
        }
        const size_t length = bytes[offset];
        if (length < 2U || length > bytes.size() - offset)
        {
            return core::error::malformed;
        }
        const std::span<const uint8_t> d = bytes.subspan(offset, length);
        if (d[1] == 11U)
        {
            if (length < 8U)
            {
                return core::error::malformed;
            }
            if (binding.interface_number >= d[2] &&
                uint16_t{binding.interface_number} < uint16_t{d[2]} + d[3])
            {
                function_end = static_cast<uint16_t>(uint16_t{d[2]} + d[3]);
            }
            else if (in_function)
            {
                in_function = false;
            }
        }
        else if (d[1] == 4U)
        {
            if (length < 9U)
            {
                return core::error::malformed;
            }
            interface_number = d[2];
            alternate = d[3];
            subclass = d[6];
            if (d[5] == 1U && subclass == 1U)
            {
                in_function = interface_number == binding.interface_number;
            }
            if (interface_number >= function_end)
            {
                in_function = false;
            }
            in_ac = in_function && interface_number == binding.interface_number && d[5] == 1U;
            if (d[5] != 1U)
            {
                subclass = 0U;
            }
        }
        else if (d[1] == 0x24U && in_ac)
        {
            if (length < 3U)
            {
                return core::error::malformed;
            }
            if (d[2] == 1U && !m_uac2)
            {
                if (length < 8U || size_t{d[7]} > length - 8U)
                {
                    return core::error::malformed;
                }
                has_collection = true;
                for (size_t i = 8U; i < 8U + d[7]; ++i)
                {
                    collection[d[i]] = true;
                }
            }
            if (d[2] == 6U || (m_uac2 && d[2] == 10U))
            {
                if (length < (d[2] == 10U ? 8U : (m_uac2 ? 10U : 7U)) || d[3] == 0U)
                {
                    return core::error::malformed;
                }
                if (d[2] == 6U && m_feature_id == 0U)
                {
                    m_feature_id = d[3];
                }
                if (d[2] == 10U && m_clock_id == 0U)
                {
                    m_clock_id = d[3];
                }
            }
        }
        else if (d[1] == 5U && in_function && subclass == 2U && alternate != 0U &&
                 (!has_collection || collection[interface_number]))
        {
            // UAC1 §4.6.1 endpoints add bRefresh/bSynchAddress to the standard seven bytes.
            if (length != 7U && (m_uac2 || length != 9U))
            {
                return core::error::malformed;
            }
            if (length < 7U)
            {
                return core::error::malformed;
            }
            usb::endpoint_descriptor ep{};
            ep.b_endpoint_address = d[2];
            ep.bm_attributes = d[3];
            ep.w_max_packet_size = static_cast<uint16_t>(uint16_t{d[4]} | (uint16_t{d[5]} << 8U));
            ep.b_interval = d[6];
            // UAC2 §4.10.1: usage 01 is explicit feedback, not microphone audio.
            if ((ep.bm_attributes & 3U) == 1U && (ep.bm_attributes & 0x30U) != 0x10U)
            {
                const core::error valid = usb::validate_endpoint(ep, binding.bus_speed);
                if (ep.b_endpoint_address == 0U || ep.b_endpoint_address == 0x80U ||
                    (ep.w_max_packet_size & 0x07FFU) == 0U)
                {
                    return core::error::malformed;
                }
                if (valid != core::error::ok)
                {
                    return valid;
                }
                audio_stream_endpoint& stream =
                    (ep.b_endpoint_address & 0x80U) != 0U ? m_mic : m_speaker;
                if (stream.interface_number == 0xFFU)
                {
                    stream = {interface_number,
                              alternate,
                              usb::endpoint_address{ep.b_endpoint_address},
                              static_cast<uint16_t>(ep.w_max_packet_size & 0x07FFU),
                              ep.b_interval,
                              static_cast<uint8_t>(((ep.w_max_packet_size >> 11U) & 3U) + 1U)};
                }
            }
        }
        offset += length;
    }
    if (m_speaker.interface_number == 0xFFU && m_mic.interface_number == 0xFFU)
    {
        return core::error::unsupported;
    }
    m_binding = binding;
    m_binding.config_descriptor = {};
    m_bound = true;
    m_speaker_active = false;
    m_mic_active = false;
    m_mic_ring.clear();
    m_mute = false;
    m_volume = 0;
    m_sample_rate = 0U;
    m_error = core::error::ok;
    return core::error::ok;
}
void uac_host::cancel(pal::hcd_transfer_handle handle) noexcept
{
    if (handle.value == 0U)
    {
        return;
    }
    const core::error err = m_host.cancel_class_transfer(handle);
    if (err != core::error::ok && err != core::error::not_found)
    {
        m_error = err;
    }
}
void uac_host::on_unbound(const host::interface_binding& /*binding*/) noexcept
{
    m_bound = false;
    m_speaker_active = false;
    m_mic_active = false;
    m_mic_ring.clear();
    cancel(m_control_handle);
    cancel(m_speaker_handle);
    cancel(m_mic_handle);
    // Handles retain buffer ownership until their cancellation completions arrive.
}
void uac_host::on_transfer_complete(pal::hcd_transfer_handle handle,
                                    pal::hcd_transfer_status status,
                                    uint32_t actual_length) noexcept
{
    if (handle.value == 0U)
    {
        return;
    }
    const bool success = status == pal::hcd_transfer_status::completed;
    if (handle == m_control_handle)
    {
        m_control_handle = {};
        if (!m_bound)
        {
            m_operation = operation::none;
            return;
        }
        m_error = completion_error(status);
        if (success && actual_length != m_setup.w_length)
        {
            m_error = core::error::invalid_length;
        }
        if (m_error == core::error::ok)
        {
            switch (m_operation)
            {
                case operation::read_mute: m_mute = m_control_data[0] != 0U; break;
                case operation::read_volume:
                    m_volume = static_cast<int16_t>(uint16_t{m_control_data[0]} |
                                                    (uint16_t{m_control_data[1]} << 8U));
                    break;
                case operation::read_rate:
                    m_sample_rate =
                        uint32_t{m_control_data[0]} | (uint32_t{m_control_data[1]} << 8U) |
                        (uint32_t{m_control_data[2]} << 16U) | (uint32_t{m_control_data[3]} << 24U);
                    break;
                case operation::start_speaker: m_speaker_active = true; break;
                case operation::stop_speaker:
                    m_speaker_active = false;
                    cancel(m_speaker_handle);
                    break;
                case operation::start_mic: m_mic_active = true; break;
                case operation::stop_mic:
                    m_mic_active = false;
                    cancel(m_mic_handle);
                    break;
                case operation::none: break;
            }
        }
        m_operation = operation::none;
    }
    else if (handle == m_speaker_handle)
    {
        m_speaker_handle = {};
        if (m_bound && status != pal::hcd_transfer_status::cancelled)
        {
            m_error = completion_error(status);
        }
    }
    else if (handle == m_mic_handle)
    {
        m_mic_handle = {};
        if (!m_bound || !m_mic_active || status == pal::hcd_transfer_status::cancelled)
        {
            return;
        }
        m_error = completion_error(status);
        if (success)
        {
            const size_t capacity =
                size_t{m_mic.max_packet_size} * m_mic.transactions_per_microframe;
            if (actual_length > capacity)
            {
                m_error = core::error::invalid_length;
                return;
            }
            if (m_mic_ring.write(std::span<const uint8_t>{m_mic_packet}.first(actual_length)) !=
                actual_length)
            {
                m_error = core::error::no_buffer;
            }
        }
    }
}
// ── asynchronous controls ─────────────────────────────────────
core::error uac_host::set_mute(bool mute) noexcept
{
    return control(false, m_feature_id, 1U, 1U, mute ? 1U : 0U, operation::none);
}
core::error uac_host::get_mute() noexcept
{
    return control(true, m_feature_id, 1U, 1U, 0U, operation::read_mute);
}
core::error uac_host::set_volume(int16_t volume_q8_8) noexcept
{
    return control(false, m_feature_id, 2U, 2U, static_cast<uint16_t>(volume_q8_8),
                   operation::none);
}
core::error uac_host::get_volume() noexcept
{
    return control(true, m_feature_id, 2U, 2U, 0U, operation::read_volume);
}
core::error uac_host::set_sample_rate(uint32_t hz) noexcept
{
    return control(false, m_clock_id, 1U, 4U, hz, operation::none);
}
core::error uac_host::get_sample_rate() noexcept
{
    return control(true, m_clock_id, 1U, 4U, 0U, operation::read_rate);
}
core::error uac_host::start_speaker() noexcept
{
    return select_interface(m_speaker, true, operation::start_speaker);
}
core::error uac_host::stop_speaker() noexcept
{
    return select_interface(m_speaker, false, operation::stop_speaker);
}
core::error uac_host::start_microphone() noexcept
{
    return select_interface(m_mic, true, operation::start_mic);
}
core::error uac_host::stop_microphone() noexcept
{
    return select_interface(m_mic, false, operation::stop_mic);
}
core::error uac_host::control(bool get, uint8_t entity, uint8_t selector, uint16_t length,
                              uint32_t value, operation op) noexcept
{
    if (!m_bound)
    {
        return core::error::not_configured;
    }
    if (control_pending())
    {
        return core::error::busy;
    }
    if (entity == 0U)
    {
        return core::error::unsupported;
    }
    m_setup = {static_cast<uint8_t>(get ? 0xA1U : 0x21U),
               static_cast<uint8_t>(get && !m_uac2 ? 0x81U : 1U),
               static_cast<uint16_t>(uint16_t{selector} << 8U),
               static_cast<uint16_t>((uint16_t{entity} << 8U) | m_binding.interface_number),
               length};
    for (size_t i = 0U; i < m_control_data.size(); ++i)
    {
        m_control_data[i] = static_cast<uint8_t>(value >> (i * 8U));
    }
    return submit_control(op);
}
core::error uac_host::select_interface(const audio_stream_endpoint& stream, bool start,
                                       operation op) noexcept
{
    if (!m_bound)
    {
        return core::error::not_configured;
    }
    if (control_pending())
    {
        return core::error::busy;
    }
    if (stream.interface_number == 0xFFU)
    {
        return core::error::unsupported;
    }
    m_setup = {0x01U, 11U, static_cast<uint16_t>(start ? stream.alternate_setting : 0U),
               stream.interface_number, 0U};
    return submit_control(op);
}
pal::hcd_transfer_request uac_host::request() const noexcept
{
    pal::hcd_transfer_request r{};
    r.device_address = m_binding.device_address;
    r.device_speed = m_binding.bus_speed;
    r.root_port = m_binding.root_port;
    r.split = m_binding.split;
    return r;
}
core::error uac_host::submit_control(operation op) noexcept
{
    pal::hcd_transfer_request r = request();
    r.max_packet_size = m_binding.ep0_mps;
    r.setup = &m_setup;
    r.buffer = std::span<uint8_t>{m_control_data}.first(m_setup.w_length);
    const core::result<pal::hcd_transfer_handle> submitted = m_host.submit_class_transfer(*this, r);
    m_error = submitted ? core::error::ok : submitted.err();
    if (submitted)
    {
        m_control_handle = submitted.value();
        m_operation = op;
    }
    return m_error;
}
// ── streaming ─────────────────────────────────────────────────
core::error uac_host::submit_audio(const audio_stream_endpoint& stream, std::span<uint8_t> bytes,
                                   pal::hcd_transfer_handle& handle) noexcept
{
    pal::hcd_transfer_request r = request();
    r.endpoint = stream.address;
    r.type = usb::transfer_type::isochronous;
    r.max_packet_size = stream.max_packet_size;
    r.transactions_per_microframe = stream.transactions_per_microframe;
    r.interval = stream.interval;
    r.buffer = bytes;
    const core::result<pal::hcd_transfer_handle> submitted = m_host.submit_class_transfer(*this, r);
    m_error = submitted ? core::error::ok : submitted.err();
    if (submitted)
    {
        handle = submitted.value();
    }
    return m_error;
}
core::error uac_host::send_speaker_frame(std::span<const uint8_t> pcm) noexcept
{
    if (!m_bound || !m_speaker_active)
    {
        return core::error::not_configured;
    }
    if (m_speaker_handle.value != 0U)
    {
        return core::error::busy;
    }
    const size_t capacity =
        size_t{m_speaker.max_packet_size} * m_speaker.transactions_per_microframe;
    if (pcm.size() > capacity)
    {
        return core::error::invalid_length;
    }
    std::copy(pcm.begin(), pcm.end(), m_speaker_packet.begin());
    return submit_audio(m_speaker, std::span<uint8_t>{m_speaker_packet}.first(pcm.size()),
                        m_speaker_handle);
}
core::error uac_host::poll_microphone() noexcept
{
    if (!m_bound || !m_mic_active)
    {
        return core::error::not_configured;
    }
    if (m_mic_handle.value != 0U)
    {
        return core::error::busy;
    }
    const size_t capacity = size_t{m_mic.max_packet_size} * m_mic.transactions_per_microframe;
    return submit_audio(m_mic, std::span<uint8_t>{m_mic_packet}.first(capacity), m_mic_handle);
}
size_t uac_host::read_mic_pcm(std::span<uint8_t> out) noexcept
{
    return m_mic_ring.read(out);
}
} // namespace iris::uac
