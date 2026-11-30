// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_ecm.cpp
/// @brief CDC ECM packet filter, notifications, frame helper (USB-ECM-001).

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::bridge::network_interface;
using iris::cdc::connection_speed_change_notification;
using iris::cdc::ecm_device;
using iris::cdc::ecm_validate_frame_excludes_fcs;
using iris::cdc::k_notification_connection_speed_change;
using iris::cdc::k_notification_network_connection;
using iris::cdc::k_packet_type_promiscuous;
using iris::cdc::k_request_set_ethernet_packet_filter;
using iris::cdc::network_connection_notification;
using iris::core::error;
using iris::usb::setup_packet;

namespace
{

class stub_net final : public network_interface
{
public:
    [[nodiscard]] error link_up() noexcept override
    {
        up = true;
        return error::ok;
    }
    [[nodiscard]] error link_down() noexcept override
    {
        up = false;
        return error::ok;
    }
    [[nodiscard]] error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        last_tx = frame.size();
        return error::ok;
    }
    [[nodiscard]] iris::core::result<size_t>
    poll_rx(std::span<uint8_t> /*buffer*/) noexcept override
    {
        return error::would_block;
    }
    [[nodiscard]] size_t mtu() const noexcept override
    {
        return 1514U;
    }
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return mac;
    }

    bool up{false};
    size_t last_tx{0U};
    std::array<uint8_t, 6U> mac{{0x02U, 0U, 0U, 0U, 0U, 1U}};
};

} // namespace

TEST(cdc_ecm, packet_filter_and_notifications)
{
    stub_net net{};
    ecm_device ecm{net, 0U};
    setup_packet set_filter{0x21U, k_request_set_ethernet_packet_filter, k_packet_type_promiscuous,
                            0U, 0U};
    auto r = ecm.handle_request(set_filter, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(ecm.packet_filter(), k_packet_type_promiscuous);

    network_connection_notification nc{};
    nc.connected = true;
    std::array<uint8_t, 8U> nc_bytes{};
    ASSERT_EQ(nc.encode(nc_bytes), error::ok);
    EXPECT_EQ(nc_bytes[1], k_notification_network_connection);
    EXPECT_EQ(nc_bytes[2], 1U);

    connection_speed_change_notification sc{};
    sc.dl_bit_rate = 100'000'000U;
    sc.ul_bit_rate = 100'000'000U;
    std::array<uint8_t, 16U> sc_bytes{};
    ASSERT_EQ(sc.encode(sc_bytes), error::ok);
    EXPECT_EQ(sc_bytes[1], k_notification_connection_speed_change);
    const auto sc_out = connection_speed_change_notification::decode(sc_bytes);
    ASSERT_TRUE(sc_out.has_value());
    EXPECT_EQ(sc_out.value().dl_bit_rate, 100'000'000U);
}

TEST(cdc_ecm, frame_excludes_fcs_and_bulk)
{
    std::array<uint8_t, 14U> frame{};
    EXPECT_EQ(ecm_validate_frame_excludes_fcs(frame, 1514U), error::ok);
    std::array<uint8_t, 13U> short_frame{};
    EXPECT_EQ(ecm_validate_frame_excludes_fcs(short_frame, 1514U), error::invalid_length);

    stub_net net{};
    ecm_device ecm{net, 1U};
    EXPECT_EQ(ecm.feed_bulk_out(frame), error::invalid_state);
    ASSERT_EQ(ecm.on_interface_changed(1U, 1U), error::ok);
    EXPECT_TRUE(ecm.data_alt_active());
    EXPECT_TRUE(net.up);
    ASSERT_EQ(ecm.feed_bulk_out(frame), error::ok);
    EXPECT_EQ(net.last_tx, 14U);
}
