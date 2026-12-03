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

// ── boot keyboard logical maximum (Appendix B.1) ─────────────

TEST(hid_report_parser, boot_keyboard_keycode_logical_max_is_unsigned_255)
{
    const auto desc = boot_keyboard_report_descriptor();
    // The 2-byte Logical Maximum item must be present; the old 1-byte 0x25 0xFF meant -1.
    bool found_two_byte = false;
    for (size_t i = 0U; i + 2U < desc.size(); ++i)
    {
        if (desc[i] == 0x26U && desc[i + 1U] == 0xFFU && desc[i + 2U] == 0x00U)
        {
            found_two_byte = true;
        }
        EXPECT_FALSE(desc[i] == 0x25U && desc[i + 1U] == 0xFFU) << "signed -1 at " << i;
    }
    EXPECT_TRUE(found_two_byte);

    parse_result kbd{};
    ASSERT_EQ(parse_report_descriptor(desc, kbd), error::ok);
    ASSERT_EQ(kbd.fields.size(), 5U); // modifiers, reserved, LEDs, LED pad, keycodes
    const iris::hid::report_field& keys = kbd.fields[4];
    EXPECT_EQ(keys.tag, main_tag::input);
    EXPECT_EQ(keys.logical_minimum, 0);
    EXPECT_EQ(keys.logical_maximum, 255);
    EXPECT_EQ(keys.report_size, 8U);
    EXPECT_EQ(keys.report_count, 6U);
    EXPECT_EQ(keys.usage_page, 0x0007U);
    EXPECT_EQ(keys.usage_minimum, 0x00070000U);
    EXPECT_EQ(keys.usage_maximum, 0x000700FFU);
    EXPECT_EQ(keys.flags, 0x00U); // Data, Array

    const iris::hid::report_field& mods = kbd.fields[0];
    EXPECT_EQ(mods.usage_minimum, 0x000700E0U);
    EXPECT_EQ(mods.usage_maximum, 0x000700E7U);
    EXPECT_EQ(mods.logical_maximum, 1);
    EXPECT_EQ(mods.flags, 0x02U);

    const iris::hid::report_field& leds = kbd.fields[2];
    EXPECT_EQ(leds.tag, main_tag::output);
    EXPECT_EQ(leds.usage_page, 0x0008U);
    EXPECT_EQ(leds.report_count, 5U);
}

// ── global item widths ───────────────────────────────────────

TEST(hid_report_parser, report_size_and_count_are_not_truncated)
{
    constexpr std::array<uint8_t, 7U> desc{{
        0x76U,
        0x00U,
        0x01U, // Report Size (256) — 2-byte item
        0x96U,
        0x2CU,
        0x01U, // Report Count (300)
        0x80U, // Input (size 0 data)
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    EXPECT_EQ(out.globals.report_size, 256U);
    EXPECT_EQ(out.globals.report_count, 300U);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].report_size, 256U);
    EXPECT_EQ(out.fields[0].report_count, 300U);
}

TEST(hid_report_parser, report_id_zero_rejected)
{
    constexpr std::array<uint8_t, 2U> zero{{0x85U, 0x00U}};
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(zero, out), error::malformed);

    constexpr std::array<uint8_t, 1U> empty_data{{0x84U}}; // Report ID with no data == 0
    EXPECT_EQ(parse_report_descriptor(empty_data, out), error::malformed);
}

TEST(hid_report_parser, report_id_above_255_rejected)
{
    constexpr std::array<uint8_t, 3U> big{{0x86U, 0x00U, 0x01U}}; // Report ID (256)
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(big, out), error::malformed);
}

TEST(hid_report_parser, report_id_bounds_accepted)
{
    constexpr std::array<uint8_t, 2U> one{{0x85U, 0x01U}};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(one, out), error::ok);
    EXPECT_EQ(out.globals.report_id, 1U);

    constexpr std::array<uint8_t, 3U> max_id{{0x86U, 0xFFU, 0x00U}}; // 2-byte Report ID (255)
    ASSERT_EQ(parse_report_descriptor(max_id, out), error::ok);
    EXPECT_EQ(out.globals.report_id, 255U);
}

TEST(hid_report_parser, unit_exponent_nibble_sign_extension)
{
    EXPECT_EQ(iris::hid::unit_exponent_data(0x0EU, 1U), -2);
    EXPECT_EQ(iris::hid::unit_exponent_data(0x08U, 1U), -8);
    EXPECT_EQ(iris::hid::unit_exponent_data(0x07U, 1U), 7);
    EXPECT_EQ(iris::hid::unit_exponent_data(0x00U, 1U), 0);
    EXPECT_EQ(iris::hid::unit_exponent_data(0xFDU, 1U), -3); // full-byte two's complement
    EXPECT_EQ(iris::hid::unit_exponent_data(0U, 0U), 0);

    constexpr std::array<uint8_t, 2U> desc{{0x55U, 0x0EU}}; // Unit Exponent (-2)
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    EXPECT_EQ(out.globals.unit_exponent, -2);
}

TEST(hid_report_parser, pop_underflow_is_malformed)
{
    constexpr std::array<uint8_t, 1U> pop_only{{0xB4U}};
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(pop_only, out), error::malformed);
}

TEST(hid_report_parser, unbalanced_push_and_collections_are_malformed)
{
    constexpr std::array<uint8_t, 1U> push_only{{0xA4U}};
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(push_only, out), error::malformed);

    constexpr std::array<uint8_t, 1U> end_only{{0xC0U}};
    EXPECT_EQ(parse_report_descriptor(end_only, out), error::malformed);

    constexpr std::array<uint8_t, 2U> open_only{{0xA1U, 0x01U}};
    EXPECT_EQ(parse_report_descriptor(open_only, out), error::malformed);
}

