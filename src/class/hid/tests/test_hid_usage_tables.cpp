// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hid_usage_tables.cpp
/// @brief HUT 1.7 constants cross-checked against the boot descriptors (USB-HID-004).

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/class/hid/usage_tables.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

namespace usage = iris::hid::usage;

TEST(hid_usage_tables, page_ids)
{
    static_assert(usage::page::k_generic_desktop == 0x01U);
    static_assert(usage::page::k_keyboard == 0x07U);
    static_assert(usage::page::k_led == 0x08U);
    static_assert(usage::page::k_button == 0x09U);
    static_assert(usage::page::k_consumer == 0x0CU);
    SUCCEED();
}

TEST(hid_usage_tables, generic_desktop_and_consumer)
{
    static_assert(usage::generic_desktop::k_pointer == 0x01U);
    static_assert(usage::generic_desktop::k_mouse == 0x02U);
    static_assert(usage::generic_desktop::k_keyboard == 0x06U);
    static_assert(usage::generic_desktop::k_x == 0x30U);
    static_assert(usage::generic_desktop::k_y == 0x31U);
    static_assert(usage::generic_desktop::k_wheel == 0x38U);
    static_assert(usage::consumer::k_volume_increment == 0xE9U);
    static_assert(usage::consumer::k_volume_decrement == 0xEAU);
    static_assert(usage::consumer::k_mute == 0xE2U);
    static_assert(usage::consumer::k_play_pause == 0xCDU);
    static_assert(usage::extended(usage::page::k_consumer, usage::consumer::k_mute) == 0x000C00E2U);
    SUCCEED();
}

TEST(hid_usage_tables, keyboard_led_button)
{
    static_assert(usage::keyboard::k_a == 0x04U);
    static_assert(usage::keyboard::k_z - usage::keyboard::k_a == 25U);
    static_assert(usage::keyboard::k_return == 0x28U);
    static_assert(usage::keyboard::k_caps_lock == 0x39U);
    static_assert(usage::keyboard::k_left_control == 0xE0U);
    static_assert(usage::keyboard::k_right_gui == 0xE7U);
    static_assert(usage::led::k_num_lock == 0x01U);
    static_assert(usage::led::k_caps_lock == 0x02U);
    static_assert(usage::led::k_scroll_lock == 0x03U);
    static_assert(usage::led::k_compose == 0x04U);
    static_assert(usage::led::k_kana == 0x05U);
    static_assert(usage::button::k_primary == 0x01U);
    static_assert(usage::button::button_n(5U) == 5U);
    // Boot LED bitmap bit n corresponds to LED usage n + 1.
    static_assert(iris::hid::k_led_kana == (1U << (usage::led::k_kana - 1U)));
    SUCCEED();
}

TEST(hid_usage_tables, boot_keyboard_descriptor_uses_hut_values)
{
    iris::hid::parse_result out{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(iris::hid::boot_keyboard_report_descriptor(), out),
              iris::core::error::ok);
    ASSERT_GE(out.fields.size(), 3U);
    EXPECT_EQ(out.fields[0].usage_minimum,
              usage::extended(usage::page::k_keyboard, usage::keyboard::k_modifier_first));
    EXPECT_EQ(out.fields[0].usage_maximum,
              usage::extended(usage::page::k_keyboard, usage::keyboard::k_modifier_last));
    EXPECT_EQ(out.fields[2].usage_minimum,
              usage::extended(usage::page::k_led, usage::led::k_num_lock));
    EXPECT_EQ(out.fields[2].usage_maximum, usage::extended(usage::page::k_led, usage::led::k_kana));
}

TEST(hid_usage_tables, boot_mouse_descriptor_uses_hut_values)
{
    iris::hid::parse_result out{};
    ASSERT_EQ(iris::hid::parse_report_descriptor(iris::hid::boot_mouse_report_descriptor(), out),
              iris::core::error::ok);
    ASSERT_EQ(out.fields.size(), 3U);
    EXPECT_EQ(out.fields[0].usage_minimum,
              usage::extended(usage::page::k_button, usage::button::k_primary));
    EXPECT_EQ(out.fields[2].usage_minimum,
              usage::extended(usage::page::k_generic_desktop, usage::generic_desktop::k_x));
    EXPECT_EQ(out.fields[2].usage_maximum,
              usage::extended(usage::page::k_generic_desktop, usage::generic_desktop::k_y));
    EXPECT_EQ(out.fields[2].logical_minimum, -127);
}
