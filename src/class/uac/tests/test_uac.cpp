// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uac.cpp
/// @brief UAC descriptors, controls/feedback, and USB-MIDI packets.

#include "iris/class/uac/descriptors.hpp"
#include "iris/class/uac/midi.hpp"
#include "iris/class/uac/uac.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::core::error;
using iris::uac::ac_header_descriptor_uac1;
using iris::uac::as_alternate_setting_info;
using iris::uac::as_general_descriptor_uac1;
using iris::uac::clock_source_controls;
using iris::uac::clock_source_descriptor;
using iris::uac::decode_feedback_fs;
using iris::uac::decode_feedback_hs;
using iris::uac::encode_feedback_fs;
using iris::uac::encode_feedback_hs;
using iris::uac::feature_unit_controls_uac1;
using iris::uac::feature_unit_controls_uac2;
using iris::uac::feature_unit_descriptor_uac1;
using iris::uac::feedback_value;
using iris::uac::has_zero_bandwidth_alt0_pattern;
using iris::uac::input_terminal_descriptor;
using iris::uac::k_cs_interface;
using iris::uac::k_cs_sam_freq_control;
using iris::uac::k_fu_mute_control;
using iris::uac::k_fu_volume_control;
using iris::uac::k_uac1_get_cur;
using iris::uac::k_uac1_get_max;
using iris::uac::k_uac1_get_min;
using iris::uac::k_uac1_get_res;
using iris::uac::k_uac1_set_cur;
using iris::uac::k_uac2_cur;
using iris::uac::k_uac2_range;
using iris::uac::midi_cin;
using iris::uac::midi_event_packet;
using iris::uac::output_terminal_descriptor;
using iris::uac::type_i_format_descriptor;
using iris::usb::setup_packet;

TEST(uac_descriptors_and_alt_settings, ac_as_terminals_feature_clock_and_type_i)
{
    ac_header_descriptor_uac1 hdr{};
    hdr.w_total_length = 50U;
    hdr.ba_interface_nr = 1U;
    std::array<uint8_t, ac_header_descriptor_uac1::k_size> hbytes{};
    ASSERT_EQ(hdr.encode(hbytes), error::ok);
    EXPECT_EQ(hbytes[1], k_cs_interface);
    EXPECT_EQ(hbytes[2], 0x01U);
    const iris::core::result<ac_header_descriptor_uac1> hdr_out =
        ac_header_descriptor_uac1::decode(hbytes);
    ASSERT_TRUE(hdr_out.has_value());
    EXPECT_EQ(hdr_out.value().w_total_length, 50U);

    input_terminal_descriptor it{};
    std::array<uint8_t, input_terminal_descriptor::k_size> itb{};
    ASSERT_EQ(it.encode(itb), error::ok);
    EXPECT_EQ(itb[2], 0x02U);
    ASSERT_TRUE(input_terminal_descriptor::decode(itb).has_value());

    output_terminal_descriptor ot{};
    std::array<uint8_t, output_terminal_descriptor::k_size> otb{};
    ASSERT_EQ(ot.encode(otb), error::ok);
    EXPECT_EQ(otb[2], 0x03U);

    feature_unit_descriptor_uac1 fu{};
    std::array<uint8_t, feature_unit_descriptor_uac1::k_size> fub{};
    ASSERT_EQ(fu.encode(fub), error::ok);
    EXPECT_EQ(fub[2], 0x06U);
    EXPECT_EQ(fub[5], 1U);
    EXPECT_EQ(fub[6], 0x03U);

    clock_source_descriptor cs{};
    std::array<uint8_t, clock_source_descriptor::k_size> csb{};
    ASSERT_EQ(cs.encode(csb), error::ok);
    EXPECT_EQ(csb[2], 0x0AU);
    const iris::core::result<clock_source_descriptor> cs_out = clock_source_descriptor::decode(csb);
    ASSERT_TRUE(cs_out.has_value());
    EXPECT_EQ(cs_out.value().b_clock_id, 4U);

    as_general_descriptor_uac1 as{};
    std::array<uint8_t, as_general_descriptor_uac1::k_size> asb{};
    ASSERT_EQ(as.encode(asb), error::ok);
    EXPECT_EQ(asb[2], 0x01U);

    type_i_format_descriptor fmt{};
    fmt.t_sam_freq = 48000U;
    std::array<uint8_t, type_i_format_descriptor::k_size> fmtb{};
    ASSERT_EQ(fmt.encode(fmtb), error::ok);
    EXPECT_EQ(fmtb[2], 0x02U);
    EXPECT_EQ(fmtb[3], 0x01U);
    EXPECT_EQ(fmtb[7], 1U);
    EXPECT_EQ(fmtb[8], 0x80U);
    EXPECT_EQ(fmtb[9], 0xBBU);
    EXPECT_EQ(fmtb[10], 0x00U);
    const iris::core::result<type_i_format_descriptor> fmt_out =
        type_i_format_descriptor::decode(fmtb);
    ASSERT_TRUE(fmt_out.has_value());
    EXPECT_EQ(fmt_out.value().t_sam_freq, 48000U);

    const std::array<as_alternate_setting_info, 2U> alts{{
        {0U, 0U},
        {1U, 1U},
    }};
    EXPECT_TRUE(has_zero_bandwidth_alt0_pattern(alts));
    const std::array<as_alternate_setting_info, 1U> bad{{{1U, 1U}}};
    EXPECT_FALSE(has_zero_bandwidth_alt0_pattern(bad));
}

