// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ecm.cpp
/// @brief CDC ECM packet filter, notifications, and frame helper (USB-ECM-001).

#include "iris/class/cdc/ecm.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::cdc
{

core::error network_connection_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = 0xA1U;
    out[1] = k_notification_network_connection;
    (void)core::store_le16(out, 2U, connected ? uint16_t{1U} : uint16_t{0U});
    (void)core::store_le16(out, 4U, interface_number);
    (void)core::store_le16(out, 6U, 0U);
    return core::error::ok;
}

core::result<network_connection_notification>
network_connection_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != 0xA1U || bytes[1] != k_notification_network_connection)
    {
        return core::error::malformed;
    }
    const auto w_value = core::load_le16(bytes, 2U);
    const auto w_index = core::load_le16(bytes, 4U);
    const auto w_length = core::load_le16(bytes, 6U);
    if (!w_value.has_value() || !w_index.has_value() || !w_length.has_value())
    {
        return core::error::invalid_length;
    }
    if (w_length.value() != 0U || w_value.value() > 1U)
    {
        return core::error::malformed;
    }
    network_connection_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index.value() & 0xFFU);
    out.connected = w_value.value() != 0U;
    return out;
}

core::error
connection_speed_change_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = 0xA1U;
    out[1] = k_notification_connection_speed_change;
    (void)core::store_le16(out, 2U, 0U);
    (void)core::store_le16(out, 4U, interface_number);
    (void)core::store_le16(out, 6U, 8U);
    (void)core::store_le32(out, 8U, dl_bit_rate);
    (void)core::store_le32(out, 12U, ul_bit_rate);
    return core::error::ok;
}

core::result<connection_speed_change_notification>
connection_speed_change_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != 0xA1U || bytes[1] != k_notification_connection_speed_change)
    {
        return core::error::malformed;
    }
    const auto w_length = core::load_le16(bytes, 6U);
    const auto w_index = core::load_le16(bytes, 4U);
    const auto dl = core::load_le32(bytes, 8U);
    const auto ul = core::load_le32(bytes, 12U);
    if (!w_length.has_value() || !w_index.has_value() || !dl.has_value() || !ul.has_value())
    {
        return core::error::invalid_length;
    }
    if (w_length.value() != 8U)
    {
        return core::error::malformed;
    }
    connection_speed_change_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index.value() & 0xFFU);
    out.dl_bit_rate = dl.value();
    out.ul_bit_rate = ul.value();
    return out;
}

core::error ecm_validate_frame_excludes_fcs(const std::span<const uint8_t> frame,
                                            const size_t max_segment) noexcept
{
    if (frame.size() < 14U || frame.size() > max_segment)
    {
        return core::error::invalid_length;
    }
    return core::error::ok;
}

ecm_device::ecm_device(bridge::network_interface& net, const uint8_t interface_number) noexcept
    : m_net(net)
    , m_interface(interface_number)
{
}

core::result<size_t> ecm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> /*data*/) noexcept
{
    constexpr uint8_t k_class_out = 0x21U;
    if (setup.bm_request_type != k_class_out ||
        static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }
    if (setup.b_request != k_request_set_ethernet_packet_filter || setup.w_length != 0U)
    {
        return core::error::unsupported;
    }
    m_packet_filter = setup.w_value;
    return size_t{0U};
}

core::error ecm_device::on_interface_changed(const uint8_t interface_number,
                                             const uint8_t alternate_setting) noexcept
{
    if (interface_number == m_interface)
    {
        m_data_alt_active = alternate_setting != 0U;
        if (!m_data_alt_active)
        {
            (void)m_net.link_down();
        }
        else
        {
            (void)m_net.link_up();
        }
    }
    return core::error::ok;
}

core::error ecm_device::feed_bulk_out(const std::span<const uint8_t> frame) noexcept
{
    if (!m_data_alt_active)
    {
        return core::error::invalid_state;
    }
    const auto err = ecm_validate_frame_excludes_fcs(frame, m_net.mtu());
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

} // namespace iris::cdc
