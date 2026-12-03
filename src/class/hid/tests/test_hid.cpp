// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hid.cpp
/// @brief HID descriptors, class requests, and boot reports (USB-HID-001/003).

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

using iris::core::error;
using iris::hid::boot_keyboard_leds;
using iris::hid::boot_keyboard_report;
using iris::hid::boot_keyboard_report_descriptor;
using iris::hid::boot_mouse_report;
using iris::hid::boot_mouse_report_descriptor;
using iris::hid::hid_descriptor;
using iris::hid::hid_device;
using iris::hid::k_descriptor_type_hid;
using iris::hid::k_descriptor_type_report;
using iris::hid::k_get_descriptor;
using iris::hid::k_led_caps_lock;
using iris::hid::k_led_num_lock;
using iris::hid::k_mod_left_shift;
using iris::hid::k_mouse_button_1;
using iris::hid::k_protocol_boot;
using iris::hid::k_protocol_report;
using iris::hid::k_report_type_feature;
using iris::hid::k_report_type_input;
using iris::hid::k_report_type_output;
using iris::hid::k_request_get_idle;
using iris::hid::k_request_get_protocol;
using iris::hid::k_request_get_report;
using iris::hid::k_request_set_idle;
using iris::hid::k_request_set_protocol;
using iris::hid::k_request_set_report;
using iris::usb::setup_packet;

TEST(hid_descriptor, encode_decode_round_trip)
{
    hid_descriptor in{};
    in.bcd_hid = 0x0111U;
    in.b_country_code = 0U;
    in.b_num_descriptors = 1U;
    in.b_descriptor_type = k_descriptor_type_report;
    in.w_descriptor_length = 63U;
    std::array<uint8_t, 9U> bytes{};
    ASSERT_EQ(in.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 9U);
    EXPECT_EQ(bytes[1], k_descriptor_type_hid);
    EXPECT_EQ(bytes[2], 0x11U);
    EXPECT_EQ(bytes[3], 0x01U);
    EXPECT_EQ(bytes[7], 63U);
    EXPECT_EQ(bytes[8], 0U);
    const auto out = hid_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().bcd_hid, 0x0111U);
    EXPECT_EQ(out.value().w_descriptor_length, 63U);
}

TEST(hid_requests, get_descriptor_hid_and_report)
{
    hid_device dev{0U, true};
    const auto report = boot_keyboard_report_descriptor();
    ASSERT_EQ(dev.set_report_descriptor(report), error::ok);

    std::array<uint8_t, 9U> hid_buf{};
    setup_packet get_hid{0x81U, k_get_descriptor,
                         static_cast<uint16_t>((k_descriptor_type_hid << 8U) | 0U), 0U, 9U};
    auto r = dev.handle_request(get_hid, hid_buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 9U);
    EXPECT_EQ(hid_buf[1], k_descriptor_type_hid);
    EXPECT_EQ(hid_buf[7], static_cast<uint8_t>(report.size() & 0xFFU));

    std::array<uint8_t, 128U> report_buf{};
    setup_packet get_report{0x81U, k_get_descriptor,
                            static_cast<uint16_t>((k_descriptor_type_report << 8U) | 0U), 0U,
                            static_cast<uint16_t>(report.size())};
    r = dev.handle_request(get_report, report_buf);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), report.size());
    EXPECT_EQ(report_buf[0], report[0]);
}