TEST(uac_controls_and_feedback, mute_volume_clock_and_explicit_feedback)
{
    feature_unit_controls_uac1 u1{};
    setup_packet get_mute{};
    get_mute.bm_request_type = 0xA1U;
    get_mute.b_request = k_uac1_get_cur;
    get_mute.w_value = static_cast<uint16_t>(k_fu_mute_control << 8U);
    get_mute.w_length = 1U;
    get_mute.w_index = 0x0300U;
    std::array<uint8_t, 2U> buf{};
    iris::core::result<size_t> n = u1.handle_request(get_mute, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 1U);
    EXPECT_EQ(buf[0], 0U);

    setup_packet set_mute = get_mute;
    set_mute.bm_request_type = 0x21U;
    set_mute.b_request = k_uac1_set_cur;
    buf[0] = 1U;
    n = u1.handle_request(set_mute, std::span<uint8_t>{buf}.first(1U));
    ASSERT_TRUE(n.has_value());
    EXPECT_TRUE(u1.mute);

    setup_packet get_vol = get_mute;
    get_vol.w_value = static_cast<uint16_t>(k_fu_volume_control << 8U);
    get_vol.w_length = 2U;
    get_vol.b_request = k_uac1_get_min;
    n = u1.handle_request(get_vol, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 2U);
    get_vol.b_request = k_uac1_get_max;
    ASSERT_TRUE(u1.handle_request(get_vol, buf).has_value());
    get_vol.b_request = k_uac1_get_res;
    ASSERT_TRUE(u1.handle_request(get_vol, buf).has_value());
    get_vol.b_request = k_uac1_get_cur;
    ASSERT_TRUE(u1.handle_request(get_vol, buf).has_value());

    feature_unit_controls_uac2 u2{};
    setup_packet u2_range{};
    u2_range.bm_request_type = 0xA1U;
    u2_range.b_request = k_uac2_range;
    u2_range.w_value = static_cast<uint16_t>(k_fu_volume_control << 8U);
    u2_range.w_length = 8U;
    u2_range.w_index = 0x0300U;
    std::array<uint8_t, 8U> range{};
    n = u2.handle_request(u2_range, range);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 8U);
    EXPECT_EQ(range[0], 1U);
    EXPECT_EQ(range[1], 0U);

    setup_packet u2_mute{};
    u2_mute.w_index = 0x0300U;
    u2_mute.w_length = 1U;
    u2_mute.bm_request_type = 0xA1U;
    u2_mute.b_request = k_uac2_cur;
    u2_mute.w_value = static_cast<uint16_t>(k_fu_mute_control << 8U);
    std::array<uint8_t, 1U> mbuf{};
    ASSERT_TRUE(u2.handle_request(u2_mute, mbuf).has_value());

    clock_source_controls clock{};
    setup_packet clk_cur{};
    clk_cur.w_index = 0x0400U;
    clk_cur.w_length = 4U;
    clk_cur.bm_request_type = 0xA1U;
    clk_cur.b_request = k_uac2_cur;
    clk_cur.w_value = static_cast<uint16_t>(k_cs_sam_freq_control << 8U);
    std::array<uint8_t, 14U> cbuf{};
    n = clock.handle_request(clk_cur, cbuf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 4U);
    setup_packet clk_range = clk_cur;
    clk_range.b_request = k_uac2_range;
    clk_range.w_length = 14U;
    n = clock.handle_request(clk_range, cbuf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 14U);

    feedback_value ff{};
    ff.integer_samples = 6U;
    ff.fraction = 0x1234U;
    std::array<uint8_t, 3U> fs{};
    ASSERT_EQ(encode_feedback_fs(ff, fs), error::ok);
    const iris::core::result<feedback_value> fs_out = decode_feedback_fs(fs);
    ASSERT_TRUE(fs_out.has_value());
    EXPECT_EQ(fs_out.value().integer_samples, 6U);
    EXPECT_EQ(fs_out.value().fraction, 0x1234U);

    ff.fraction = 0xABCDU;
    std::array<uint8_t, 4U> hs{};
    ASSERT_EQ(encode_feedback_hs(ff, hs), error::ok);
    const iris::core::result<feedback_value> hs_out = decode_feedback_hs(hs);
    ASSERT_TRUE(hs_out.has_value());
    EXPECT_EQ(hs_out.value().integer_samples, 6U);
    EXPECT_EQ(hs_out.value().fraction, 0xABCDU);
}

