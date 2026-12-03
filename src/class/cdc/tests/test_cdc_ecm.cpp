// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_ecm.cpp
/// @brief CDC ECM packet filter, interfaces, notifications and data plane (USB-ECM-001).

#include "cdc_test_net.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

using iris::cdc::connection_speed_change_notification;
using iris::cdc::ecm_device;
using iris::cdc::ecm_validate_frame_excludes_fcs;
using iris::cdc::k_notification_connection_speed_change;
using iris::cdc::k_notification_network_connection;
using iris::cdc::k_packet_type_broadcast;
using iris::cdc::k_packet_type_promiscuous;
using iris::cdc::k_request_set_ethernet_packet_filter;
using iris::cdc::network_connection_notification;
using iris::cdc::test::recording_net;
using iris::core::error;
using iris::usb::setup_packet;

namespace
{

constexpr uint8_t k_comm = 2U;
constexpr uint8_t k_data = 3U;

setup_packet filter_request(const uint16_t filter, const uint8_t iface,
                            const uint16_t w_length = 0U)
{
    return setup_packet{0x21U, k_request_set_ethernet_packet_filter, filter, iface, w_length};
}

} // namespace

TEST(cdc_ecm, notification_codecs)
{
    network_connection_notification nc{};
    nc.connected = true;
    nc.interface_number = 4U;
    std::array<uint8_t, 8U> nc_bytes{};
    ASSERT_EQ(nc.encode(nc_bytes), error::ok);
    const std::array<uint8_t, 8U> nc_expected{{0xA1U, 0x00U, 1U, 0U, 4U, 0U, 0U, 0U}};
    EXPECT_EQ(nc_bytes, nc_expected);
    const auto nc_out = network_connection_notification::decode(nc_bytes);
    ASSERT_TRUE(nc_out.has_value());
    EXPECT_TRUE(nc_out.value().connected);

    connection_speed_change_notification sc{};
    sc.dl_bit_rate = 100'000'000U;
    sc.ul_bit_rate = 10'000'000U;
    std::array<uint8_t, 16U> sc_bytes{};
    ASSERT_EQ(sc.encode(sc_bytes), error::ok);
    EXPECT_EQ(sc_bytes[1], k_notification_connection_speed_change);
    EXPECT_EQ(sc_bytes[6], 8U);
    const auto sc_out = connection_speed_change_notification::decode(sc_bytes);
    ASSERT_TRUE(sc_out.has_value());
    EXPECT_EQ(sc_out.value().dl_bit_rate, 100'000'000U);
    EXPECT_EQ(sc_out.value().ul_bit_rate, 10'000'000U);
}

TEST(cdc_ecm, notification_decode_rejects_bad_fields)
{
    std::array<uint8_t, 16U> sc{};
    connection_speed_change_notification n{};
    ASSERT_EQ(n.encode(sc), error::ok);
    sc[2] = 1U; // wValue must be zero
    EXPECT_EQ(connection_speed_change_notification::decode(sc).err(), error::malformed);
    sc[2] = 0U;
    sc[6] = 4U;
    EXPECT_EQ(connection_speed_change_notification::decode(sc).err(), error::malformed);
    EXPECT_EQ(connection_speed_change_notification::decode(std::span<const uint8_t>(sc.data(), 15U))
                  .err(),
              error::invalid_length);

    std::array<uint8_t, 8U> nc{{0xA1U, k_notification_network_connection, 2U, 0U, 0U, 0U, 0U, 0U}};
    EXPECT_EQ(network_connection_notification::decode(nc).err(), error::malformed);
    nc[2] = 1U;
    nc[6] = 1U;
    EXPECT_EQ(network_connection_notification::decode(nc).err(), error::malformed);
}

TEST(cdc_ecm, packet_filter_uses_comm_interface_and_masks_reserved_bits)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    auto r = ecm.handle_request(filter_request(k_packet_type_promiscuous, k_comm), {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(ecm.packet_filter(), k_packet_type_promiscuous);

    r = ecm.handle_request(filter_request(0xFFE8U, k_comm), {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(ecm.packet_filter(), k_packet_type_broadcast);

    // Addressed to the data interface: not ours.
    EXPECT_EQ(ecm.handle_request(filter_request(1U, k_data), {}).err(), error::unsupported);
    // wLength must be zero.
    EXPECT_EQ(ecm.handle_request(filter_request(1U, k_comm, 2U), {}).err(), error::stall);
    // Wrong direction / unknown request.
    EXPECT_EQ(ecm.handle_request(
                     setup_packet{0xA1U, k_request_set_ethernet_packet_filter, 0U, k_comm, 0U}, {})
                  .err(),
              error::unsupported);
    EXPECT_EQ(ecm.handle_request(setup_packet{0x21U, 0x44U, 0U, k_comm, 0U}, {}).err(),
              error::unsupported);
}

TEST(cdc_ecm, set_interface_targets_data_interface_only)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    // SET_INTERFACE on the communications interface must not activate the data path.
    ASSERT_EQ(ecm.on_interface_changed(k_comm, 0U), error::ok);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_EQ(ecm.on_interface_changed(k_comm, 1U), error::invalid_argument);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_EQ(net.link_up_calls, 0U);

    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    EXPECT_TRUE(ecm.data_alt_active());
    EXPECT_TRUE(net.up);

    // Foreign interfaces are ignored.
    EXPECT_EQ(ecm.on_interface_changed(9U, 5U), error::ok);
    EXPECT_TRUE(ecm.data_alt_active());
}

TEST(cdc_ecm, rejects_undefined_alternate_setting)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    EXPECT_EQ(ecm.on_interface_changed(k_data, 2U), error::invalid_argument);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_EQ(net.link_up_calls, 0U);
}

TEST(cdc_ecm, link_errors_propagate_and_leave_state_unchanged)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    net.link_up_error = error::io_error;
    EXPECT_EQ(ecm.on_interface_changed(k_data, 1U), error::io_error);
    EXPECT_FALSE(ecm.data_alt_active());
    EXPECT_FALSE(ecm.has_pending_notification());

    net.link_up_error = error::ok;
    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    net.link_down_error = error::busy;
    EXPECT_EQ(ecm.on_interface_changed(k_data, 0U), error::busy);
    EXPECT_TRUE(ecm.data_alt_active());
}

