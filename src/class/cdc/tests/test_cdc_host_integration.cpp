// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_host_integration.cpp
/// @brief USB-ACM-001, USB-ECM-001, USB-NCM-001 host/device wire regressions.
#include "cdc_host_test_bus.hpp"
#include "iris/class/cdc/acm_host.hpp"
#include "iris/class/cdc/ecm_host.hpp"
#include "iris/class/cdc/ncm_host.hpp"
namespace
{
using namespace iris;
using namespace iris::cdc::test;
// ── serial round trip ────────────────────────────────────────
TEST(cdc_host_integration, acm_control_and_bidirectional_serial)
{
    host_bus fixture{2};
    cdc::acm_device function{};
    cdc::acm_host driver{fixture.host};
    fixture.start(driver, function, 2);
    ASSERT_EQ(driver.last_error(), core::error::ok);
    cdc::line_coding coding{};
    coding.dw_dte_rate = 115200;
    ASSERT_EQ(driver.set_line_coding(coding), core::error::ok);
    EXPECT_EQ(driver.get_line_coding(), core::error::busy);
    fixture.pump();
    ASSERT_EQ(function.coding().dw_dte_rate, 115200U);
    ASSERT_EQ(driver.get_line_coding(), core::error::ok);
    fixture.pump();
    EXPECT_EQ(driver.last_line_coding().dw_dte_rate, 115200U);
    EXPECT_EQ(driver.last_line_coding().b_data_bits, 8U);
    EXPECT_EQ(driver.last_line_coding().b_parity_type, 0U);
    EXPECT_EQ(driver.last_line_coding().b_char_format, 0U);
    ASSERT_EQ(driver.set_control_line_state(true, true), core::error::ok);
    fixture.pump();
    EXPECT_EQ(function.control_line_state(), 3U);
    std::array<uint8_t, 71U> serial{};
    fill_frame(serial, 19);
    fixture.post_out();
    ASSERT_EQ(driver.send_data(serial), core::error::ok);
    EXPECT_EQ(driver.send_data(serial), core::error::busy);
    fixture.pump();
    ASSERT_EQ(fixture.completion.out_length, serial.size());
    EXPECT_TRUE(std::equal(serial.begin(), serial.end(), fixture.out.begin()));
    fixture.send_in(serial);
    std::array<uint8_t, 80U> received{};
    const core::result<size_t> count = driver.poll_rx(received);
    ASSERT_TRUE(count.has_value());
    EXPECT_EQ(count.value(), serial.size());
    EXPECT_TRUE(std::equal(serial.begin(), serial.end(), received.begin()));
    fixture.send_in(serial);
    const core::result<size_t> again = driver.poll_rx(received);
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(again.value(), serial.size());
    fixture.detach();
    EXPECT_EQ(driver.send_data(serial), core::error::invalid_state);
}
// ── Ethernet round trips ─────────────────────────────────────
TEST(cdc_host_integration, ecm_alternate_filter_and_frames)
{
    host_bus fixture{6};
    recording_net local{};
    recording_net remote{};
    cdc::ecm_device function{remote};
    cdc::ecm_host driver{fixture.host, local};
    fixture.start(driver, function, 6);
    ASSERT_TRUE(driver.ready());
    ASSERT_TRUE(local.up);
    ASSERT_TRUE(remote.up);
    EXPECT_EQ(function.packet_filter(), 0x0EU);
    std::array<uint8_t, 97U> frame{};
    fill_frame(frame, 33);
    local.queue_rx(frame);
    fixture.post_out();
    ASSERT_EQ(driver.poll_tx(), core::error::ok);
    fixture.pump();
    ASSERT_EQ(fixture.completion.out_length, frame.size());
    EXPECT_TRUE(std::equal(frame.begin(), frame.end(), fixture.out.begin()));
    ASSERT_EQ(function.feed_bulk_out(
                  std::span<const uint8_t>{fixture.out}.first(fixture.completion.out_length)),
              core::error::ok);
    EXPECT_EQ(remote.tx_count, 1U);
    remote.queue_rx(frame);
    std::array<uint8_t, 2048U> bytes{};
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
TEST(cdc_host_integration, ncm_parameters_and_multiple_datagrams)
{
    host_bus fixture{13};
    recording_net local{};
    recording_net remote{};
    cdc::ncm_device function{remote};
    cdc::ncm_host driver{fixture.host, local};
    fixture.start(driver, function, 13);
    ASSERT_TRUE(driver.ready());
    ASSERT_TRUE(remote.up);
    std::array<uint8_t, 99U> frame{};
    fill_frame(frame, 42);
    local.queue_rx(frame);
    fixture.post_out();
    ASSERT_EQ(driver.poll_tx(), core::error::ok);
    fixture.pump();
    const core::result<size_t> fed = function.feed_bulk_out(
        std::span<const uint8_t>{fixture.out}.first(fixture.completion.out_length));
    ASSERT_TRUE(fed.has_value());
    EXPECT_EQ(fed.value(), 1U);
    EXPECT_EQ(remote.tx_first[0], frame.front());
    std::array<uint8_t, 2048U> bytes{};
    remote.queue_rx(frame);
    const core::result<size_t> produced = function.pull_bulk_in(bytes);
    ASSERT_TRUE(produced.has_value());
    fixture.send_in(std::span<uint8_t>{bytes}.first(produced.value()));
    EXPECT_EQ(local.tx_count, 1U);
    std::array<uint8_t, 55U> second{};
    fill_frame(second, 71);
    const std::array<std::span<const uint8_t>, 2U> frames{frame, second};
    const core::result<size_t> multi = cdc::build_ntb16(bytes, 9, frames);
    ASSERT_TRUE(multi.has_value());
    fixture.send_in(std::span<uint8_t>{bytes}.first(multi.value()));
    EXPECT_EQ(local.tx_count, 3U);
    EXPECT_EQ(local.tx_len[1], frame.size());
    EXPECT_EQ(local.tx_len[2], second.size());
    EXPECT_EQ(local.tx_first[2], second.front());
    EXPECT_EQ(local.tx_last[2], second.back());
    EXPECT_EQ(driver.last_error(), core::error::ok);
    fixture.detach();
    EXPECT_FALSE(local.up);
}
// ── bounds and lifecycle regressions ──────────────────────────
TEST(cdc_host_integration, acm_packet_boundary_partial_reads_and_cancellation)
{
    host_bus fixture{2};
    cdc::acm_device function{};
    cdc::acm_host driver{fixture.host};
    fixture.start(driver, function, 2);
    std::array<uint8_t, 128U> serial{};
    fill_frame(serial, 7);
    fixture.post_out();
    ASSERT_EQ(driver.send_data(serial), core::error::ok);
    fixture.pump();
    EXPECT_EQ(fixture.completion.out_length, serial.size());
    EXPECT_TRUE(std::equal(serial.begin(), serial.end(), fixture.out.begin()));
    fixture.send_in(serial);
    std::array<uint8_t, 64U> half{};
    const core::result<size_t> first = driver.poll_rx(half);
    ASSERT_TRUE(first.has_value());
    EXPECT_EQ(first.value(), 64U);
    EXPECT_TRUE(std::equal(half.begin(), half.end(), serial.begin()));
    const core::result<size_t> second = driver.poll_rx(half);
    ASSERT_TRUE(second.has_value());
    EXPECT_EQ(second.value(), 64U);
    EXPECT_TRUE(std::equal(half.begin(), half.end(), serial.begin() + 64));
    ASSERT_EQ(driver.get_line_coding(), core::error::ok);
    ASSERT_EQ(driver.send_data(serial), core::error::ok);
    fixture.detach();
    EXPECT_EQ(driver.poll_rx(half).err(), core::error::invalid_state);
}
TEST(cdc_host_integration, rejects_malformed_union_and_split_alternates)
{
    host_bus fixture{6};
    recording_net net{};
    cdc::ecm_host driver{fixture.host, net};
    host::interface_binding binding{};
    binding.interface_class = 2;
    binding.interface_sub_class = 6;
    binding.config_descriptor =
        std::span<const uint8_t>{fixture.descriptors.config}.first(fixture.descriptors.length);
    fixture.descriptors.config[23] = 4; // Truncated Union must not select an unrelated interface.
    EXPECT_EQ(driver.on_bound(binding), core::error::malformed);
    fixture.descriptors.config[23] = 5;
    fixture.descriptors.config[27] = 2;
    EXPECT_EQ(driver.on_bound(binding), core::error::malformed);
    fixture.descriptors.config[27] = 1;
    const std::array<uint8_t, 7U> in_endpoint{7, 5, 0x81, 2, 64, 0, 0};
    const std::array<uint8_t, 9U> alternate{9, 4, 1, 2, 1, 0x0A, 0, 0, 0};
    std::copy(alternate.begin(), alternate.end(), fixture.descriptors.config.begin() + 60);
    std::copy(in_endpoint.begin(), in_endpoint.end(), fixture.descriptors.config.begin() + 69);
    binding.config_descriptor = std::span<const uint8_t>{fixture.descriptors.config}.first(76);
    EXPECT_EQ(driver.on_bound(binding), core::error::malformed);
    EXPECT_FALSE(net.up);
}
TEST(cdc_host_integration, ncm_rejects_invalid_parameters_before_link_up)
{
    host_bus fixture{13};
    recording_net local{};
    recording_net remote{};
    cdc::ncm_config config{};
    config.params.w_ndp_out_divisor = 0;
    cdc::ncm_device function{remote, config};
    cdc::ncm_host driver{fixture.host, local};
    fixture.start(driver, function, 13);
    EXPECT_FALSE(driver.ready());
    EXPECT_FALSE(local.up);
    EXPECT_FALSE(remote.up);
    EXPECT_EQ(driver.last_error(), core::error::malformed);
    fixture.detach();
}
TEST(cdc_host_integration, ncm_honors_negotiated_payload_and_table_alignment)
{
    host_bus fixture{13};
    recording_net local{};
    recording_net remote{};
    cdc::ncm_config config{};
    config.params.w_ndp_out_divisor = 32;
    config.params.w_ndp_out_payload_remainder = 6;
    config.params.w_ndp_out_alignment = 16;
    cdc::ncm_device function{remote, config};
    cdc::ncm_host driver{fixture.host, local};
    fixture.start(driver, function, 13);
    ASSERT_TRUE(driver.ready());
    std::array<uint8_t, 100U> frame{};
    fill_frame(frame, 13);
    fixture.post_out();
    ASSERT_EQ(driver.send_frame(frame), core::error::ok);
    fixture.pump();
    const std::span<const uint8_t> ntb{fixture.out.data(), fixture.completion.out_length};
    const core::result<cdc::nth16> header = cdc::nth16::decode(ntb);
    ASSERT_TRUE(header.has_value());
    EXPECT_EQ(header.value().w_ndp_index % 16, 0);
    const core::result<cdc::ndp16<1U>> table =
        cdc::ndp16<1U>::decode(ntb.subspan(header.value().w_ndp_index));
    ASSERT_TRUE(table.has_value());
    EXPECT_EQ((table.value().datagrams[0].index + 14) % 32, 6);
    const core::result<size_t> fed = function.feed_bulk_out(ntb);
    ASSERT_TRUE(fed.has_value());
    EXPECT_EQ(fed.value(), 1U);
    EXPECT_TRUE(
        std::equal(frame.begin(), frame.end(), ntb.begin() + table.value().datagrams[0].index));
    fixture.detach();
}
TEST(cdc_host_integration, ecm_malformed_receive_does_not_stop_next_frame)
{
    host_bus fixture{6};
    recording_net local{};
    recording_net remote{};
    cdc::ecm_device function{remote};
    cdc::ecm_host driver{fixture.host, local};
    fixture.start(driver, function, 6);
    ASSERT_TRUE(driver.ready());
    std::array<uint8_t, 3U> bad{};
    fixture.send_in(bad);
    EXPECT_EQ(driver.last_error(), core::error::invalid_length);
    EXPECT_EQ(local.tx_count, 0U);
    std::array<uint8_t, 65U> good{};
    fill_frame(good, 2);
    fixture.send_in(good);
    EXPECT_EQ(local.tx_count, 1U);
    fixture.detach();
}
} // namespace