TEST(hid_requests, get_set_report_idle_protocol)
{
    hid_device dev{1U, true};
    ASSERT_EQ(dev.set_report_descriptor(boot_mouse_report_descriptor()), error::ok);
    ASSERT_EQ(dev.set_input_report(std::array<uint8_t, 3U>{{0x01U, 0x02U, 0xFFU}}), error::ok);

    std::array<uint8_t, 8U> got{};
    setup_packet get_in{0xA1U, k_request_get_report,
                        static_cast<uint16_t>((k_report_type_input << 8U) | 0U), 1U, 3U};
    auto r = dev.handle_request(get_in, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 3U);
    EXPECT_EQ(got[0], 0x01U);
    EXPECT_EQ(got[2], 0xFFU);

    std::array<uint8_t, 1U> leds{{0x03U}};
    setup_packet set_out{0x21U, k_request_set_report,
                         static_cast<uint16_t>((k_report_type_output << 8U) | 0U), 1U, 1U};
    r = dev.handle_request(set_out, leds);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dev.output_report()[0], 0x03U);

    std::array<uint8_t, 2U> feature{{0xAAU, 0x55U}};
    setup_packet set_feat{0x21U, k_request_set_report,
                          static_cast<uint16_t>((k_report_type_feature << 8U) | 0U), 1U, 2U};
    r = dev.handle_request(set_feat, feature);
    ASSERT_TRUE(r.has_value());
    std::array<uint8_t, 2U> feat_got{};
    setup_packet get_feat{0xA1U, k_request_get_report,
                          static_cast<uint16_t>((k_report_type_feature << 8U) | 0U), 1U, 2U};
    r = dev.handle_request(get_feat, feat_got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(feat_got[0], 0xAAU);
    EXPECT_EQ(feat_got[1], 0x55U);

    setup_packet set_idle{0x21U, k_request_set_idle, static_cast<uint16_t>((125U << 8U) | 0U), 1U,
                          0U};
    r = dev.handle_request(set_idle, {});
    ASSERT_TRUE(r.has_value());
    std::array<uint8_t, 1U> idle{};
    setup_packet get_idle{0xA1U, k_request_get_idle, 0U, 1U, 1U};
    r = dev.handle_request(get_idle, idle);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(idle[0], 125U);

    EXPECT_EQ(dev.protocol(), k_protocol_report);
    setup_packet set_proto{0x21U, k_request_set_protocol, k_protocol_boot, 1U, 0U};
    r = dev.handle_request(set_proto, {});
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(dev.protocol(), k_protocol_boot);
    std::array<uint8_t, 1U> proto{};
    setup_packet get_proto{0xA1U, k_request_get_protocol, 0U, 1U, 1U};
    r = dev.handle_request(get_proto, proto);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(proto[0], k_protocol_boot);
}

TEST(hid_boot_keyboard_and_mouse, appendix_b_layouts)
{
    boot_keyboard_report kbd{};
    kbd.modifiers = k_mod_left_shift;
    kbd.keycodes[0] = 0x04U; // 'a'
    std::array<uint8_t, 8U> kbytes{};
    ASSERT_EQ(kbd.encode(kbytes), error::ok);
    const auto kdec = boot_keyboard_report::decode(kbytes);
    ASSERT_TRUE(kdec.has_value());
    EXPECT_EQ(kdec.value().modifiers, k_mod_left_shift);
    EXPECT_EQ(kdec.value().keycodes[0], 0x04U);

    boot_keyboard_leds leds{};
    leds.leds = static_cast<uint8_t>(k_led_num_lock | k_led_caps_lock);
    std::array<uint8_t, 1U> lbytes{};
    ASSERT_EQ(leds.encode(lbytes), error::ok);
    EXPECT_EQ(lbytes[0], 0x03U);

    boot_mouse_report mouse{};
    mouse.buttons = k_mouse_button_1;
    mouse.x = -5;
    mouse.y = 10;
    std::array<uint8_t, 3U> mbytes{};
    ASSERT_EQ(mouse.encode(mbytes), error::ok);
    const auto mdec = boot_mouse_report::decode(mbytes);
    ASSERT_TRUE(mdec.has_value());
    EXPECT_EQ(mdec.value().buttons, k_mouse_button_1);
    EXPECT_EQ(mdec.value().x, -5);
    EXPECT_EQ(mdec.value().y, 10);

    EXPECT_FALSE(boot_keyboard_report_descriptor().empty());
    EXPECT_FALSE(boot_mouse_report_descriptor().empty());
    EXPECT_LE(boot_keyboard_report::k_size, iris::hid::k_boot_max_report_size);
    EXPECT_LE(boot_mouse_report::k_size, iris::hid::k_boot_max_report_size);
}

// ── hid descriptor validation (§6.2.1) ───────────────────────

