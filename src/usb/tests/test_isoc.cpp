// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_isoc.cpp
/// @brief Isochronous completion helpers (USB-XFER-006).

#include "iris/core/error.hpp"
#include "iris/usb/isoc.hpp"

#include <gtest/gtest.h>

using iris::core::error;
using iris::usb::isoc_allowed_on_speed;
using iris::usb::isoc_allows_retry;
using iris::usb::isoc_data_pid;
using iris::usb::isoc_fs_data_pid;
using iris::usb::isoc_hs_in_data_pid;
using iris::usb::isoc_hs_out_data_pid;
using iris::usb::isoc_uses_handshake;
using iris::usb::make_isoc_completion;
using iris::usb::speed;

TEST(isoc_completion, no_handshake_no_retry_and_hs_pids)
{
    EXPECT_FALSE(isoc_uses_handshake());
    EXPECT_FALSE(isoc_allows_retry());
    EXPECT_FALSE(isoc_allowed_on_speed(speed::low));
    EXPECT_TRUE(isoc_allowed_on_speed(speed::full));
    EXPECT_TRUE(isoc_allowed_on_speed(speed::high));
    EXPECT_EQ(isoc_fs_data_pid(), isoc_data_pid::data0);

    auto p = isoc_hs_in_data_pid(1U, 0U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data0);

    p = isoc_hs_in_data_pid(2U, 0U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data1);
    p = isoc_hs_in_data_pid(2U, 1U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data0);

    p = isoc_hs_in_data_pid(3U, 0U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data2);
    p = isoc_hs_in_data_pid(3U, 1U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data1);
    p = isoc_hs_in_data_pid(3U, 2U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data0);

    p = isoc_hs_out_data_pid(2U, 0U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::mdata);
    p = isoc_hs_out_data_pid(2U, 1U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data1);

    p = isoc_hs_out_data_pid(3U, 0U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::mdata);
    p = isoc_hs_out_data_pid(3U, 2U);
    ASSERT_TRUE(p.has_value());
    EXPECT_EQ(p.value(), isoc_data_pid::data2);

    EXPECT_EQ(isoc_hs_in_data_pid(4U, 0U).err(), error::invalid_argument);
    EXPECT_EQ(isoc_hs_out_data_pid(3U, 3U).err(), error::invalid_argument);

    const auto done = make_isoc_completion(isoc_data_pid::data0, 192U, true);
    EXPECT_EQ(done.actual_length, 192U);
    EXPECT_TRUE(done.success);
    EXPECT_FALSE(isoc_uses_handshake());
}
