// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hid_report_parser.cpp
/// @brief HID Report Descriptor short/long item parsing (USB-HID-002).

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/core/error.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

using iris::core::error;
using iris::hid::boot_keyboard_report_descriptor;
using iris::hid::boot_mouse_report_descriptor;
using iris::hid::decode_item;
using iris::hid::global_tag;
using iris::hid::item_type;
using iris::hid::k_parser_stack_depth;
using iris::hid::local_tag;
using iris::hid::main_tag;
using iris::hid::parse_report_descriptor;
using iris::hid::parse_result;
using iris::hid::report_item;
using iris::hid::signed_item_data;

TEST(hid_report_parser, short_main_global_local_items)
{
    // Usage Page (1), Usage (2), Logical Min (-127), Collection (Application), End Collection
    constexpr std::array<uint8_t, 9U> desc{{
        0x05,
        0x01, // Global Usage Page
        0x09,
        0x02, // Local Usage
        0x15,
        0x81, // Global Logical Minimum (-127)
        0xA1,
        0x01, // Main Collection
        0xC0, // Main End Collection
    }};

    size_t off = 0U;
    report_item item{};
    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_EQ(item.type, item_type::global);
    EXPECT_EQ(item.tag, static_cast<uint8_t>(global_tag::usage_page));
    EXPECT_EQ(item.data, 1U);
    EXPECT_FALSE(item.is_long);

    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_EQ(item.type, item_type::local);
    EXPECT_EQ(item.tag, static_cast<uint8_t>(local_tag::usage));
    EXPECT_EQ(item.data, 2U);

    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_EQ(item.type, item_type::global);
    EXPECT_EQ(item.tag, static_cast<uint8_t>(global_tag::logical_minimum));
    EXPECT_EQ(signed_item_data(item.data, item.data_size), -127);

    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_EQ(item.type, item_type::main);
    EXPECT_EQ(item.tag, static_cast<uint8_t>(main_tag::collection));

    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_EQ(item.tag, static_cast<uint8_t>(main_tag::end_collection));
    EXPECT_EQ(off, desc.size());
}

TEST(hid_report_parser, long_item_format)
{
    // Long item: prefix 0xFE, data size 3, long tag 0xF0, payload 01 02 03
    constexpr std::array<uint8_t, 6U> desc{{0xFEU, 0x03U, 0xF0U, 0x01U, 0x02U, 0x03U}};
    size_t off = 0U;
    report_item item{};
    ASSERT_EQ(decode_item(desc, off, item), error::ok);
    EXPECT_TRUE(item.is_long);
    EXPECT_EQ(item.long_tag, 0xF0U);
    EXPECT_EQ(item.data_size, 3U);
    EXPECT_EQ(item.data, 0x00030201U);
    EXPECT_EQ(off, 6U);
}

TEST(hid_report_parser, push_pop_bounded_stack)
{
    // Push tag 0xA / Pop tag 0xB, type Global (1), size 0 → 0xA4 / 0xB4.
    constexpr std::array<uint8_t, 11U> push_pop{{
        0x05,
        0x01, // Usage Page 1
        0xA4, // Push
        0x05,
        0x09, // Usage Page 9
        0xB4, // Pop
        0x09,
        0x01, // Usage 1
        0xA1,
        0x01, // Collection Application
        0xC0, // End Collection
    }};

    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(push_pop, out), error::ok);
    EXPECT_EQ(out.globals.usage_page, 1U);
    EXPECT_EQ(out.collection_depth, 0U);
    EXPECT_GE(out.items.size(), 6U);

    std::array<uint8_t, 2U + (k_parser_stack_depth + 1U)> too_deep{};
    size_t i = 0U;
    too_deep[i++] = 0x05U;
    too_deep[i++] = 0x01U;
    for (size_t n = 0U; n < k_parser_stack_depth + 1U; ++n)
    {
        too_deep[i++] = 0xA4U; // Push
    }
    parse_result overflow{};
    EXPECT_EQ(parse_report_descriptor(std::span<const uint8_t>(too_deep.data(), i), overflow),
              error::overflow);
}

TEST(hid_report_parser, boot_descriptors_parse_clean)
{
    parse_result kbd{};
    ASSERT_EQ(parse_report_descriptor(boot_keyboard_report_descriptor(), kbd), error::ok);
    EXPECT_EQ(kbd.collection_depth, 0U);
    EXPECT_GT(kbd.items.size(), 10U);

    parse_result mouse{};
    ASSERT_EQ(parse_report_descriptor(boot_mouse_report_descriptor(), mouse), error::ok);
    EXPECT_EQ(mouse.collection_depth, 0U);
    // Final Report Size/Count from mouse X/Y Input.
    EXPECT_EQ(mouse.globals.report_size, 8U);
    EXPECT_EQ(mouse.globals.report_count, 2U);
}
