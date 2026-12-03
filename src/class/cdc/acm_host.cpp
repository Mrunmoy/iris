// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/cdc/acm_host.hpp"

#include <algorithm>
namespace iris::cdc
{
// ── class callbacks ──────────────────────────────────────────
core::error acm_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (binding.interface_class != 2 || binding.interface_sub_class != 2 ||
        binding.interface_protocol == 0xFF)
    {
        return core::error::unsupported;
    }
    const core::error err = m_io.bind(binding);
    if (err != core::error::ok)
    {
        return err;
    }
    m_received = 0;
    m_offset = 0;
    m_get = false;
    const core::error posted = m_io.bulk(detail::host_transport::pipe::rx, m_io.rx.size());
    if (posted != core::error::ok)
    {
        m_io.unbind();
    }
    return posted;
}
void acm_host::on_unbound(const host::interface_binding& binding) noexcept
{
    if (binding.device_address == m_io.binding.device_address)
    {
        m_io.unbind();
        m_received = 0;
        m_offset = 0;
    }
}
void acm_host::on_transfer_complete(pal::hcd_transfer_handle handle,
                                    pal::hcd_transfer_status status,
                                    uint32_t actual_length) noexcept
{
    const detail::host_transport::pipe pipe = m_io.complete(handle, status, actual_length);
    if (pipe == detail::host_transport::pipe::control && m_get)
    {
        m_get = false;
        const core::result<line_coding> decoded =
            line_coding::decode(std::span<const uint8_t>{m_io.ctl}.first(actual_length));
        if (!decoded.has_value())
        {
            m_io.record(decoded.err());
        }
        else if (!decoded.value().is_valid() || actual_length != line_coding::k_size)
        {
            m_io.record(core::error::malformed);
        }
        else
        {
            m_coding = decoded.value();
        }
    }
    if (pipe == detail::host_transport::pipe::rx)
    {
        m_received = actual_length;
        m_offset = 0;
        if (m_received == 0)
        {
            m_io.record(m_io.bulk(detail::host_transport::pipe::rx, m_io.rx.size()));
        }
    }
}
// ── serial operations ────────────────────────────────────────
core::error acm_host::set_line_coding(const line_coding& coding) noexcept
{
    // PSTN120 §§6.3.10–6.3.12.
    if (m_io.busy(detail::host_transport::pipe::control))
    {
        return core::error::busy;
    }
    if (!coding.is_valid())
    {
        return core::error::invalid_argument;
    }
    const core::error err = coding.encode(m_io.ctl);
    if (err != core::error::ok)
    {
        return err;
    }
    m_get = false;
    return m_io.control({0x21, 0x20, 0, m_io.binding.interface_number, 7});
}
core::error acm_host::get_line_coding() noexcept
{
    const core::error err = m_io.control({0xA1, 0x21, 0, m_io.binding.interface_number, 7});
    if (err == core::error::ok)
    {
        m_get = true;
    }
    return err;
}
core::error acm_host::set_control_line_state(bool dtr, bool rts) noexcept
{
    const uint16_t value = static_cast<uint16_t>((dtr ? 1U : 0U) | (rts ? 2U : 0U));
    const core::error err = m_io.control({0x21, 0x22, value, m_io.binding.interface_number, 0});
    if (err == core::error::ok)
    {
        m_get = false;
    }
    return err;
}
core::error acm_host::send_data(std::span<const uint8_t> bytes) noexcept
{
    if (m_io.busy(detail::host_transport::pipe::tx))
    {
        return core::error::busy;
    }
    if (bytes.size() > m_io.tx.size())
    {
        return core::error::invalid_length;
    }
    std::copy(bytes.begin(), bytes.end(), m_io.tx.begin());
    return m_io.bulk(detail::host_transport::pipe::tx, bytes.size());
}
core::result<size_t> acm_host::poll_rx(std::span<uint8_t> bytes) noexcept
{
    if (!m_io.bound)
    {
        return core::error::invalid_state;
    }
    if (m_received == 0)
    {
        return core::error::would_block;
    }
    if (bytes.empty())
    {
        return core::error::invalid_length;
    }
    const size_t count = std::min(bytes.size(), m_received - m_offset);
    std::copy_n(m_io.rx.begin() + static_cast<ptrdiff_t>(m_offset), count, bytes.begin());
    m_offset += count;
    if (m_offset == m_received)
    {
        m_received = 0;
        m_offset = 0;
        m_io.record(m_io.bulk(detail::host_transport::pipe::rx, m_io.rx.size()));
    }
    return count;
}
} // namespace iris::cdc
