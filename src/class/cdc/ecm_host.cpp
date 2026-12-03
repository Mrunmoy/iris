// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/cdc/ecm_host.hpp"

#include <algorithm>
namespace iris::cdc
{
// ── class callbacks ──────────────────────────────────────────
core::error ecm_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (binding.interface_class != 2 || binding.interface_sub_class != 6)
    {
        return core::error::unsupported;
    }
    const core::error err = m_io.bind(binding);
    if (err != core::error::ok)
    {
        return err;
    }
    m_phase = 0;
    m_ready = false;
    const core::error started = advance(0);
    if (started != core::error::ok)
    {
        m_io.unbind();
    }
    return started;
}
void ecm_host::on_unbound(const host::interface_binding& binding) noexcept
{
    if (binding.device_address != m_io.binding.device_address)
    {
        return;
    }
    m_io.unbind();
    if (m_ready)
    {
        m_io.record(m_net.link_down());
    }
    m_ready = false;
}
void ecm_host::on_transfer_complete(pal::hcd_transfer_handle handle,
                                    pal::hcd_transfer_status status,
                                    uint32_t actual_length) noexcept
{
    const cdc::detail::host_transport::pipe pipe = m_io.complete(handle, status, actual_length);
    if (pipe == cdc::detail::host_transport::pipe::control)
    {
        m_io.record(advance(actual_length));
    }
    if (pipe == cdc::detail::host_transport::pipe::rx)
    {
        if (actual_length != 0)
        {
            m_io.record(receive(std::span<const uint8_t>{m_io.rx}.first(actual_length)));
        }
        m_io.record(m_io.bulk(cdc::detail::host_transport::pipe::rx, m_io.rx.size()));
    }
}
// ── ethernet operations ──────────────────────────────────────
core::error ecm_host::poll_tx() noexcept
{
    if (!m_ready)
    {
        return core::error::invalid_state;
    }
    if (m_io.busy(cdc::detail::host_transport::pipe::tx))
    {
        return core::error::busy;
    }
    const core::result<size_t> frame = m_net.poll_rx(m_frame);
    if (!frame.has_value())
    {
        return frame.err();
    }
    if (frame.value() > m_frame.size())
    {
        return core::error::invalid_length;
    }
    return send_frame(std::span<const uint8_t>{m_frame}.first(frame.value()));
}
core::error ecm_host::send_frame(std::span<const uint8_t> frame) noexcept
{
    if (!m_ready)
    {
        return core::error::invalid_state;
    }
    if (m_io.busy(cdc::detail::host_transport::pipe::tx))
    {
        return core::error::busy;
    }
    if (frame.size() < 14 || frame.size() > m_net.max_frame_bytes() ||
        frame.size() > m_frame.size())
    {
        return core::error::invalid_length;
    }
    std::copy(frame.begin(), frame.end(), m_io.tx.begin());
    return m_io.bulk(cdc::detail::host_transport::pipe::tx, frame.size());
}
core::error ecm_host::receive(std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 14 || bytes.size() > m_net.max_frame_bytes())
    {
        return core::error::invalid_length;
    }
    return m_net.send_frame(bytes);
}
core::error ecm_host::advance(uint32_t) noexcept
{
    // ECM120 §6.2.4.
    switch (m_phase++)
    {
        case 0: return m_io.control({0x01, 0x0B, m_io.alternate, m_io.data_interface, 0});
        case 1: return m_io.control({0x21, 0x43, 0x0E, m_io.binding.interface_number, 0});
        case 2:
        {
            const core::error err = m_net.link_up();
            if (err != core::error::ok)
            {
                return err;
            }
            m_ready = true;
            return m_io.bulk(cdc::detail::host_transport::pipe::rx, m_io.rx.size());
        }
        default: return core::error::invalid_state;
    }
}
} // namespace iris::cdc
