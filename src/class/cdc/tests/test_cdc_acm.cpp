// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_acm.cpp
/// @brief CDC ACM requests and SERIAL_STATE (USB-ACM-001).

#include "iris/class/cdc/acm.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

using iris::cdc::acm_device;
using iris::cdc::k_acm_cap_line;
using iris::cdc::k_acm_cap_send_break;
using iris::cdc::k_control_line_dtr;
using iris::cdc::k_control_line_rts;
using iris::cdc::k_request_get_line_coding;
using iris::cdc::k_request_send_break;
using iris::cdc::k_request_set_control_line_state;
using iris::cdc::k_request_set_line_coding;
using iris::cdc::k_serial_state_break;
using iris::cdc::k_serial_state_overrun;
using iris::cdc::k_serial_state_parity;
using iris::cdc::k_serial_state_rx_carrier;
using iris::cdc::k_serial_state_tx_carrier;
using iris::cdc::line_coding;
using iris::cdc::serial_state_notification;
using iris::core::error;
using iris::usb::setup_packet;

namespace
{

constexpr uint8_t k_out = 0x21U;
constexpr uint8_t k_in = 0xA1U;

acm_device make_acm()
{
    return acm_device{0U, static_cast<uint8_t>(k_acm_cap_line | k_acm_cap_send_break)};
}

error set_coding(acm_device& acm, std::array<uint8_t, 7U> bytes, const uint16_t w_length = 7U)
{
    const setup_packet req{k_out, k_request_set_line_coding, 0U, 0U, w_length};
    const auto r = acm.handle_request(req, std::span<uint8_t>(bytes.data(), w_length));
    return r.has_value() ? error::ok : r.err();
}

} // namespace

TEST(cdc_acm, line_coding_round_trip)
{
    line_coding in{};
    in.dw_dte_rate = 9600U;
    std::array<uint8_t, 7U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0x80U);
    EXPECT_EQ(bytes[1], 0x25U);
    const auto out = line_coding::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().dw_dte_rate, 9600U);
    EXPECT_EQ(out.value().b_data_bits, 8U);
    std::array<uint8_t, 6U> small{};
    EXPECT_EQ(in.encode(small), error::invalid_length);
    EXPECT_EQ(line_coding::decode(small).err(), error::invalid_length);
}

TEST(cdc_acm, line_coding_validation_table_17)
{
    line_coding c{};
    for (const uint8_t bits : std::array<uint8_t, 5U>{{5U, 6U, 7U, 8U, 16U}})
    {
        c.b_data_bits = bits;
        EXPECT_TRUE(c.is_valid()) << int{bits};
    }
    for (const uint8_t bits : std::array<uint8_t, 5U>{{0U, 4U, 9U, 15U, 17U}})
    {
        c.b_data_bits = bits;
        EXPECT_FALSE(c.is_valid()) << int{bits};
    }
    c.b_data_bits = 8U;
    c.b_char_format = 2U;
    c.b_parity_type = 4U;
    EXPECT_TRUE(c.is_valid());
    c.b_char_format = 3U;
    EXPECT_FALSE(c.is_valid());
    c.b_char_format = 0U;
    c.b_parity_type = 5U;
    EXPECT_FALSE(c.is_valid());
}

