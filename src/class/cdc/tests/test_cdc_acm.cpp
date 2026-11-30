// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_cdc_acm.cpp
/// @brief CDC ACM requests and SERIAL_STATE (USB-ACM-001).

#include "iris/class/cdc/acm.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::cdc::acm_device;
using iris::cdc::k_acm_cap_line;
using iris::cdc::k_acm_cap_send_break;
using iris::cdc::k_control_line_dtr;
using iris::cdc::k_control_line_rts;
using iris::cdc::k_request_get_line_coding;
using iris::cdc::k_request_send_break;
using iris::cdc::k_request_set_control_line_state;
using iris::cdc::k_request_set_line_coding;
using iris::cdc::line_coding;
using iris::cdc::serial_state_notification;
using iris::core::error;
using iris::usb::setup_packet;

TEST(cdc_acm, line_coding_round_trip)
{
    line_coding in{};
    in.dw_dte_rate = 9600U;
    in.b_char_format = 0U;
    in.b_parity_type = 0U;
    in.b_data_bits = 8U;
    std::array<uint8_t, 7U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0x80U);
    EXPECT_EQ(bytes[1], 0x25U);
    const auto out = line_coding::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().dw_dte_rate, 9600U);
    EXPECT_EQ(out.value().b_data_bits, 8U);
}

TEST(cdc_acm, set_get_line_coding_and_control)
{
    acm_device acm{0U, static_cast<uint8_t>(k_acm_cap_line | k_acm_cap_send_break)};
    std::array<uint8_t, 7U> coding{{0x00U, 0xC2U, 0x01U, 0x00U, 0U, 0U, 8U}}; // 115200
    setup_packet set_coding{0x21U, k_request_set_line_coding, 0U, 0U, 7U};
    auto r = acm.handle_request(set_coding, coding);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(acm.coding().dw_dte_rate, 115200U);

    std::array<uint8_t, 7U> got{};
    setup_packet get_coding{0xA1U, k_request_get_line_coding, 0U, 0U, 7U};
    r = acm.handle_request(get_coding, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 7U);
    EXPECT_EQ(got[0], 0x00U);
    EXPECT_EQ(got[1], 0xC2U);

    setup_packet set_lines{0x21U, k_request_set_control_line_state,
                           static_cast<uint16_t>(k_control_line_dtr | k_control_line_rts), 0U, 0U};
    r = acm.handle_request(set_lines, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(acm.control_line_state(),
              static_cast<uint16_t>(k_control_line_dtr | k_control_line_rts));

    setup_packet brk{0x21U, k_request_send_break, 100U, 0U, 0U};
    r = acm.handle_request(brk, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(acm.break_duration_ms(), 100U);
}

TEST(cdc_acm, serial_state_notification)
{
    serial_state_notification n{};
    n.interface_number = 0U;
    n.uart_state = 0x0003U; // bRxCarrier | bTxCarrier
    std::array<uint8_t, 10U> bytes{};
    ASSERT_EQ(n.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0xA1U);
    EXPECT_EQ(bytes[1], 0x20U);
    EXPECT_EQ(bytes[8], 0x03U);
    const auto out = serial_state_notification::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().uart_state, 0x0003U);
}
