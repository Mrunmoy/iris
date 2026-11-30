// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uasp_blocked.cpp
/// @brief UASP IU codecs remain blocked without T10 UAS (USB-UASP-001).

#include "iris/class/msc/uasp.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>

TEST(uasp_blocked, iu_codecs_blocked_without_t10_uas)
{
    EXPECT_FALSE(iris::msc::uasp::iu_codecs_available());
    EXPECT_STREQ(iris::msc::uasp::k_pipe_usage_descriptor_name,
                 "Pipe Usage Class Specific Descriptor");
    EXPECT_EQ(iris::msc::uasp::k_pipe_usage_descriptor_type, 0x24U);
}

TEST(uasp_blocked, pipe_usage_encode_type_and_pipe_id)
{
    iris::msc::uasp::pipe_usage_descriptor desc{};
    desc.b_pipe_id = iris::msc::uasp::k_pipe_id_status;
    std::array<uint8_t, 4U> wire{};
    ASSERT_EQ(desc.encode(wire), iris::core::error::ok);
    EXPECT_EQ(wire[0], 4U);
    EXPECT_EQ(wire[1], 0x24U);
    EXPECT_EQ(wire[3], iris::msc::uasp::k_pipe_id_status);
}