TEST(cdc_acm, set_get_line_coding_and_control)
{
    acm_device acm = make_acm();
    ASSERT_EQ(set_coding(acm, {{0x00U, 0xC2U, 0x01U, 0x00U, 2U, 2U, 7U}}), error::ok);
    EXPECT_EQ(acm.coding().dw_dte_rate, 115200U);
    EXPECT_EQ(acm.coding().b_char_format, 2U);
    EXPECT_EQ(acm.coding().b_parity_type, 2U);
    EXPECT_EQ(acm.coding().b_data_bits, 7U);

    std::array<uint8_t, 7U> got{};
    const setup_packet get_coding{k_in, k_request_get_line_coding, 0U, 0U, 7U};
    auto r = acm.handle_request(get_coding, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 7U);
    EXPECT_EQ(got[1], 0xC2U);
    EXPECT_EQ(got[6], 7U);

    const setup_packet set_lines{k_out, k_request_set_control_line_state,
                                 static_cast<uint16_t>(k_control_line_dtr | k_control_line_rts), 0U,
                                 0U};
    r = acm.handle_request(set_lines, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(acm.control_line_state(),
              static_cast<uint16_t>(k_control_line_dtr | k_control_line_rts));

    const setup_packet brk{k_out, k_request_send_break, 100U, 0U, 0U};
    r = acm.handle_request(brk, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(acm.break_duration_ms(), 100U);
}

TEST(cdc_acm, get_line_coding_short_wlength_truncates_instead_of_stalling)
{
    acm_device acm = make_acm();
    for (uint16_t w_length = 1U; w_length < 7U; ++w_length)
    {
        std::array<uint8_t, 7U> got{};
        const setup_packet req{k_in, k_request_get_line_coding, 0U, 0U, w_length};
        const auto r = acm.handle_request(req, std::span<uint8_t>(got.data(), w_length));
        ASSERT_TRUE(r.has_value()) << w_length;
        EXPECT_EQ(r.value(), w_length);
        EXPECT_EQ(got[0], 0x00U); // 115200 = 0x0001C200
        if (w_length > 1U)
        {
            EXPECT_EQ(got[1], 0xC2U);
        }
    }
    // A larger data buffer than wLength must still respect wLength.
    std::array<uint8_t, 64U> big{};
    const setup_packet req{k_in, k_request_get_line_coding, 0U, 0U, 3U};
    const auto r = acm.handle_request(req, big);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 3U);
    EXPECT_EQ(big[3], 0U);
}

TEST(cdc_acm, set_line_coding_rejects_invalid_values)
{
    acm_device acm = make_acm();
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 3U, 0U, 8U}}), error::stall);     // stop
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 0U, 5U, 8U}}), error::stall);     // parity
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 0U, 0U, 9U}}), error::stall);     // bits
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 0U, 0U, 4U}}), error::stall);     // bits
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 0U, 0U, 8U}}, 6U), error::stall); // wLength
    EXPECT_EQ(acm.coding().dw_dte_rate, 115200U);                                       // unchanged
    EXPECT_EQ(set_coding(acm, {{0x80U, 0x25U, 0U, 0U, 0U, 0U, 16U}}), error::ok);
    EXPECT_EQ(acm.coding().b_data_bits, 16U);
}

TEST(cdc_acm, set_line_coding_rejects_wlength_mismatch_with_long_data)
{
    acm_device acm = make_acm();
    std::array<uint8_t, 8U> data{{0x80U, 0x25U, 0U, 0U, 0U, 0U, 8U, 0U}};
    const setup_packet req{k_out, k_request_set_line_coding, 0U, 0U, 8U};
    EXPECT_EQ(acm.handle_request(req, data).err(), error::stall);
}

TEST(cdc_acm, control_line_state_masks_reserved_bits)
{
    acm_device acm = make_acm();
    const setup_packet req{k_out, k_request_set_control_line_state, 0xFFFFU, 0U, 0U};
    ASSERT_TRUE(acm.handle_request(req, {}).has_value());
    EXPECT_EQ(acm.control_line_state(), 0x0003U);
}

TEST(cdc_acm, rejects_foreign_or_unsupported_requests)
{
    acm_device acm{1U, 0U};
    std::array<uint8_t, 7U> buf{};
    const setup_packet wrong_iface{k_in, k_request_get_line_coding, 0U, 0U, 7U};
    EXPECT_EQ(acm.handle_request(wrong_iface, buf).err(), error::unsupported);
    const setup_packet no_cap{k_in, k_request_get_line_coding, 0U, 1U, 7U};
    EXPECT_EQ(acm.handle_request(no_cap, buf).err(), error::unsupported);
    const setup_packet no_break{k_out, k_request_send_break, 10U, 1U, 0U};
    EXPECT_EQ(acm.handle_request(no_break, {}).err(), error::unsupported);

    acm_device full = make_acm();
    const setup_packet wrong_dir{k_out, k_request_get_line_coding, 0U, 0U, 7U};
    EXPECT_EQ(full.handle_request(wrong_dir, buf).err(), error::unsupported);
    const setup_packet vendor{0x41U, k_request_get_line_coding, 0U, 0U, 7U};
    EXPECT_EQ(full.handle_request(vendor, buf).err(), error::unsupported);
    const setup_packet unknown{k_out, 0x7FU, 0U, 0U, 0U};
    EXPECT_EQ(full.handle_request(unknown, {}).err(), error::unsupported);
}

