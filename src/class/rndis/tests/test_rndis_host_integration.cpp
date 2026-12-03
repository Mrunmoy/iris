// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_rndis_host_integration.cpp
/// @brief MS-RNDIS initialization, MAC query, filter and PACKET_MSG integration.
#include "cdc_host_test_bus.hpp"
#include "iris/class/rndis/rndis_host.hpp"
namespace
{
using namespace iris;
using namespace iris::cdc::test;
// ── Ethernet round trip ──────────────────────────────────────
TEST(rndis_host_integration, initialize_mac_filter_and_bidirectional_packets)
{
    host_bus fixture{2, 0xFF};
    recording_net local{};
    recording_net remote{};
    remote.mac = {2, 0x11, 0x22, 0x33, 0x44, 0x55};
    rndis::rndis_device function{remote};
    rndis::rndis_host driver{fixture.host, local};
    fixture.start(driver, function, 2, 0xFF);
    ASSERT_TRUE(driver.ready());
    EXPECT_EQ(driver.mac_address(), remote.mac);
    EXPECT_EQ(driver.max_transfer_size(), function.device_max_transfer_size());
    EXPECT_EQ(function.packet_filter(), 0x0DU);
    std::array<uint8_t, 89U> frame{};
    fill_frame(frame, 22);
    local.queue_rx(frame);
    fixture.post_out();
    ASSERT_EQ(driver.poll_tx(), core::error::ok);
    fixture.pump();
    ASSERT_EQ(function.feed_bulk_out(
                  std::span<const uint8_t>{fixture.out}.first(fixture.completion.out_length)),
              core::error::ok);
    EXPECT_EQ(remote.tx_count, 1U);
    EXPECT_EQ(remote.tx_len[0], frame.size());
    EXPECT_EQ(remote.tx_last[0], frame.back());
    std::array<uint8_t, 2048U> bytes{};
    remote.queue_rx(frame);
    const core::result<size_t> produced = function.pull_bulk_in(bytes);
    ASSERT_TRUE(produced.has_value());
    fixture.send_in(std::span<uint8_t>{bytes}.first(produced.value()));
    EXPECT_EQ(local.tx_count, 1U);
    EXPECT_EQ(local.tx_len[0], frame.size());
    EXPECT_EQ(local.tx_first[0], frame.front());
    EXPECT_EQ(local.tx_last[0], frame.back());
    fixture.send_in(std::span<uint8_t>{bytes}.first(produced.value()));
    EXPECT_EQ(local.tx_count, 2U);
    EXPECT_EQ(driver.last_error(), core::error::ok);
    fixture.detach();
    EXPECT_FALSE(local.up);
    EXPECT_FALSE(driver.ready());
}
TEST(rndis_host_integration, wireless_controller_class_triple)
{
    host_bus fixture{1, 3, 0xE0};
    recording_net local{};
    recording_net remote{};
    rndis::rndis_device function{remote};
    rndis::rndis_host driver{fixture.host, local};
    fixture.start(driver, function, 1, 3, 0xE0);
    ASSERT_TRUE(driver.ready());
    EXPECT_EQ(driver.mac_address(), remote.mac);
    fixture.detach();
}
// ── protocol validation ──────────────────────────────────────
TEST(rndis_host_integration, mismatched_request_id_prevents_link_up)
{
    host_bus fixture{2, 0xFF};
    recording_net local{};
    recording_net remote{};
    rndis::rndis_device function{remote};
    rndis::rndis_host driver{fixture.host, local};
    fixture.completion.corrupt_response = true;
    fixture.start(driver, function, 2, 0xFF);
    EXPECT_FALSE(driver.ready());
    EXPECT_FALSE(local.up);
    EXPECT_EQ(driver.last_error(), core::error::malformed);
    fixture.detach();
}
TEST(rndis_host_integration, legacy_layout_without_union)
{
    host_bus fixture{2, 0xFF};
    recording_net local{};
    recording_net remote{};
    fixture.descriptors.config[25] = 0x7F; // Unknown functional descriptor instead of Union.
    rndis::rndis_device function{remote};
    rndis::rndis_host driver{fixture.host, local};
    fixture.start(driver, function, 2, 0xFF);
    EXPECT_TRUE(driver.ready());
    EXPECT_EQ(driver.mac_address(), remote.mac);
    fixture.detach();
}
} // namespace
