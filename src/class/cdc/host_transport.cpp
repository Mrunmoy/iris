// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/cdc/host_transport.hpp"

#include "iris/class/cdc/wire.hpp"
namespace iris::cdc::detail
{
// ── lifecycle ────────────────────────────────────────────────
core::error host_transport::bind(const host::interface_binding& value, bool adjacent_data) noexcept
{
    if (bound || m_active[0] || m_active[1] || m_active[2])
    {
        return core::error::busy;
    }
    const std::span<const uint8_t> bytes = value.config_descriptor;
    bool comm = false;
    bool found_union = false;
    // CDC120 §5.2.3.2: only the master's Union selects its subordinate.
    for (size_t offset = 0; offset < bytes.size();)
    {
        if (bytes.size() - offset < 2 || bytes[offset] < 2 || bytes[offset] > bytes.size() - offset)
        {
            return core::error::malformed;
        }
        const std::span<const uint8_t> d = bytes.subspan(offset, bytes[offset]);
        if (d[1] == 4)
        {
            if (d.size() < 9)
            {
                return core::error::malformed;
            }
            comm = d[2] == value.interface_number && d[3] == value.alternate_setting;
        }
        if (comm && d[1] == 0x24 && d.size() >= 3 && d[2] == 6)
        {
            if (d.size() < 5 || d[3] != value.interface_number || found_union)
            {
                return core::error::malformed;
            }
            data_interface = d[4];
            found_union = true;
        }
        offset += d.size();
    }
    if (!found_union)
    {
        // RNDIS legacy layouts can omit Union; accept only the adjacent data interface.
        if (!adjacent_data || value.interface_number == 255U)
        {
            return core::error::malformed;
        }
        data_interface = static_cast<uint8_t>(value.interface_number + 1U);
    }
    bool data = false;
    bool selected = false;
    notification = {};
    m_endpoints = {};
    m_mps = {};
    for (size_t offset = 0; offset < bytes.size();)
    {
        const std::span<const uint8_t> d = bytes.subspan(offset, bytes[offset]);
        if (d[1] == 4)
        {
            if (data && m_mps[1] && m_mps[2])
            {
                selected = true;
            }
            comm = d[2] == value.interface_number && d[3] == value.alternate_setting;
            data = !selected && d[2] == data_interface && d[5] == 0x0A;
            if (data)
            {
                alternate = d[3];
                m_mps[1] = 0;
                m_mps[2] = 0;
            }
        }
        if (d[1] == 5 && (data || comm))
        {
            if (d.size() < 7)
            {
                return core::error::malformed;
            }
            const usb::endpoint_address ep{d[2]};
            wire_reader reader{d};
            const uint16_t mps = reader.le16(4);
            if (reader.status() != core::error::ok || !ep.is_valid() || ep.number() == 0 ||
                mps == 0 || mps > 1024)
            {
                return core::error::malformed;
            }
            if (data && (d[3] & 3U) == 2U)
            {
                const size_t i = ep.dir() == usb::direction::in ? 1U : 2U;
                if (m_mps[i])
                {
                    return core::error::malformed;
                }
                m_endpoints[i] = ep;
                m_mps[i] = mps;
            }
            if (comm && (d[3] & 3U) == 3U && ep.dir() == usb::direction::in)
            {
                notification = ep;
            }
        }
        offset += d.size();
    }
    if (!m_mps[1] || !m_mps[2])
    {
        return core::error::malformed;
    }
    binding = value;
    binding.config_descriptor = {};
    m_mps[0] = value.ep0_mps;
    bound = true;
    error = core::error::ok;
    return core::error::ok;
}
void host_transport::unbind() noexcept
{
    bound = false;
    for (size_t i = 0; i < m_active.size(); ++i)
    {
        if (m_active[i])
        {
            const core::error err = m_host.cancel_class_transfer(m_handles[i]);
            if (err != core::error::not_found)
            {
                record(err);
            }
        }
    }
}
core::error host_transport::control(usb::setup_packet setup) noexcept
{
    if (!bound)
    {
        return core::error::invalid_state;
    }
    if (m_active[0])
    {
        return core::error::busy;
    }
    if (setup.w_length > ctl.size())
    {
        return core::error::invalid_length;
    }
    m_setup = setup;
    return submit(pipe::control, setup.w_length);
}
core::error host_transport::bulk(pipe which, size_t length) noexcept
{
    if (which != pipe::rx && which != pipe::tx)
    {
        return core::error::invalid_argument;
    }
    if (length > rx.size())
    {
        return core::error::invalid_length;
    }
    return submit(which, length);
}
core::error host_transport::submit(pipe which, size_t length) noexcept
{
    const size_t i = static_cast<size_t>(which);
    if (!bound)
    {
        return core::error::invalid_state;
    }
    if (m_active[i])
    {
        return core::error::busy;
    }
    pal::hcd_transfer_request request{};
    request.device_address = binding.device_address;
    request.root_port = binding.root_port;
    request.device_speed = binding.bus_speed;
    request.split = binding.split;
    request.endpoint = m_endpoints[i];
    request.max_packet_size = m_mps[i];
    request.type = which == pipe::control ? usb::transfer_type::control : usb::transfer_type::bulk;
    request.setup = which == pipe::control ? &m_setup : nullptr;
    request.buffer = which == pipe::control
                         ? std::span<uint8_t>{ctl}.first(length)
                         : (which == pipe::rx ? std::span<uint8_t>{rx}.first(length)
                                              : std::span<uint8_t>{tx}.first(length));
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(m_owner, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_lengths[i] = length;
    if (which == pipe::tx)
    {
        m_tx_zlp = length != 0 && length % m_mps[i] == 0;
    }
    m_handles[i] = result.value();
    m_active[i] = true;
    return core::error::ok;
}
host_transport::pipe host_transport::complete(pal::hcd_transfer_handle handle,
                                              pal::hcd_transfer_status status,
                                              uint32_t length) noexcept
{
    for (size_t i = 0; i < m_active.size(); ++i)
    {
        if (m_active[i] && m_handles[i] == handle)
        {
            m_active[i] = false;
            if (!bound)
            {
                return pipe::none;
            }
            // An idle IN pipe can exhaust the controller's NAK retry budget.
            // Return any completed packets and allow the owner to re-prime RX.
            if (status != pal::hcd_transfer_status::completed &&
                !(i == 1U && status == pal::hcd_transfer_status::timeout))
            {
                record(core::error::transaction_error);
                return pipe::none;
            }
            if (length > m_lengths[i] || (i == 2U && length != m_lengths[i]))
            {
                record(core::error::invalid_length);
                return pipe::none;
            }
            // USB-2.0 §5.8.3: terminate an integral packet count with a short packet.
            if (i == 2U && m_tx_zlp)
            {
                record(submit(pipe::tx, 0U));
                return pipe::none;
            }
            return static_cast<pipe>(i);
        }
    }
    return pipe::none;
}
} // namespace iris::cdc::detail