TEST(hid_descriptor, decode_rejects_blength_mismatch)
{
    std::array<uint8_t, 9U> bytes{{0x0AU, 0x21U, 0x11U, 0x01U, 0x00U, 0x01U, 0x22U, 0x3FU, 0x00U}};
    EXPECT_EQ(hid_descriptor::decode(bytes).err(), error::malformed); // 10 != 6 + 3
    bytes[0] = 9U;
    bytes[5] = 0U;
    EXPECT_EQ(hid_descriptor::decode(bytes).err(), error::malformed); // no descriptors
    bytes[5] = 2U;
    EXPECT_EQ(hid_descriptor::decode(bytes).err(), error::malformed); // 9 != 12
    bytes[5] = 1U;
    bytes[1] = 0x22U;
    EXPECT_EQ(hid_descriptor::decode(bytes).err(), error::malformed); // wrong type
}

TEST(hid_descriptor, decode_accepts_multiple_subordinates)
{
    const std::array<uint8_t, 12U> bytes{
        {0x0CU, 0x21U, 0x11U, 0x01U, 0x00U, 0x02U, 0x22U, 0x3FU, 0x00U, 0x23U, 0x10U, 0x00U}};
    const auto out = hid_descriptor::decode(bytes);
    ASSERT_TRUE(out.has_value());
    EXPECT_EQ(out.value().b_num_descriptors, 2U);
    EXPECT_EQ(out.value().b_descriptor_type, k_descriptor_type_report);
    EXPECT_EQ(out.value().w_descriptor_length, 0x3FU);

    // bLength claims 12 but only 9 bytes supplied.
    EXPECT_EQ(hid_descriptor::decode(std::span<const uint8_t>(bytes.data(), 9U)).err(),
              error::invalid_length);
    EXPECT_EQ(hid_descriptor::decode(std::span<const uint8_t>(bytes.data(), 8U)).err(),
              error::invalid_length);
}

TEST(hid_descriptor, encode_requires_single_descriptor)
{
    hid_descriptor in{};
    in.b_num_descriptors = 2U;
    std::array<uint8_t, 9U> bytes{};
    EXPECT_EQ(in.encode(bytes), error::invalid_argument);
    in.b_num_descriptors = 0U;
    EXPECT_EQ(in.encode(bytes), error::invalid_argument);
    in.b_num_descriptors = 1U;
    std::array<uint8_t, 8U> short_buf{};
    EXPECT_EQ(in.encode(short_buf), error::invalid_length);
}

// ── report table keyed by (type, id) (§7.2.1) ────────────────

TEST(hid_requests, reports_keyed_by_type_and_id)
{
    hid_device dev{0U};
    ASSERT_EQ(dev.set_report(k_report_type_input, 1U, std::array<uint8_t, 2U>{{0x01U, 0xAAU}}),
              error::ok);
    ASSERT_EQ(dev.set_report(k_report_type_input, 2U, std::array<uint8_t, 2U>{{0x02U, 0xBBU}}),
              error::ok);
    ASSERT_EQ(dev.set_report(k_report_type_feature, 1U, std::array<uint8_t, 2U>{{0x01U, 0xCCU}}),
              error::ok);

    std::array<uint8_t, 8U> got{};
    setup_packet get_in2{0xA1U, k_request_get_report,
                         static_cast<uint16_t>((k_report_type_input << 8U) | 2U), 0U, 8U};
    auto r = dev.handle_request(get_in2, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 2U);
    EXPECT_EQ(got[1], 0xBBU);

    setup_packet get_feat1{0xA1U, k_request_get_report,
                           static_cast<uint16_t>((k_report_type_feature << 8U) | 1U), 0U, 8U};
    r = dev.handle_request(get_feat1, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(got[1], 0xCCU);

    // SET_REPORT(Output, ID 3) creates its own slot without disturbing others.
    std::array<uint8_t, 2U> leds{{0x03U, 0x01U}};
    setup_packet set_out3{0x21U, k_request_set_report,
                          static_cast<uint16_t>((k_report_type_output << 8U) | 3U), 0U, 2U};
    ASSERT_TRUE(dev.handle_request(set_out3, leds).has_value());
    const auto out3 = dev.report(k_report_type_output, 3U);
    ASSERT_TRUE(out3.has_value());
    EXPECT_EQ(out3.value()[1], 0x01U);
    EXPECT_TRUE(dev.output_report().empty()); // ID 0 untouched

    // Unknown (type, id) pair STALLs.
    setup_packet get_in9{0xA1U, k_request_get_report,
                         static_cast<uint16_t>((k_report_type_input << 8U) | 9U), 0U, 8U};
    EXPECT_EQ(dev.handle_request(get_in9, got).err(), error::not_found);
}

TEST(hid_requests, get_report_truncates_to_wlength)
{
    hid_device dev{0U};
    ASSERT_EQ(dev.set_input_report(std::array<uint8_t, 4U>{{1U, 2U, 3U, 4U}}), error::ok);
    std::array<uint8_t, 2U> got{};
    setup_packet get_in{0xA1U, k_request_get_report,
                        static_cast<uint16_t>(k_report_type_input << 8U), 0U, 2U};
    const auto r = dev.handle_request(get_in, got);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 2U);
}

