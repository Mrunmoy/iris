// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uasp_blocked.cpp
/// @brief UASP IU codecs remain blocked without T10 UAS (USB-UASP-001).

#include "iris/class/msc/uasp.hpp"

#include <gtest/gtest.h>

TEST(uasp, iu_codecs_blocked_without_t10_uas)
{
    EXPECT_FALSE(iris::msc::uasp::iu_codecs_available());
    EXPECT_STREQ(iris::msc::uasp::k_pipe_usage_descriptor_name,
                 "Pipe Usage Class Specific Descriptor");
}
