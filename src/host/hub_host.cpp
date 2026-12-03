// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/host/hub_host.hpp"

// ── class callbacks ──────────────────────────────────────────

namespace iris::host
{
core::error hub_host::on_bound(const interface_binding& binding) noexcept
{
    if (m_bound || m_inflight)
    {
        return core::error::busy;
    }
    if (binding.interface_class != 0x09U)
    {
        return core::error::unsupported;
    }
    bool matching = false;
    bool found = false;
    const std::span<const uint8_t> bytes = binding.config_descriptor;
    for (size_t offset = 0U; offset < bytes.size();)
    {
        if (bytes.size() - offset < 2U || bytes[offset] < 2U ||
            bytes[offset] > bytes.size() - offset)
        {
            return core::error::malformed;
        }
        const uint8_t length = bytes[offset];
        if (bytes[offset + 1U] == 4U)
        {
            if (length < 9U)
            {
                return core::error::malformed;
            }
            matching = bytes[offset + 2U] == binding.interface_number &&
                       bytes[offset + 3U] == binding.alternate_setting;
        }
        if (matching && bytes[offset + 1U] == 5U)
        {
            if (length < 7U)
            {
                return core::error::malformed;
            }
            const usb::endpoint_address endpoint{bytes[offset + 2U]};
            if (endpoint.is_valid() && endpoint.number() != 0U &&
                endpoint.dir() == usb::direction::in && (bytes[offset + 3U] & 3U) == 3U)
            {
                m_endpoint = endpoint;
                m_mps = static_cast<uint16_t>(bytes[offset + 4U] |
                                              (static_cast<uint16_t>(bytes[offset + 5U]) << 8U));
                m_interval = bytes[offset + 6U];
                found = true;
            }
        }
        offset += length;
    }
    if (!found || m_mps == 0U || m_mps > m_buffer.size() || m_interval == 0U)
    {
        return core::error::malformed;
    }
    m_binding = binding;
    m_binding.config_descriptor = {};
    m_bound = true;
    m_error = core::error::ok;
    m_changes = 0U;
    m_ports = 0U;
    const core::error err =
        control(make_get_hub_descriptor(static_cast<uint16_t>(m_buffer.size())), phase::descriptor);
    if (err != core::error::ok)
    {
        m_bound = false;
    }
    return err;
}

void hub_host::on_unbound(const interface_binding& binding) noexcept
{
    if (binding.device_address != m_binding.device_address)
    {
        return;
    }
    m_bound = false;
    if (m_inflight)
    {
        const core::error err = m_host.cancel_class_transfer(m_pending);
        if (err != core::error::not_found)
        {
            record(err);
        }
    }
    for (uint8_t port = 1U; port <= m_ports; ++port)
    {
        const core::error err = m_host.detach_hub_device(m_binding.device_address, port);
        if (err != core::error::not_found)
        {
            record(err);
        }
    }
}

void hub_host::on_transfer_complete(pal::hcd_transfer_handle handle,
                                    pal::hcd_transfer_status status,
                                    uint32_t actual_length) noexcept
{
    if (!m_inflight || !(handle == m_pending))
    {
        return;
    }
    m_inflight = false;
    if (!m_bound)
    {
        return;
    }
    if (status != pal::hcd_transfer_status::completed)
    {
        record(core::error::transaction_error);
        return;
    }
    if (actual_length > m_buffer.size())
    {
        record(core::error::malformed);
        return;
    }
    const std::span<const uint8_t> data{m_buffer.data(), actual_length};
    switch (m_phase)
    {
        case phase::descriptor:
        {
            const core::result<hub_descriptor> descriptor = hub_descriptor::decode(data);
            if (!descriptor.has_value())
            {
                record(descriptor.err());
                return;
            }
            m_ports = descriptor.value().b_nbr_ports;
            if (m_ports == 0U || m_ports > 31U || m_mps < (m_ports + 8U) / 8U)
            {
                record(core::error::unsupported);
                return;
            }
            m_port = 1U;
            record(control(make_set_port_feature(m_port, k_port_power), phase::power));
            break;
        }
        case phase::power:
            if (++m_port <= m_ports)
            {
                record(control(make_set_port_feature(m_port, k_port_power), phase::power));
            }
            else
            {
                next_change();
            }
            break;
        case phase::poll:
        {
            const core::result<uint32_t> changes = decode_status_change_bitmap(data, m_ports);
            if (!changes.has_value())
            {
                record(changes.err());
                return;
            }
            m_changes |= changes.value() & ~uint32_t{1U};
            next_change();
            break;
        }
        case phase::status:
        {
            const core::result<port_status> decoded = port_status::decode(data);
            if (!decoded.has_value())
            {
                record(decoded.err());
                return;
            }
            m_status = decoded.value();
            handle_status();
            break;
        }
        case phase::clear_connection:
            m_status.change &= static_cast<uint16_t>(~uint16_t{1U});
            if (m_status.connected())
            {
                const core::error err = m_host.detach_hub_device(m_binding.device_address, m_port);
                if (err != core::error::not_found)
                {
                    record(err);
                }
                record(control(make_set_port_feature(m_port, k_port_reset), phase::reset));
            }
            else
            {
                const core::error err = m_host.detach_hub_device(m_binding.device_address, m_port);
                if (err != core::error::not_found)
                {
                    record(err);
                }
                handle_status();
            }
            break;
        case phase::clear_reset:
        {
            if (m_status.connected() && m_status.enabled())
            {
                const usb::speed speed =
                    m_status.high_speed()
                        ? usb::speed::high
                        : (m_status.low_speed() ? usb::speed::low : usb::speed::full);
                const core::error err = m_host.attach_hub_device(
                    m_binding.root_port, m_binding.device_address, m_port, speed);
                if (err != core::error::already_exists)
                {
                    record(err);
                }
            }
            next_change();
            break;
        }
        case phase::reset: next_change(); break;
    }
}

// ── requests ─────────────────────────────────────────────────

core::error hub_host::control(usb::setup_packet setup, phase next) noexcept
{
    m_setup = setup;
    m_phase = next;
    return submit(false);
}

core::error hub_host::submit(bool interrupt) noexcept
{
    pal::hcd_transfer_request request{};
    request.device_address = m_binding.device_address;
    request.root_port = m_binding.root_port;
    request.device_speed = m_binding.bus_speed;
    request.split = m_binding.split;
    request.max_packet_size = interrupt ? m_mps : m_binding.ep0_mps;
    request.type = interrupt ? usb::transfer_type::interrupt : usb::transfer_type::control;
    request.endpoint = interrupt ? m_endpoint : usb::endpoint_address{};
    request.interval = interrupt ? m_interval : 0U;
    request.setup = interrupt ? nullptr : &m_setup;
    request.buffer =
        std::span<uint8_t>{m_buffer}.first(interrupt ? (m_ports + 8U) / 8U : m_setup.w_length);
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_pending = result.value();
    m_inflight = true;
    return core::error::ok;
}

void hub_host::next_change() noexcept
{
    // USB-2.0 §11.12.4: bit zero is hub status; downstream bits are one-based.
    for (uint8_t port = 1U; port <= m_ports; ++port)
    {
        const uint32_t bit = uint32_t{1U} << port;
        if ((m_changes & bit) != 0U)
        {
            m_changes &= ~bit;
            m_port = port;
            record(control(make_get_port_status(port), phase::status));
            return;
        }
    }
    m_phase = phase::poll;
    record(submit(true));
}

void hub_host::handle_status() noexcept
{
    // USB-2.0 §11.24.2: acknowledge sticky changes before acting on port state.
    if ((m_status.change & 1U) != 0U)
    {
        record(
            control(make_clear_port_feature(m_port, k_c_port_connection), phase::clear_connection));
    }
    else if ((m_status.change & 0x10U) != 0U)
    {
        record(control(make_clear_port_feature(m_port, k_c_port_reset), phase::clear_reset));
    }
    else
    {
        next_change();
    }
}

void hub_host::record(core::error error) noexcept
{
    if (error != core::error::ok)
    {
        m_error = error;
    }
}
} // namespace iris::host