TEST(hid_requests, report_type_and_capacity_rejections)
{
    hid_device dev{0U};
    EXPECT_EQ(dev.set_report(0U, 0U, std::array<uint8_t, 1U>{}), error::invalid_argument);
    EXPECT_EQ(dev.set_report(4U, 0U, std::array<uint8_t, 1U>{}), error::invalid_argument);
    EXPECT_EQ(dev.report(0U, 0U).err(), error::invalid_argument);
    std::array<uint8_t, hid_device::k_max_report + 1U> big{};
    EXPECT_EQ(dev.set_report(k_report_type_input, 0U, big), error::no_buffer);

    std::array<uint8_t, 8U> got{};
    setup_packet bad_type{0xA1U, k_request_get_report, static_cast<uint16_t>(0x04U << 8U), 0U, 8U};
    EXPECT_FALSE(dev.handle_request(bad_type, got).has_value());

    setup_packet set_big{0x21U, k_request_set_report,
                         static_cast<uint16_t>(k_report_type_output << 8U), 0U,
                         static_cast<uint16_t>(big.size())};
    EXPECT_EQ(dev.handle_request(set_big, big).err(), error::no_buffer);

    for (uint8_t id = 1U; id <= iris::hid::k_max_report_entries; ++id)
    {
        ASSERT_EQ(dev.set_report(k_report_type_feature, id, std::array<uint8_t, 1U>{{id}}),
                  error::ok);
    }
    EXPECT_EQ(dev.set_report(k_report_type_feature, 200U, std::array<uint8_t, 1U>{}),
              error::table_full);
    // Updating an existing key still succeeds with a full table.
    EXPECT_EQ(dev.set_report(k_report_type_feature, 1U, std::array<uint8_t, 1U>{{9U}}), error::ok);
}

// ── idle (§7.2.3, §7.2.4) ────────────────────────────────────

TEST(hid_requests, set_idle_report_id_zero_resets_all)
{
    hid_device dev{0U};
    setup_packet set_id5{0x21U, k_request_set_idle, static_cast<uint16_t>((50U << 8U) | 5U), 0U,
                         0U};
    ASSERT_TRUE(dev.handle_request(set_id5, {}).has_value());
    EXPECT_EQ(dev.idle_rate(5U), 50U);
    EXPECT_EQ(dev.idle_rate(0U), 0U);
    EXPECT_EQ(dev.idle_rate(6U), 0U);

    setup_packet set_all{0x21U, k_request_set_idle, static_cast<uint16_t>(100U << 8U), 0U, 0U};
    ASSERT_TRUE(dev.handle_request(set_all, {}).has_value());
    EXPECT_EQ(dev.idle_rate(0U), 100U);
    EXPECT_EQ(dev.idle_rate(5U), 100U);
    EXPECT_EQ(dev.idle_rate(255U), 100U);

    std::array<uint8_t, 1U> idle{};
    setup_packet get_idle5{0xA1U, k_request_get_idle, 5U, 0U, 1U};
    ASSERT_TRUE(dev.handle_request(get_idle5, idle).has_value());
    EXPECT_EQ(idle[0], 100U);
}

