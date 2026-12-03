// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_otg_descriptor.cpp
/// @brief OTG descriptor codec (USB-OTG-001).
/// @note Spec: OTG/EH 2.0 v1.1a Table 6-1 (printed p.33); Table 6-2 feature selectors.

#include "iris/core/error.hpp"
#include "iris/otg/otg_descriptor.hpp"

#include <gtest/gtest.h>

#include <array>

// ── implementation ───────────────────────────────────────────

using iris::core::error;
using iris::otg::k_feature_a_alt_hnp_support;
using iris::otg::k_feature_a_hnp_support;
using iris::otg::k_feature_b_hnp_enable;
using iris::otg::k_otg_attr_hnp;
using iris::otg::k_otg_attr_srp;
using iris::otg::otg_descriptor;

TEST(otg_descriptor, round_trip)
{
    otg_descriptor desc{};
    desc.bm_attributes = static_cast<uint8_t>(k_otg_attr_srp | k_otg_attr_hnp);
    desc.bcd_otg = 0x0200U;
    std::array<uint8_t, 5U> bytes{};
    ASSERT_EQ(desc.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 5U);
    EXPECT_EQ(bytes[1], 0x09U);
    EXPECT_EQ(bytes[2], 0x03U);
    EXPECT_EQ(bytes[3], 0x00U);
    EXPECT_EQ(bytes[4], 0x02U);
    const auto decoded = otg_descriptor::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_TRUE(decoded.value().srp_supported());
    EXPECT_TRUE(decoded.value().hnp_supported());
    EXPECT_EQ(decoded.value().bcd_otg, 0x0200U);
}

TEST(otg_descriptor, feature_selectors)
{
    // OTG/EH Table 6-2.
    EXPECT_EQ(k_feature_b_hnp_enable, 3U);
    EXPECT_EQ(k_feature_a_hnp_support, 4U);
    EXPECT_EQ(k_feature_a_alt_hnp_support, 5U);
}

TEST(otg_descriptor, rejects_reserved_or_dependent_attributes)
{
    for (unsigned attributes = 0U; attributes <= 255U; ++attributes)
    {
        iris::otg::otg_descriptor descriptor{};
        descriptor.bm_attributes = static_cast<uint8_t>(attributes);
        std::array<uint8_t, 5U> bytes{5U, 9U, static_cast<uint8_t>(attributes), 0U, 2U};
        const bool valid =
            (attributes & ~7U) == 0U && ((attributes & 6U) == 0U || (attributes & 1U) != 0U);
        EXPECT_EQ(descriptor.encode(bytes) == iris::core::error::ok, valid);
        EXPECT_EQ(iris::otg::otg_descriptor::decode(bytes).has_value(), valid);
    }
}
