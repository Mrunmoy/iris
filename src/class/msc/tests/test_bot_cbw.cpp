// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_bot_cbw.cpp
/// @brief CBW/CSW codec tests (USB-BOT-002/003).
/// @note Spec: USB-MSC-BOT-1.0 Tables 5.1–5.2 (printed pp.13–14).

#include "iris/class/msc/bot.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::core::error;
using iris::msc::cbw;
using iris::msc::csw;
using iris::msc::csw_status;
using iris::msc::k_cbw_signature;
using iris::msc::k_csw_signature;

TEST(bot_cbw, round_trip)
{
    cbw in{};
    in.d_cbw_signature = k_cbw_signature;
    in.d_cbw_tag = 0x11223344U;
    in.d_cbw_data_transfer_length = 512U;
    in.bm_cbw_flags = 0x80U;
    in.b_cbw_lun = 0U;
    in.b_cbw_cb_length = 6U;
    in.cbwcb[0] = 0x28U;
    std::array<uint8_t, 31U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    const iris::core::result<cbw> out = cbw::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().d_cbw_signature, k_cbw_signature);
    EXPECT_EQ(out.value().d_cbw_tag, 0x11223344U);
    EXPECT_EQ(out.value().d_cbw_data_transfer_length, 512U);
    EXPECT_TRUE(out.value().data_in());
    EXPECT_EQ(out.value().b_cbw_cb_length, 6U);
    EXPECT_EQ(out.value().cbwcb[0], 0x28U);
}

TEST(bot_csw, round_trip)
{
    csw in{};
    in.d_csw_tag = 0xAABBCCDDU;
    in.d_csw_data_residue = 0U;
    in.b_csw_status = csw_status::passed;
    std::array<uint8_t, 13U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0x55U);
    EXPECT_EQ(bytes[1], 0x53U);
    EXPECT_EQ(bytes[2], 0x42U);
    EXPECT_EQ(bytes[3], 0x53U);
    const iris::core::result<csw> out = csw::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().d_csw_signature, k_csw_signature);
    EXPECT_EQ(out.value().d_csw_tag, 0xAABBCCDDU);
    EXPECT_EQ(out.value().b_csw_status, csw_status::passed);
}

TEST(bot_cbw, reject_wrong_length)
{
    std::array<uint8_t, 30U> bytes{};
    EXPECT_EQ(cbw::decode(bytes).err(), error::invalid_length);
}
