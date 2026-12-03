// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uasp_blocked.cpp
/// @brief UASP Pipe Usage descriptor and IU codec blocker (USB-UASP-001).
/// @note UAS IU codecs stay disabled: INCITS 471 (T10 UAS) is a normative blocker that is not
///       available in `references/` (T10 membership/paywall per `docs/SPEC_MANIFEST.md`).

#include "iris/class/msc/uasp.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

TEST(uasp_blocked, iu_codecs_blocked_without_t10_uas)
{
    EXPECT_FALSE(iris::msc::uasp::iu_codecs_available());
    EXPECT_STREQ(iris::msc::uasp::k_pipe_usage_descriptor_name,
                 "Pipe Usage Class Specific Descriptor");
    EXPECT_EQ(iris::msc::uasp::k_pipe_usage_descriptor_type, 0x24U);
}

TEST(uasp_blocked, pipe_usage_wire_layout_length_type_pipe_id_reserved)
{
    iris::msc::uasp::pipe_usage_descriptor desc{};
    desc.b_pipe_id = iris::msc::uasp::k_pipe_id_status;
    std::array<uint8_t, 4U> wire{0xEEU, 0xEEU, 0xEEU, 0xEEU};
    ASSERT_EQ(desc.encode(wire), iris::core::error::ok);
    EXPECT_EQ(wire[0], 4U);                                // bLength
    EXPECT_EQ(wire[1], 0x24U);                             // bDescriptorType
    EXPECT_EQ(wire[2], iris::msc::uasp::k_pipe_id_status); // bPipeID
    EXPECT_EQ(wire[3], 0U);                                // bReserved
}

TEST(uasp_blocked, pipe_usage_every_pipe_id)
{
    const std::array<uint8_t, 4U> ids{
        iris::msc::uasp::k_pipe_id_command, iris::msc::uasp::k_pipe_id_status,
        iris::msc::uasp::k_pipe_id_data_in, iris::msc::uasp::k_pipe_id_data_out};
    for (const uint8_t id : ids)
    {
        iris::msc::uasp::pipe_usage_descriptor desc{};
        desc.b_pipe_id = id;
        std::array<uint8_t, 4U> wire{};
        ASSERT_EQ(desc.encode(wire), iris::core::error::ok);
        EXPECT_EQ(wire[2], id);
        EXPECT_EQ(wire[3], 0U);
    }
}

TEST(uasp_blocked, pipe_usage_rejects_short_buffer)
{
    const iris::msc::uasp::pipe_usage_descriptor desc{};
    std::array<uint8_t, 3U> wire{};
    EXPECT_EQ(desc.encode(wire), iris::core::error::invalid_length);
}
