// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_usb3_seams.cpp
/// @brief Constant / layout sanity for USB 3.2 forward-compat seams.
/// @note Spec: USB-3.2 Rev 1.1 Tables 9-6, 9-12, 9-14, 9-16, 9-28. Forward-compat only.

#include "iris/usb/ch9.hpp"
#include "iris/usb/usb3_seams.hpp"

#include <gtest/gtest.h>

using namespace iris::usb::usb3;

TEST(usb3_seams, descriptor_types_match_table_9_6)
{
    EXPECT_EQ(k_descriptor_bos, 15U);
    EXPECT_EQ(k_descriptor_device_capability, 16U);
    EXPECT_EQ(k_descriptor_ss_ep_companion, 48U);
    EXPECT_EQ(k_descriptor_ssp_iso_ep_companion, 49U);
    // Align with existing Ch9 vocabulary.
    EXPECT_EQ(k_descriptor_bos, iris::usb::ch9::k_descriptor_bos);
    EXPECT_EQ(k_descriptor_device_capability, iris::usb::ch9::k_descriptor_device_capability);
}

TEST(usb3_seams, bos_and_capability_sizes)
{
    EXPECT_EQ(k_bos_size, 5U);
    EXPECT_EQ(k_usb20_extension_size, 7U);
    EXPECT_EQ(k_ss_device_capability_size, 10U);
    EXPECT_EQ(ss_device_capability::wire_size(), 10U);
    EXPECT_EQ(k_ss_ep_companion_size, 6U);
    EXPECT_EQ(ss_endpoint_companion::wire_size(), 6U);
    EXPECT_EQ(k_ssp_iso_ep_companion_size, 8U);
}

TEST(usb3_seams, capability_type_codes_table_9_14)
{
    EXPECT_EQ(static_cast<uint8_t>(device_capability_type::usb20_extension), 0x02U);
    EXPECT_EQ(static_cast<uint8_t>(device_capability_type::superspeed_usb), 0x03U);
    EXPECT_EQ(static_cast<uint8_t>(device_capability_type::container_id), 0x04U);
    EXPECT_EQ(static_cast<uint8_t>(device_capability_type::superspeed_plus), 0x0AU);
    EXPECT_EQ(static_cast<uint8_t>(device_capability_type::fw_status), 0x11U);
    EXPECT_TRUE(is_known_capability(0x03U));
    EXPECT_FALSE(is_known_capability(0x00U));
    EXPECT_FALSE(is_known_capability(0x12U));
}

TEST(usb3_seams, ss_speed_and_mps_hooks)
{
    EXPECT_EQ(k_ss_speed_gen1, 0x08U);
    EXPECT_EQ(k_ss_b_max_packet_size0, 0x09U);
    EXPECT_EQ(k_ss_ltm_capable_bit, 0x02U);
    EXPECT_EQ(k_usb20_extension_lpm_bit, 0x02U);
}