TEST(usb_midi_event_packets, encode_decode_table_examples)
{
    // midi10.pdf Table 4-2: Note-on on cable 1 -> 19 9n kk vv
    midi_event_packet note{};
    note.cable = 0x1U;
    note.cin = midi_cin::note_on;
    note.midi = {0x90U, 0x3CU, 0x40U};
    std::array<uint8_t, 4U> bytes{};
    ASSERT_EQ(note.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0x19U);
    EXPECT_EQ(bytes[1], 0x90U);
    EXPECT_EQ(bytes[2], 0x3CU);
    EXPECT_EQ(bytes[3], 0x40U);
    const iris::core::result<midi_event_packet> decoded = midi_event_packet::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().cable, 0x1U);
    EXPECT_EQ(decoded.value().cin, midi_cin::note_on);

    // Control change on cable 10: AB Bn pp vv
    midi_event_packet cc{};
    cc.cable = 0xAU;
    cc.cin = midi_cin::control_change;
    cc.midi = {0xB0U, 0x07U, 0x7FU};
    ASSERT_EQ(cc.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0xABU);

    // Real-time F8 on cable 3: 3F F8 00 00
    midi_event_packet rt{};
    rt.cable = 0x3U;
    rt.cin = midi_cin::single_byte;
    rt.midi = {0xF8U, 0x00U, 0x00U};
    ASSERT_EQ(rt.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 0x3FU);
    EXPECT_EQ(bytes[1], 0xF8U);
}

