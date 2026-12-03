// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ecm.cpp
/// @brief CDC ECM packet filter, notifications, and frame helper (USB-ECM-001).

#include "iris/class/cdc/ecm.hpp"

#include "iris/class/cdc/wire.hpp"

namespace iris::cdc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;
constexpr uint8_t k_alt_idle = 0U;
constexpr uint8_t k_alt_active = 1U;

} // namespace

// ── notifications ────────────────────────────────────────────

core::error network_connection_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.u8(0U, k_class_in);
    w.u8(1U, k_notification_network_connection);
    w.le16(2U, connected ? uint16_t{1U} : uint16_t{0U});
    w.le16(4U, interface_number);
    w.le16(6U, 0U);
    return w.status();
}

core::result<network_connection_notification>
network_connection_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_class_in || bytes[1] != k_notification_network_connection)
    {
        return core::error::malformed;
    }
    wire_reader r{bytes};
    const uint16_t w_value = r.le16(2U);
    const uint16_t w_index = r.le16(4U);
    const uint16_t w_length = r.le16(6U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (w_length != 0U || w_value > 1U)
    {
        return core::error::malformed;
    }
    network_connection_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index & 0xFFU);
    out.connected = w_value != 0U;
    return out;
}

core::error
connection_speed_change_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.u8(0U, k_class_in);
    w.u8(1U, k_notification_connection_speed_change);
    w.le16(2U, 0U);
    w.le16(4U, interface_number);
    w.le16(6U, 8U);
    w.le32(8U, dl_bit_rate);
    w.le32(12U, ul_bit_rate);
    return w.status();
}

core::result<connection_speed_change_notification>
connection_speed_change_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_class_in || bytes[1] != k_notification_connection_speed_change)
    {
        return core::error::malformed;
    }
    wire_reader r{bytes};
    const uint16_t w_value = r.le16(2U);
    const uint16_t w_index = r.le16(4U);
    const uint16_t w_length = r.le16(6U);
    const uint32_t dl = r.le32(8U);
    const uint32_t ul = r.le32(12U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    // CDC120 Table 21: wValue is zero, wLength is 8.
    if (w_value != 0U || w_length != 8U)
    {
        return core::error::malformed;
    }
    connection_speed_change_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index & 0xFFU);
    out.dl_bit_rate = dl;
    out.ul_bit_rate = ul;
    return out;
}

// ── link notification queue ──────────────────────────────────

core::error link_notification_queue::queue_link_state(const bool connected) noexcept
{
    m_pending.clear();
    if (!connected)
    {
        return m_pending.push(kind::disconnected);
    }
    const kind first =
        m_order == connect_order::connection_then_speed ? kind::connected : kind::speed_change;
    const kind second =
        m_order == connect_order::connection_then_speed ? kind::speed_change : kind::connected;
    const auto err = m_pending.push(first);
    if (err != core::error::ok)
    {
        return err;
    }
    return m_pending.push(second);
}

core::result<size_t> link_notification_queue::pop(const std::span<uint8_t> out) noexcept
{
    if (m_pending.empty())
    {
        return core::error::would_block;
    }
    size_t produced = 0U;
    core::error err = core::error::ok;
    if (m_pending.front() == kind::speed_change)
    {
        connection_speed_change_notification n{};
        n.interface_number = m_interface;
        n.dl_bit_rate = m_link_speed_bps;
        n.ul_bit_rate = m_link_speed_bps;
        err = n.encode(out);
        produced = connection_speed_change_notification::k_size;
    }
    else
    {
        network_connection_notification n{};
        n.interface_number = m_interface;
        n.connected = m_pending.front() == kind::connected;
        err = n.encode(out);
        produced = network_connection_notification::k_size;
    }
    if (err != core::error::ok)
    {
        return err;
    }
    if (!m_pending.drop_front())
    {
        return core::error::invalid_state;
    }
    return produced;
}

// ── framing ──────────────────────────────────────────────────

core::error ecm_validate_frame_excludes_fcs(const std::span<const uint8_t> frame,
                                            const size_t max_frame_bytes) noexcept
{
    if (frame.size() < bridge::network_interface::k_ethernet_header_bytes ||
        frame.size() > max_frame_bytes)
    {
        return core::error::invalid_length;
    }
    return core::error::ok;
}

// ── device ───────────────────────────────────────────────────

ecm_device::ecm_device(bridge::network_interface& net, const uint8_t comm_interface,
                       const uint8_t data_interface, const uint32_t link_speed_bps) noexcept
    : m_net(net)
    , m_comm_interface(comm_interface)
    , m_data_interface(data_interface)
    , m_notifications(comm_interface, link_speed_bps,
                      link_notification_queue::connect_order::connection_then_speed)
{
}

// ── requests ─────────────────────────────────────────────────

core::result<size_t> ecm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> /*data*/) noexcept
{
    if (setup.bm_request_type != k_class_out ||
        static_cast<uint8_t>(setup.w_index & 0xFFU) != m_comm_interface ||
        setup.b_request != k_request_set_ethernet_packet_filter)
    {
        return core::error::unsupported;
    }
    if (setup.w_length != 0U)
    {
        return core::error::stall;
    }
    m_packet_filter = static_cast<uint16_t>(setup.w_value & k_packet_type_mask);
    return size_t{0U};
}

core::error ecm_device::on_interface_changed(const uint8_t interface_number,
                                             const uint8_t alternate_setting) noexcept
{
    if (interface_number == m_comm_interface && interface_number != m_data_interface)
    {
        return alternate_setting == k_alt_idle ? core::error::ok : core::error::invalid_argument;
    }
    if (interface_number != m_data_interface)
    {
        return core::error::ok;
    }
    if (alternate_setting > k_alt_active)
    {
        return core::error::invalid_argument;
    }
    if (alternate_setting == k_alt_active)
    {
        const auto err = m_net.link_up();
        if (err != core::error::ok)
        {
            return err;
        }
        m_data_alt_active = true;
        return m_notifications.queue_link_state(true);
    }
    const bool was_active = m_data_alt_active;
    const auto err = m_net.link_down();
    if (err != core::error::ok)
    {
        return err;
    }
    m_data_alt_active = false;
    return was_active ? m_notifications.queue_link_state(false) : core::error::ok;
}

// ── data plane ───────────────────────────────────────────────

core::error ecm_device::feed_bulk_out(const std::span<const uint8_t> frame) noexcept
{
    if (!m_data_alt_active)
    {
        return core::error::invalid_state;
    }
    const auto err = ecm_validate_frame_excludes_fcs(frame, m_net.max_frame_bytes());
    if (err != core::error::ok)
    {
        return err;
    }
    return m_net.send_frame(frame);
}

core::result<size_t> ecm_device::pull_bulk_in(const std::span<uint8_t> out) noexcept
{
    if (!m_data_alt_active)
    {
        return core::error::invalid_state;
    }
    return m_net.poll_rx(out);
}

// ── notifications ────────────────────────────────────────────

core::result<size_t> ecm_device::pop_notification(const std::span<uint8_t> out) noexcept
{
    return m_notifications.pop(out);
}

} // namespace iris::cdc