TEST(cdc_acm, serial_state_notification_codec)
{
    serial_state_notification n{};
    n.interface_number = 2U;
    n.uart_state = 0x0003U;
    std::array<uint8_t, 10U> bytes{};
    ASSERT_EQ(n.encode(bytes), error::ok);
    const std::array<uint8_t, 10U> expected{{0xA1U, 0x20U, 0U, 0U, 2U, 0U, 2U, 0U, 3U, 0U}};
    EXPECT_EQ(bytes, expected);
    const auto out = serial_state_notification::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().uart_state, 0x0003U);
    EXPECT_EQ(out.value().interface_number, 2U);
}

TEST(cdc_acm, serial_state_decode_rejects_bad_fields)
{
    std::array<uint8_t, 10U> bytes{{0xA1U, 0x20U, 0U, 0U, 0U, 0U, 2U, 0U, 3U, 0U}};
    bytes[2] = 1U; // wValue != 0
    EXPECT_EQ(serial_state_notification::decode(bytes).err(), error::malformed);
    bytes[2] = 0U;
    bytes[6] = 3U; // wLength != 2
    EXPECT_EQ(serial_state_notification::decode(bytes).err(), error::malformed);
    bytes[6] = 2U;
    bytes[1] = 0x21U;
    EXPECT_EQ(serial_state_notification::decode(bytes).err(), error::malformed);
    EXPECT_EQ(serial_state_notification::decode(std::span<const uint8_t>(bytes.data(), 9U)).err(),
              error::invalid_length);
}

TEST(cdc_acm, notification_queue_clears_one_shot_bits_after_dequeue)
{
    acm_device acm = make_acm();
    std::array<uint8_t, 10U> out{};
    EXPECT_FALSE(acm.has_pending_notification());
    EXPECT_EQ(acm.pop_notification(out).err(), error::would_block);

    const auto state = static_cast<uint16_t>(k_serial_state_rx_carrier | k_serial_state_tx_carrier |
                                             k_serial_state_break | k_serial_state_overrun |
                                             k_serial_state_parity);
    ASSERT_EQ(acm.queue_serial_state(static_cast<uint16_t>(state | 0xFF00U)), error::ok);
    EXPECT_EQ(acm.uart_state(), state); // reserved bits dropped
    EXPECT_TRUE(acm.has_pending_notification());

    std::array<uint8_t, 9U> small{};
    EXPECT_EQ(acm.pop_notification(small).err(), error::invalid_length);
    EXPECT_TRUE(acm.has_pending_notification());

    const auto n = acm.pop_notification(out);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 10U);
    const auto decoded = serial_state_notification::decode(out);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().uart_state, state);
    // Level bits survive, event bits are consumed.
    EXPECT_EQ(acm.uart_state(),
              static_cast<uint16_t>(k_serial_state_rx_carrier | k_serial_state_tx_carrier));
    EXPECT_FALSE(acm.has_pending_notification());
}

TEST(cdc_acm, notification_queue_is_bounded_and_fifo)
{
    acm_device acm = make_acm();
    for (uint16_t i = 0U; i < acm_device::k_notification_queue_depth; ++i)
    {
        ASSERT_EQ(acm.queue_serial_state(i), error::ok);
    }
    EXPECT_EQ(acm.queue_serial_state(0x0001U), error::queue_full);
    std::array<uint8_t, 10U> out{};
    for (uint16_t i = 0U; i < acm_device::k_notification_queue_depth; ++i)
    {
        ASSERT_TRUE(acm.pop_notification(out).has_value());
        EXPECT_EQ(out[8], i);
    }
    EXPECT_EQ(acm.pop_notification(out).err(), error::would_block);
}