// ── USB-UAC-002 request validation ────────────────────────────
TEST(UacRemediation, DirectionAddressLengthAndQuantization)
{
    feature_unit_controls_uac1 control;
    control.interface_number = 2;
    control.entity_id = 7;
    control.volume_min = -1000;
    control.volume_max = 0;
    control.volume_res = 100;
    std::array<uint8_t, 8> data{0xDD, 0xFE}; // -291 rounds down to -300.
    setup_packet setup{0xA1, 1, 0x0200, 0x0702, 2};
    EXPECT_FALSE(control.handle_request(setup, data));
    EXPECT_EQ(control.volume_cur, 0);
    setup.bm_request_type = 0x21;
    ASSERT_TRUE(control.handle_request(setup, data));
    EXPECT_EQ(control.volume_cur, -300);
    for (uint16_t address : {uint16_t{0x0703}, uint16_t{0x0802}})
    {
        setup.w_index = address;
        EXPECT_FALSE(control.handle_request(setup, data));
    }
    setup.w_index = 0x0702;
    setup.w_value = 0x0202;
    EXPECT_FALSE(control.handle_request(setup, data));
    setup.w_value = 0x0200;
    setup.w_length = 1;
    EXPECT_FALSE(control.handle_request(setup, data));
    setup.w_length = 2;
    data[0] = 0;
    data[1] = 0x80;
    ASSERT_TRUE(control.handle_request(setup, data));
    EXPECT_EQ(control.volume_cur, iris::uac::k_volume_silence);
    data[0] = 0xFF;
    data[1] = 0x7F;
    ASSERT_TRUE(control.handle_request(setup, data));
    EXPECT_EQ(control.volume_cur, 0);
    data[0] = 1;
    data[1] = 0x80;
    ASSERT_TRUE(control.handle_request(setup, data));
    EXPECT_EQ(control.volume_cur, -1000);
    setup.bm_request_type = 0xA1;
    setup.b_request = 0x81;
    setup.w_length = 0;
    ASSERT_TRUE(control.handle_request(setup, data));
    EXPECT_EQ(control.handle_request(setup, data).value(), 0);
    setup.w_length = 2;
    EXPECT_EQ(control.handle_request(setup, std::span<uint8_t>{data}.first(1)).value(), 1);
}
TEST(UacRemediation, Uac2RangeAndClock)
{
    feature_unit_controls_uac2 control;
    std::array<uint8_t, 14> data{};
    setup_packet setup{0xA1, 2, 0x0200, 0x0300, 2};
    const iris::core::result<size_t> range =
        control.handle_request(setup, std::span<uint8_t>{data}.first(2));
    ASSERT_TRUE(range);
    EXPECT_EQ(range.value(), 2);
    EXPECT_EQ(data[0], 1);
    setup.bm_request_type = 0x21;
    EXPECT_FALSE(control.handle_request(setup, data));
    clock_source_controls clock;
    setup = {0xA1, 2, 0x0100, 0x0400, 2};
    ASSERT_TRUE(clock.handle_request(setup, std::span<uint8_t>{data}.first(2)));
    EXPECT_EQ(data[0], 1);
    setup.w_value = 0x0101;
    EXPECT_FALSE(clock.handle_request(setup, data));
    setup = {0x21, 1, 0x0100, 0x0400, 4};
    data = {0xFF, 0xFF, 0xFF, 0x7F};
    ASSERT_TRUE(clock.handle_request(setup, data));
    EXPECT_EQ(clock.sample_freq_cur, 48000);
    data = {0, 0, 0, 0};
    ASSERT_TRUE(clock.handle_request(setup, data));
    EXPECT_EQ(clock.sample_freq_cur, 44100);
    data = {0xCE, 0xAC, 0, 0};
    ASSERT_TRUE(clock.handle_request(setup, data));
    EXPECT_EQ(clock.sample_freq_cur, 44200);
    setup.w_length = 3;
    EXPECT_FALSE(clock.handle_request(setup, data));
    EXPECT_EQ(encode_feedback_fs({1, 0x4000}, data), error::invalid_argument);
}
TEST(UacRemediation, DescriptorInvariantsAndUac2Codecs)
{
    using namespace iris::uac;
    std::array<uint8_t, 16> wire{};
    ac_header_descriptor_uac2 header;
    ASSERT_EQ(header.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 9);
    ASSERT_TRUE(ac_header_descriptor_uac2::decode(wire));
    as_general_descriptor_uac2 general;
    ASSERT_EQ(general.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 16);
    ASSERT_TRUE(as_general_descriptor_uac2::decode(wire));
    type_i_format_descriptor_uac2 format;
    ASSERT_EQ(format.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 6);
    ASSERT_TRUE(type_i_format_descriptor_uac2::decode(wire));
    wire[4] = 5;
    EXPECT_FALSE(type_i_format_descriptor_uac2::decode(wire));
    format.b_bit_resolution = 17;
    EXPECT_EQ(format.encode(wire), error::invalid_argument);
    ac_header_descriptor_uac1 old;
    old.b_in_collection = 2;
    EXPECT_EQ(old.encode(wire), error::invalid_argument);
    old.b_in_collection = 1;
    ASSERT_EQ(old.encode(wire), error::ok);
    wire[7] = 2;
    EXPECT_FALSE(ac_header_descriptor_uac1::decode(wire));
    type_i_format_descriptor old_format;
    old_format.b_subframe_size = 0;
    EXPECT_EQ(old_format.encode(wire), error::invalid_argument);
    clock_source_descriptor clock;
    EXPECT_EQ(clock.bm_attributes, 3);
    clock.b_clock_id = 0;
    EXPECT_EQ(clock.encode(wire), error::invalid_argument);
    const std::array<as_alternate_setting_info, 3> duplicate{{{0, 0}, {0, 0}, {1, 1}}};
    EXPECT_FALSE(has_zero_bandwidth_alt0_pattern(duplicate));
    const std::array<as_alternate_setting_info, 2> bulk{{{0, 0}, {1, 1, 2}}};
    EXPECT_FALSE(has_zero_bandwidth_alt0_pattern(bulk));
}
TEST(UacRemediation, MidiPadding)
{
    for (uint8_t cin = 0; cin < 16; ++cin)
    {
        midi_event_packet packet;
        packet.cin = static_cast<midi_cin>(cin);
        packet.midi = {1, 2, 3};
        std::array<uint8_t, 4> wire{};
        ASSERT_EQ(packet.encode(wire), error::ok);
        const uint8_t length = iris::uac::midi_cin_payload_size(packet.cin);
        const iris::core::result<midi_event_packet> decoded = midi_event_packet::decode(wire);
        ASSERT_TRUE(decoded);
        if (length == 1U)
        {
            EXPECT_EQ(decoded.value().midi[1], 0);
        }
        if (length == 1U || length == 2U)
        {
            EXPECT_EQ(decoded.value().midi[2], 0);
        }

        if (length == 1)
        {
            EXPECT_EQ(wire[2], 0);
        }
        if (length == 1 || length == 2)
        {
            EXPECT_EQ(wire[3], 0);
        }
    }
    midi_event_packet packet;
    packet.cin = static_cast<midi_cin>(16);
    std::array<uint8_t, 4> wire{};
    EXPECT_EQ(packet.encode(wire), error::invalid_argument);
}
