// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/cdc/ncm_host.hpp"

#include <algorithm>
namespace iris::cdc
{
// ── class callbacks ──────────────────────────────────────────
core::error ncm_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (binding.interface_class != 2 || binding.interface_sub_class != 13)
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
    m_sequence = 0;
    m_rx_limit = 0;
    m_parameters = {};
    const core::error started = advance(0);
    if (started != core::error::ok)
    {
        m_io.unbind();
    }
    return started;
}
void ncm_host::on_unbound(const host::interface_binding& binding) noexcept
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
void ncm_host::on_transfer_complete(pal::hcd_transfer_handle handle,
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
        m_io.record(m_io.bulk(cdc::detail::host_transport::pipe::rx, m_rx_limit));
    }
}
// ── ethernet operations ──────────────────────────────────────
core::error ncm_host::poll_tx() noexcept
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
core::error ncm_host::send_frame(std::span<const uint8_t> frame) noexcept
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
    const core::result<size_t> built = build_ntb16(m_io.tx, m_sequence++, frame, m_parameters);
    if (!built.has_value())
    {
        return built.err();
    }
    return m_io.bulk(cdc::detail::host_transport::pipe::tx, built.value());
}
core::error ncm_host::receive(std::span<const uint8_t> bytes) noexcept
{
    const core::result<size_t> parsed =
        for_each_ntb16_datagram(bytes,
                                [this](std::span<const uint8_t> frame) noexcept
                                {
                                    if (frame.size() < 14 || frame.size() > m_net.max_frame_bytes())
                                    {
                                        return core::error::invalid_length;
                                    }
                                    return m_net.send_frame(frame);
                                });
    return parsed.has_value() ? core::error::ok : parsed.err();
}
core::error ncm_host::advance(uint32_t length) noexcept
{
    // NCM10 §§6.2.1, 7.2: parameters precede active data alternate.
    switch (m_phase++)
    {
        case 0: return m_io.control({0xA1, 0x80, 0, m_io.binding.interface_number, 28});
        case 1:
        {
            const core::result<ntb_parameters> decoded =
                ntb_parameters::decode(std::span<const uint8_t>{m_io.ctl}.first(length));
            if (!decoded.has_value())
            {
                return decoded.err();
            }
            const ntb_parameters& p = decoded.value();
            if (p.w_length != 28 || !(p.bm_ntb_formats_supported & k_ntb_formats_16) ||
                p.dw_ntb_in_max_size < 2048 || p.dw_ntb_out_max_size < 2048)
            {
                return core::error::malformed;
            }
            if (p.w_ndp_in_divisor == 0 || p.w_ndp_in_payload_remainder >= p.w_ndp_in_divisor ||
                p.w_ndp_out_divisor == 0 || p.w_ndp_out_payload_remainder >= p.w_ndp_out_divisor ||
                p.w_ndp_in_alignment < 4 ||
                (p.w_ndp_in_alignment & (p.w_ndp_in_alignment - 1U)) != 0 ||
                p.w_ndp_out_alignment < 4 ||
                (p.w_ndp_out_alignment & (p.w_ndp_out_alignment - 1U)) != 0)
            {
                return core::error::malformed;
            }
            if (p.dw_ntb_in_max_size > m_io.rx.size())
            {
                return core::error::unsupported;
            }
            m_rx_limit = p.dw_ntb_in_max_size;
            m_parameters = p;
            return m_io.control({0x01, 0x0B, m_io.alternate, m_io.data_interface, 0});
        }
        case 2:
        {
            const core::error err = m_net.link_up();
            if (err != core::error::ok)
            {
                return err;
            }
            m_ready = true;
            return m_io.bulk(cdc::detail::host_transport::pipe::rx, m_rx_limit);
        }
        default: return core::error::invalid_state;
    }
}
} // namespace iris::cdc
