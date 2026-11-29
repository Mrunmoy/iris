// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

namespace
{

using iris::usb::direction;
using iris::usb::endpoint_address;

// USB 2.0 Table 9-13 (bEndpointAddress): bits 3..0 number, bits 6..4 reserved, bit 7 direction.
TEST(usb_endpoint_address, decodes_number_and_direction)
{
    constexpr endpoint_address ep81{0x81U};
    static_assert(ep81.number() == 1U);
    static_assert(ep81.dir() == direction::in);
    static_assert(ep81.is_valid());

    constexpr endpoint_address ep02{0x02U};
    EXPECT_EQ(ep02.number(), 2U);
    EXPECT_EQ(ep02.dir(), direction::out);
}

TEST(usb_endpoint_address, composes_from_number_and_direction)
{
    EXPECT_EQ(endpoint_address(15U, direction::in).raw(), 0x8FU);
    EXPECT_EQ(endpoint_address(3U, direction::out).raw(), 0x03U);
    // Numbers above 15 cannot leak into the reserved bits.
    EXPECT_EQ(endpoint_address(0x13U, direction::out).raw(), 0x03U);
}

TEST(usb_endpoint_address, rejects_reserved_bits)
{
    EXPECT_FALSE(endpoint_address{0x10U}.is_valid());
    EXPECT_FALSE(endpoint_address{0xF1U}.is_valid());
    EXPECT_TRUE(endpoint_address{}.is_valid());
    EXPECT_EQ(endpoint_address{}.raw(), 0x00U);
}

} // namespace