TEST(hid_requests, idle_and_protocol_direction_rejections)
{
    hid_device dev{0U, false};
    setup_packet set_idle_in{0xA1U, k_request_set_idle, 0U, 0U, 0U};
    EXPECT_FALSE(dev.handle_request(set_idle_in, {}).has_value());
    setup_packet get_idle_empty{0xA1U, k_request_get_idle, 0U, 0U, 0U};
    EXPECT_FALSE(dev.handle_request(get_idle_empty, {}).has_value());
    // Non-boot device does not support protocol requests.
    std::array<uint8_t, 1U> proto{};
    setup_packet get_proto{0xA1U, k_request_get_protocol, 0U, 0U, 1U};
    EXPECT_EQ(dev.handle_request(get_proto, proto).err(), iris::core::error::unsupported);
    // Wrong interface.
    setup_packet other_if{0xA1U, k_request_get_idle, 0U, 3U, 1U};
    EXPECT_EQ(dev.handle_request(other_if, proto).err(), iris::core::error::unsupported);

    hid_device boot{0U, true};
    setup_packet bad_proto{0x21U, k_request_set_protocol, 2U, 0U, 0U};
    EXPECT_EQ(boot.handle_request(bad_proto, {}).err(), error::invalid_argument);
}

// ── configuration reset (§7.2.6) ─────────────────────────────

TEST(hid_requests, configuration_change_resets_protocol_and_idle)
{
    hid_device dev{0U, true, 125U};
    EXPECT_EQ(dev.idle_rate(0U), 125U);
    EXPECT_EQ(dev.idle_rate(7U), 125U);

    setup_packet set_boot{0x21U, k_request_set_protocol, k_protocol_boot, 0U, 0U};
    ASSERT_TRUE(dev.handle_request(set_boot, {}).has_value());
    setup_packet set_all{0x21U, k_request_set_idle, 0U, 0U, 0U};
    ASSERT_TRUE(dev.handle_request(set_all, {}).has_value());
    setup_packet set_id7{0x21U, k_request_set_idle, static_cast<uint16_t>((9U << 8U) | 7U), 0U, 0U};
    ASSERT_TRUE(dev.handle_request(set_id7, {}).has_value());
    EXPECT_EQ(dev.protocol(), k_protocol_boot);
    EXPECT_EQ(dev.idle_rate(0U), 0U);
    EXPECT_EQ(dev.idle_rate(7U), 9U);

    dev.on_configuration_changed(1U);
    EXPECT_EQ(dev.protocol(), k_protocol_report);
    EXPECT_EQ(dev.idle_rate(0U), 125U);
    EXPECT_EQ(dev.idle_rate(7U), 125U);
}

// ── descriptor requests ──────────────────────────────────────

TEST(hid_requests, descriptor_request_rejections)
{
    hid_device dev{0U};
    std::array<uint8_t, 16U> buf{};
    setup_packet get_report_desc{0x81U, k_get_descriptor,
                                 static_cast<uint16_t>(k_descriptor_type_report << 8U), 0U, 16U};
    EXPECT_EQ(dev.handle_request(get_report_desc, buf).err(), error::not_found);
    setup_packet get_physical{0x81U, k_get_descriptor, static_cast<uint16_t>(0x23U << 8U), 0U, 16U};
    EXPECT_EQ(dev.handle_request(get_physical, buf).err(), iris::core::error::unsupported);

    EXPECT_EQ(dev.set_report_descriptor({}), error::invalid_length);
    std::array<uint8_t, 257U> huge{};
    EXPECT_EQ(dev.set_report_descriptor(huge), error::no_buffer);

    // Short wLength truncates the HID descriptor.
    std::array<uint8_t, 4U> small{};
    setup_packet get_hid{0x81U, k_get_descriptor,
                         static_cast<uint16_t>(k_descriptor_type_hid << 8U), 0U, 4U};
    const auto r = dev.handle_request(get_hid, small);
    ASSERT_TRUE(r.has_value());
    EXPECT_EQ(r.value(), 4U);
    EXPECT_EQ(small[0], 9U);
}

// ── boot report rejections ───────────────────────────────────

TEST(hid_boot_keyboard_and_mouse, length_rejections)
{
    std::array<uint8_t, 7U> short_kbd{};
    EXPECT_EQ(boot_keyboard_report::decode(short_kbd).err(), error::invalid_length);
    std::array<uint8_t, 9U> long_kbd{};
    EXPECT_EQ(boot_keyboard_report::decode(long_kbd).err(), error::malformed);
    std::array<uint8_t, 2U> short_mouse{};
    EXPECT_EQ(boot_mouse_report::decode(short_mouse).err(), error::invalid_length);
    EXPECT_EQ(boot_keyboard_leds::decode({}).err(), error::invalid_length);
    boot_mouse_report m{};
    EXPECT_EQ(m.encode(short_mouse), error::invalid_length);
}
