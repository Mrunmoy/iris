// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/uac/uac_device.hpp"

#include <algorithm>

namespace iris::uac
{
// ── construction ─────────────────────────────────────────────
uac_device::uac_device(device::device_stack_core& stack, pal::device_controller& controller,
                       const uac_device_config& config, std::span<uint8_t> speaker_rx_ring,
                       std::span<uint8_t> mic_tx_ring) noexcept
    : m_stack(stack)
    , m_controller(controller)
    , m_config(config)
    , m_speaker_ring(speaker_rx_ring)
    , m_mic_ring(mic_tx_ring)
{
    m_controls.interface_number = config.ac_interface;
    m_controls.entity_id = config.feature_unit_id;
    m_clock.interface_number = config.ac_interface;
    m_clock.entity_id = config.clock_source_id;
}
// ── stack callbacks ───────────────────────────────────────────
core::result<size_t> uac_device::handle_request(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept
{
    // USB-UAC-2.0 §5.2.5: wIndex identifies the entity and AudioControl interface.
    const uint8_t entity = static_cast<uint8_t>(setup.w_index >> 8U);
    if (entity == m_controls.entity_id)
    {
        return m_controls.handle_request(setup, data);
    }
    if (entity == m_clock.entity_id)
    {
        return m_clock.handle_request(setup, data);
    }
    return core::error::unsupported;
}
core::error uac_device::on_interface_changed(uint8_t interface_number,
                                             uint8_t alternate_setting) noexcept
{
    if (interface_number == m_config.ac_interface)
    {
        return alternate_setting == 0U ? core::error::ok : core::error::unsupported;
    }
    if (alternate_setting > 1U || interface_number == 0xFFU)
    {
        return core::error::unsupported;
    }
    // USB-UAC-2.0 §4.9: alt 0 consumes no bandwidth; alt 1 starts PCM service.
    if (interface_number == m_config.speaker_as_interface)
    {
        if (m_speaker_pending)
        {
            ++m_speaker_retired;
            m_speaker_pending = false;
        }
        m_speaker_active = false;
        if (alternate_setting == 0U)
        {
            return core::error::ok;
        }
        if (m_config.speaker_packet_bytes == 0U ||
            m_config.speaker_packet_bytes > m_speaker_packet.size() ||
            !m_config.speaker_ep_out.is_valid() || m_config.speaker_ep_out.number() == 0U ||
            m_config.speaker_ep_out.dir() != usb::direction::out)
        {
            return core::error::invalid_argument;
        }
        m_error = m_controller.submit_transfer(
            m_config.speaker_ep_out,
            std::span<uint8_t>{m_speaker_packet}.first(m_config.speaker_packet_bytes));
        m_speaker_pending = m_error == core::error::ok;
        if (m_error == core::error::ok && m_config.feedback_ep_in.number() != 0U)
        {
            m_error = prime_feedback();
        }
        m_speaker_active = m_error == core::error::ok;
        return m_error;
    }
    if (interface_number == m_config.mic_as_interface)
    {
        if (m_mic_pending)
        {
            ++m_mic_retired;
            m_mic_pending = false;
        }
        m_mic_active = false;
        if (alternate_setting == 0U)
        {
            return core::error::ok;
        }
        if (m_config.mic_packet_bytes == 0U || m_config.mic_packet_bytes > m_mic_packet.size() ||
            !m_config.mic_ep_in.is_valid() || m_config.mic_ep_in.number() == 0U ||
            m_config.mic_ep_in.dir() != usb::direction::in)
        {
            return core::error::invalid_argument;
        }
        m_error = prime_microphone();
        m_mic_active = m_error == core::error::ok;
        return m_error;
    }
    return core::error::unsupported;
}
void uac_device::on_transfer_complete(const pal::dcd_event& event) noexcept
{
    // Closing an old alternate can deliver its completion after a new one is primed.
    // It may already have completed successfully when SET_INTERFACE closed the endpoint.
    if (event.endpoint == m_config.speaker_ep_out && m_speaker_retired != 0U)
    {
        --m_speaker_retired;
        return;
    }
    if (event.endpoint == m_config.mic_ep_in && m_mic_retired != 0U)
    {
        --m_mic_retired;
        return;
    }
    if (event.status == pal::transfer_status::cancelled)
    {
        if (event.endpoint == m_config.speaker_ep_out)
        {
            m_speaker_pending = false;
            m_speaker_active = false;
        }
        if (event.endpoint == m_config.mic_ep_in)
        {
            m_mic_pending = false;
            m_mic_active = false;
        }
        return;
    }
    if (event.endpoint == m_config.speaker_ep_out && m_speaker_active)
    {
        if (event.status == pal::transfer_status::completed)
        {
            const size_t count =
                std::min(size_t{event.actual_length}, size_t{m_config.speaker_packet_bytes});
            if (m_speaker_ring.write(std::span<const uint8_t>{m_speaker_packet}.first(count)) !=
                count)
            {
                m_error = core::error::no_buffer;
            }
        }
        const core::error err = m_controller.submit_transfer(
            m_config.speaker_ep_out,
            std::span<uint8_t>{m_speaker_packet}.first(m_config.speaker_packet_bytes));
        m_speaker_pending = err == core::error::ok;
        if (err != core::error::ok)
        {
            m_error = err;
            m_speaker_active = false;
        }
    }
    else if (event.endpoint == m_config.mic_ep_in && m_mic_active)
    {
        m_error = prime_microphone();
        if (m_error != core::error::ok)
        {
            m_mic_active = false;
        }
    }
    else if (event.endpoint == m_config.feedback_ep_in && m_speaker_active)
    {
        m_error = prime_feedback();
    }
}
void uac_device::on_configuration_changed(uint8_t /*configuration_value*/) noexcept
{
    on_bus_reset();
}
void uac_device::on_bus_reset() noexcept
{
    m_speaker_active = false;
    m_mic_active = false;
    m_speaker_pending = false;
    m_mic_pending = false;
    m_speaker_retired = 0U;
    m_mic_retired = 0U;
    m_speaker_ring.clear();
    m_mic_ring.clear();
    m_error = core::error::ok;
}
// ── application ───────────────────────────────────────────────
size_t uac_device::read_speaker_pcm(std::span<uint8_t> out) noexcept
{
    return m_speaker_ring.read(out);
}
size_t uac_device::write_mic_pcm(std::span<const uint8_t> samples) noexcept
{
    return m_mic_ring.write(samples);
}
// ── packet service ────────────────────────────────────────────
core::error uac_device::prime_microphone() noexcept
{
    std::span<uint8_t> packet = std::span<uint8_t>{m_mic_packet}.first(m_config.mic_packet_bytes);
    const size_t count = m_mic_ring.read(packet);
    // USB-UAC-2.0-FRMTS §2.3.1.7.1: signed PCM silence is all-zero samples.
    std::fill(packet.subspan(count).begin(), packet.end(), uint8_t{0U});
    const core::error err = m_controller.submit_transfer(m_config.mic_ep_in, packet);
    m_mic_pending = err == core::error::ok;
    return err;
}
core::error uac_device::prime_feedback() noexcept
{
    if (!m_config.feedback_ep_in.is_valid() || m_config.feedback_ep_in.dir() != usb::direction::in)
    {
        return core::error::invalid_argument;
    }
    // USB-2.0 §5.12.4.2: nominal samples/frame (10.14) or samples/microframe (16.16).
    const bool high = m_stack.bus_speed() == usb::speed::high;
    const uint32_t divisor = high ? 8000U : 1000U;
    const uint32_t scale = high ? 65536U : 16384U;
    const feedback_value value{
        static_cast<uint16_t>(m_clock.sample_freq_cur / divisor),
        static_cast<uint16_t>((m_clock.sample_freq_cur % divisor) * scale / divisor)};
    const core::error err =
        high ? encode_feedback_hs(value, m_feedback) : encode_feedback_fs(value, m_feedback);
    if (err != core::error::ok)
    {
        return err;
    }
    return m_controller.submit_transfer(m_config.feedback_ep_in,
                                        std::span<uint8_t>{m_feedback}.first(high ? 4U : 3U));
}
} // namespace iris::uac