TEST(hid_report_parser, truncated_item_is_invalid_length)
{
    constexpr std::array<uint8_t, 2U> desc{{0x06U, 0x01U}}; // 2-byte Usage Page, 1 byte data
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(desc, out), error::invalid_length);

    constexpr std::array<uint8_t, 4U> long_trunc{{0xFEU, 0x05U, 0xF0U, 0x00U}};
    EXPECT_EQ(parse_report_descriptor(long_trunc, out), error::invalid_length);
}

// ── local items and field table ──────────────────────────────

TEST(hid_report_parser, local_state_cleared_after_each_main_item)
{
    constexpr std::array<uint8_t, 18U> desc{{
        0x05U,
        0x01U, // Usage Page (Generic Desktop)
        0x09U,
        0x30U, // Usage (X)
        0x09U,
        0x31U, // Usage (Y)
        0x75U,
        0x08U, // Report Size (8)
        0x95U,
        0x02U, // Report Count (2)
        0x81U,
        0x02U, // Input (Data,Var,Abs) — consumes X, Y
        0x95U,
        0x01U, // Report Count (1)
        0x81U,
        0x01U, // Input (Const) — no usages left
        0x09U,
        0x38U, // Usage (Wheel) — dangling, never consumed
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 2U);
    EXPECT_EQ(out.fields[0].usage_count, 2U);
    EXPECT_EQ(out.fields[0].usage_minimum, 0x00010030U);
    EXPECT_EQ(out.fields[0].usage_maximum, 0x00010031U);
    EXPECT_EQ(out.fields[0].report_count, 2U);
    EXPECT_EQ(out.fields[1].usage_count, 0U);
    EXPECT_EQ(out.fields[1].usage_minimum, 0x00010000U);
    EXPECT_EQ(out.fields[1].flags, 0x01U);
}

TEST(hid_report_parser, collection_clears_local_state)
{
    constexpr std::array<uint8_t, 11U> desc{{
        0x05U,
        0x01U, // Usage Page (Generic Desktop)
        0x09U,
        0x02U, // Usage (Mouse) — consumed by Collection
        0xA1U,
        0x01U, // Collection (Application)
        0x81U,
        0x02U, // Input — must not inherit Mouse usage
        0xC0U, // End Collection
        0x05U,
        0x09U, // Usage Page (Button)
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].usage_count, 0U);
    EXPECT_EQ(out.fields[0].usage_minimum, 0x00010000U);
}

TEST(hid_report_parser, extended_usage_carries_own_page)
{
    constexpr std::array<uint8_t, 9U> desc{{
        0x05U,
        0x01U, // Usage Page (Generic Desktop)
        0x0BU,
        0xE9U,
        0x00U,
        0x0CU,
        0x00U, // Usage (Consumer:Volume Increment), 4-byte
        0x81U,
        0x02U, // Input
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].usage_page, 0x000CU);
    EXPECT_EQ(out.fields[0].usage_minimum, 0x000C00E9U);
}

TEST(hid_report_parser, report_id_recorded_on_fields)
{
    constexpr std::array<uint8_t, 8U> desc{{
        0x85U,
        0x02U, // Report ID (2)
        0x75U,
        0x08U, // Report Size (8)
        0x95U,
        0x01U, // Report Count (1)
        0xB1U,
        0x02U, // Feature (Data,Var,Abs)
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].tag, main_tag::feature);
    EXPECT_EQ(out.fields[0].report_id, 2U);
}

TEST(hid_report_parser, unpaired_or_inverted_usage_range_is_malformed)
{
    constexpr std::array<uint8_t, 4U> min_only{{0x19U, 0x01U, 0x81U, 0x02U}};
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(min_only, out), error::malformed);

    constexpr std::array<uint8_t, 6U> inverted{{0x19U, 0x05U, 0x29U, 0x01U, 0x81U, 0x02U}};
    EXPECT_EQ(parse_report_descriptor(inverted, out), error::malformed);
}

TEST(hid_report_parser, usage_table_overflow_is_table_full)
{
    std::array<uint8_t, (2U * (iris::hid::k_parser_max_usages + 1U)) + 2U> desc{};
    size_t i = 0U;
    for (size_t n = 0U; n < iris::hid::k_parser_max_usages + 1U; ++n)
    {
        desc[i++] = 0x09U;
        desc[i++] = static_cast<uint8_t>(n + 1U);
    }
    desc[i++] = 0x81U;
    desc[i++] = 0x02U;
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(desc, out), error::table_full);
}

TEST(hid_report_parser, field_table_overflow_is_table_full)
{
    std::array<uint8_t, 2U * (iris::hid::k_parser_max_fields + 1U)> desc{};
    for (size_t n = 0U; n < iris::hid::k_parser_max_fields + 1U; ++n)
    {
        desc[2U * n] = 0x81U;
        desc[(2U * n) + 1U] = 0x01U;
    }
    parse_result out{};
    EXPECT_EQ(parse_report_descriptor(desc, out), error::table_full);
}

TEST(hid_report_parser, push_pop_restores_report_fields)
{
    constexpr std::array<uint8_t, 9U> desc{{
        0x75U,
        0x08U, // Report Size (8)
        0xA4U, // Push
        0x75U,
        0x10U, // Report Size (16)
        0xB4U, // Pop
        0x95U,
        0x01U, // Report Count (1)
        0x80U, // Input (size 0 data)
    }};
    parse_result out{};
    ASSERT_EQ(parse_report_descriptor(desc, out), error::ok);
    ASSERT_EQ(out.fields.size(), 1U);
    EXPECT_EQ(out.fields[0].report_size, 8U);
}
