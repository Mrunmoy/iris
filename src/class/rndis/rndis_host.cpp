// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/rndis/rndis_host.hpp"

#include "iris/class/cdc/wire.hpp"

#include <algorithm>
namespace iris::rndis
{
// ── class callbacks ──────────────────────────────────────────
core::error rndis_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (!((binding.interface_class == 2 && binding.interface_sub_class == 2 &&
           binding.interface_protocol == 0xFF) ||
          (binding.interface_class == 0xE0 && binding.interface_sub_class == 1 &&
           binding.interface_protocol == 3)))
    {
        return core::error::unsupported;
    }
    const core::error err = m_io.bind(binding, true);
    if (err != core::error::ok)
    {
        return err;
    }
    m_phase = 0;
    m_ready = false;
    m_mac = {};
    m_max_transfer = 0;
    m_request_id = 1;
    const core::error started = advance(0);
    if (started != core::error::ok)
    {
        m_io.unbind();
    }
    return started;
}
void rndis_host::on_unbound(const host::interface_binding& binding) noexcept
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
void rndis_host::on_transfer_complete(pal::hcd_transfer_handle handle,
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
core::error rndis_host::poll_tx() noexcept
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
core::error rndis_host::send_frame(std::span<const uint8_t> frame) noexcept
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
    const core::result<size_t> built = build_packet_msg(
        std::span<uint8_t>{m_io.tx}.first(std::min<size_t>(m_max_transfer, m_io.tx.size())), frame);
    if (!built.has_value())
    {
        return built.err();
    }
    return m_io.bulk(cdc::detail::host_transport::pipe::tx, built.value());
}
core::error rndis_host::receive(std::span<const uint8_t> bytes) noexcept
{
    size_t offset = 0;
    while (offset < bytes.size())
    {
        const std::span<const uint8_t> message = bytes.subspan(offset);
        const core::result<packet_msg_header> header = packet_msg_header::decode(message);
        if (!header.has_value())
        {
            return header.err();
        }
        if (header.value().message_length < 44 || header.value().message_length > message.size())
        {
            return core::error::malformed;
        }
        const core::result<size_t> frame =
            parse_packet_msg(message.first(header.value().message_length), m_frame);
        if (!frame.has_value())
        {
            return frame.err();
        }
        if (frame.value() < 14 || frame.value() > m_net.max_frame_bytes())
        {
            return core::error::invalid_length;
        }
        const core::error err =
            m_net.send_frame(std::span<const uint8_t>{m_frame}.first(frame.value()));
        if (err != core::error::ok)
        {
            return err;
        }
        offset += header.value().message_length;
    }
    return core::error::ok;
}
core::error rndis_host::advance(uint32_t length) noexcept
{
    // MS-RNDIS §§2.2.2, 2.2.4–5, 2.2.9–11.
    if (m_phase == 0)
    {
        initialize_msg message{};
        message.request_id = m_request_id;
        message.max_transfer_size = static_cast<uint32_t>(m_io.rx.size());
        const core::error err = message.encode(m_io.ctl);
        if (err != core::error::ok)
        {
            return err;
        }
        m_phase = 1;
        return m_io.control({0x21, 0, 0, m_io.binding.interface_number, 24});
    }
    if (m_phase == 1 || m_phase == 3 || m_phase == 5)
    {
        ++m_phase;
        return m_io.control({0xA1, 1, 0, m_io.binding.interface_number, 256});
    }
    cdc::wire_reader reader{std::span<const uint8_t>{m_io.ctl}.first(length)};
    const uint32_t type = reader.le32(0);
    const uint32_t size = reader.le32(4);
    const uint32_t id = reader.le32(8);
    const uint32_t status = reader.le32(12);
    if (reader.status() != core::error::ok || size > length || size < 16 || id != m_request_id ||
        status != k_status_success)
    {
        return core::error::malformed;
    }
    if (m_phase == 2)
    {
        if (type != k_msg_initialize_cmplt || size < 52 || reader.le32(16) != 1 ||
            reader.le32(28) != k_medium_802_3)
        {
            return core::error::malformed;
        }
        m_max_transfer = reader.le32(36);
        if (m_max_transfer < 44 + 14)
        {
            return core::error::malformed;
        }
        oid_request query{};
        query.request_id = ++m_request_id;
        query.oid = k_oid_802_3_current_address;
        const core::result<size_t> built = query.encode(m_io.ctl);
        if (!built.has_value())
        {
            return built.err();
        }
        m_phase = 3;
        return m_io.control(
            {0x21, 0, 0, m_io.binding.interface_number, static_cast<uint16_t>(built.value())});
    }
    if (m_phase == 4)
    {
        const uint32_t count = reader.le32(16);
        const uint32_t offset = reader.le32(20);
        if (type != k_msg_query_cmplt || size < 24 || count != 6 || offset < 16 ||
            offset > size - 8 || count > size - 8 - offset)
        {
            return core::error::malformed;
        }
        std::copy_n(m_io.ctl.begin() + static_cast<ptrdiff_t>(8 + offset), 6, m_mac.begin());
        const std::array<uint8_t, 4U> filter{0x0D, 0, 0, 0};
        oid_request set{};
        set.message_type = k_msg_set;
        set.request_id = ++m_request_id;
        set.oid = k_oid_gen_current_packet_filter;
        set.info = filter;
        const core::result<size_t> built = set.encode(m_io.ctl);
        if (!built.has_value())
        {
            return built.err();
        }
        m_phase = 5;
        return m_io.control(
            {0x21, 0, 0, m_io.binding.interface_number, static_cast<uint16_t>(built.value())});
    }
    if (m_phase == 6)
    {
        if (type != k_msg_set_cmplt)
        {
            return core::error::malformed;
        }
        const core::error err = m_net.link_up();
        if (err != core::error::ok)
        {
            return err;
        }
        m_ready = true;
        m_phase = 7;
        return m_io.bulk(cdc::detail::host_transport::pipe::rx, m_io.rx.size());
    }
    return core::error::invalid_state;
}
} // namespace iris::rndis