TEST(cdc_ecm, link_state_change_queues_notifications)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data, 480'000'000U};
    std::array<uint8_t, ecm_device::k_max_notification_size> out{};
    EXPECT_EQ(ecm.pop_notification(out).err(), error::would_block);

    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    auto n = ecm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), network_connection_notification::k_size);
    const auto nc = network_connection_notification::decode(out);
    ASSERT_TRUE(nc.has_value());
    EXPECT_TRUE(nc.value().connected);
    EXPECT_EQ(nc.value().interface_number, k_comm);

    n = ecm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    ASSERT_EQ(n.value(), connection_speed_change_notification::k_size);
    const auto sc = connection_speed_change_notification::decode(out);
    ASSERT_TRUE(sc.has_value());
    EXPECT_EQ(sc.value().dl_bit_rate, 480'000'000U);
    EXPECT_FALSE(ecm.has_pending_notification());

    ASSERT_EQ(ecm.on_interface_changed(k_data, 0U), error::ok);
    n = ecm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    const auto down = network_connection_notification::decode(out);
    ASSERT_TRUE(down.has_value());
    EXPECT_FALSE(down.value().connected);
    EXPECT_FALSE(ecm.has_pending_notification());

    // Alt 0 while already idle does not emit a spurious disconnect.
    ASSERT_EQ(ecm.on_interface_changed(k_data, 0U), error::ok);
    EXPECT_FALSE(ecm.has_pending_notification());
}

TEST(cdc_ecm, repeated_toggles_never_overflow_notification_queue)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    for (int i = 0; i < 20; ++i)
    {
        ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
        ASSERT_EQ(ecm.on_interface_changed(k_data, 0U), error::ok);
    }
    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    std::array<uint8_t, 16U> out{};
    std::array<uint8_t, 7U> small{};
    EXPECT_EQ(ecm.pop_notification(small).err(), error::invalid_length);
    size_t count = 0U;
    while (ecm.pop_notification(out).has_value())
    {
        ++count;
    }
    EXPECT_EQ(count, 2U);
}

TEST(cdc_ecm, frame_validation_uses_max_frame_bytes)
{
    std::array<uint8_t, 14U> frame{};
    EXPECT_EQ(ecm_validate_frame_excludes_fcs(frame, 1514U), error::ok);
    std::array<uint8_t, 13U> short_frame{};
    EXPECT_EQ(ecm_validate_frame_excludes_fcs(short_frame, 1514U), error::invalid_length);

    recording_net net{};
    net.max_frame = 100U;
    ecm_device ecm{net, k_comm, k_data};
    EXPECT_EQ(ecm.feed_bulk_out(frame), error::invalid_state);
    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    ASSERT_EQ(ecm.feed_bulk_out(frame), error::ok);
    EXPECT_EQ(net.tx_len[0], 14U);

    std::array<uint8_t, 101U> too_big{};
    EXPECT_EQ(ecm.feed_bulk_out(too_big), error::invalid_length);
    EXPECT_EQ(ecm.feed_bulk_out(std::span<const uint8_t>(too_big.data(), 100U)), error::ok);
    EXPECT_EQ(net.tx_count, 2U);

    net.send_error = error::no_buffer;
    EXPECT_EQ(ecm.feed_bulk_out(frame), error::no_buffer);
}

TEST(cdc_ecm, pull_bulk_in_requires_active_data_interface)
{
    recording_net net{};
    ecm_device ecm{net, k_comm, k_data};
    std::array<uint8_t, 1514U> out{};
    EXPECT_EQ(ecm.pull_bulk_in(out).err(), error::invalid_state);
    ASSERT_EQ(ecm.on_interface_changed(k_data, 1U), error::ok);
    EXPECT_EQ(ecm.pull_bulk_in(out).err(), error::would_block);
    std::array<uint8_t, 60U> frame{};
    iris::cdc::test::fill_frame(frame, 0x10U);
    net.queue_rx(frame);
    const auto n = ecm.pull_bulk_in(out);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 60U);
    EXPECT_EQ(out[59], static_cast<uint8_t>(0x10U + 59U));
}
