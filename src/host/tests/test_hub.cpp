// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hub.cpp
/// @brief Hub descriptor / port status / TT route (USB-HUB-001, USB-HUB-003).
/// @note Spec: USB-2.0 §11.23.2.1 (printed pp.445–446); §11.24.2.7 (pp.453–455); §11.14.

#include "iris/core/error.hpp"
#include "iris/host/hub.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::core::error;
using iris::host::hub_descriptor;
using iris::host::k_hub_descriptor_type;
using iris::host::k_port_connection;
using iris::host::k_port_reset;
using iris::host::make_tt_route;
using iris::host::port_status;

TEST(hub, decode_hub_descriptor)
{
    // USB-2.0 Table 11-13: bLength, bDescriptorType=0x29, bNbrPorts, wHubCharacteristics...
    std::array<uint8_t, 9U> bytes{
        0x09U, k_hub_descriptor_type, 0x04U, 0x29U, 0x00U, 0x32U, 0x64U, 0x00U, 0xFFU};
    const auto decoded = hub_descriptor::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_nbr_ports, 4U);
    EXPECT_EQ(decoded.value().w_hub_characteristics, 0x0029U);
    EXPECT_EQ(decoded.value().b_pwr_on_2_good, 0x32U);
    EXPECT_EQ(decoded.value().b_hub_contr_current, 0x64U);
}

TEST(hub, reject_wrong_type)
{
    std::array<uint8_t, 7U> bytes{0x07U, 0x01U, 0x01U, 0x00U, 0x00U, 0x00U, 0x00U};
    EXPECT_EQ(hub_descriptor::decode(bytes).err(), error::malformed);
}

TEST(hub, decode_port_status)
{
    // wPortStatus: CONNECTION|ENABLE|POWER|HIGH_SPEED; wPortChange: C_PORT_CONNECTION.
    std::array<uint8_t, 4U> bytes{0x03U, 0x05U, 0x01U, 0x00U};
    const auto decoded = port_status::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_TRUE(decoded.value().connected());
    EXPECT_TRUE(decoded.value().enabled());
    EXPECT_TRUE(decoded.value().power());
    EXPECT_TRUE(decoded.value().high_speed());
    EXPECT_EQ(decoded.value().change, 0x0001U);
}

TEST(hub, feature_selectors_match_table)
{
    // USB-2.0 Table 11-17.
    EXPECT_EQ(k_port_connection, 0U);
    EXPECT_EQ(k_port_reset, 4U);
}

TEST(hub, tt_route_bookkeeping)
{
    // USB-HUB-003: split route carries hub address + downstream port.
    const auto route = make_tt_route(5U, 3U);
    EXPECT_EQ(route.hub_address, 5U);
    EXPECT_EQ(route.hub_port, 3U);
}

// ── USB-HUB-001 / USB-HUB-002 ──────────────────────────────────
TEST(hub, requests_bitmap_and_tracker)
{
    using namespace iris::host;
    const auto descriptor = make_get_hub_descriptor(9U);
    EXPECT_EQ(descriptor.bm_request_type, 0xA0U);
    EXPECT_EQ(descriptor.w_value, 0x2900U);
    EXPECT_EQ(descriptor.w_length, 9U);
    EXPECT_EQ(make_get_hub_status().w_length, 4U);
    EXPECT_EQ(make_get_port_status(3U).w_index, 3U);
    EXPECT_EQ(make_set_port_feature(2U, k_port_power).b_request, 3U);
    EXPECT_EQ(make_clear_port_feature(2U, k_c_port_reset).b_request, 1U);
    std::array<uint8_t, 2U> bitmap{0x03U, 0xFFU};
    EXPECT_EQ(decode_status_change_bitmap(bitmap, 9U).value(), 0x303U);
    EXPECT_EQ(decode_status_change_bitmap({}, 9U).err(), iris::core::error::invalid_length);
    EXPECT_EQ(decode_status_change_bitmap(bitmap, 0U).err(), iris::core::error::invalid_argument);
    hub_port_tracker tracker;
    hub_descriptor desc{};
    desc.b_nbr_ports = 9U;
    desc.b_pwr_on_2_good = 5U;
    ASSERT_EQ(tracker.configure(desc, 100U), iris::core::error::ok);
    EXPECT_FALSE(tracker.power_ready(10099U));
    EXPECT_TRUE(tracker.power_ready(10100U));
    ASSERT_EQ(tracker.observe_changes(bitmap), iris::core::error::ok);
    EXPECT_EQ(tracker.pending_changes(), 0x303U);
    ASSERT_EQ(tracker.update(2U, port_status{0x1BU, 0x10U}), iris::core::error::ok);
    const auto status = tracker.status(2U);
    ASSERT_TRUE(status.has_value());
    EXPECT_TRUE(status.value().connected());
    EXPECT_TRUE(status.value().enabled());
    EXPECT_TRUE(status.value().reset());
    EXPECT_TRUE(status.value().overcurrent());
    tracker.acknowledge(0xFFFFFFFFU);
    EXPECT_EQ(tracker.pending_changes(), 0U);
    EXPECT_EQ(tracker.update(0U, {}), iris::core::error::invalid_argument);
    EXPECT_EQ(tracker.status(10U).err(), iris::core::error::invalid_argument);
    desc.b_nbr_ports = 32U;
    EXPECT_EQ(tracker.configure(desc, 0U), iris::core::error::invalid_argument);
}
