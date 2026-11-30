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
