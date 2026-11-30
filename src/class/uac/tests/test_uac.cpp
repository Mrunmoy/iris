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
    const auto hdr_out = ac_header_descriptor_uac1::decode(hbytes);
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
    const auto cs_out = clock_source_descriptor::decode(csb);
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
    const auto fmt_out = type_i_format_descriptor::decode(fmtb);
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
    std::array<uint8_t, 2U> buf{};
    auto n = u1.handle_request(get_mute, buf);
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
    std::array<uint8_t, 8U> range{};
    n = u2.handle_request(u2_range, range);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 8U);
    EXPECT_EQ(range[0], 1U);
    EXPECT_EQ(range[1], 0U);

    setup_packet u2_mute{};
    u2_mute.bm_request_type = 0xA1U;
    u2_mute.b_request = k_uac2_cur;
    u2_mute.w_value = static_cast<uint16_t>(k_fu_mute_control << 8U);
    std::array<uint8_t, 1U> mbuf{};
    ASSERT_TRUE(u2.handle_request(u2_mute, mbuf).has_value());

    clock_source_controls clock{};
    setup_packet clk_cur{};
    clk_cur.bm_request_type = 0xA1U;
    clk_cur.b_request = k_uac2_cur;
    clk_cur.w_value = static_cast<uint16_t>(k_cs_sam_freq_control << 8U);
    std::array<uint8_t, 14U> cbuf{};
    n = clock.handle_request(clk_cur, cbuf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 4U);
    setup_packet clk_range = clk_cur;
    clk_range.b_request = k_uac2_range;
    n = clock.handle_request(clk_range, cbuf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 14U);

    feedback_value ff{};
    ff.integer_samples = 6U;
    ff.fraction = 0x1234U;
    std::array<uint8_t, 3U> fs{};
    ASSERT_EQ(encode_feedback_fs(ff, fs), error::ok);
    const auto fs_out = decode_feedback_fs(fs);
    ASSERT_TRUE(fs_out.has_value());
    EXPECT_EQ(fs_out.value().integer_samples, 6U);
    EXPECT_EQ(fs_out.value().fraction, 0x1234U);

    ff.fraction = 0xABCDU;
    std::array<uint8_t, 4U> hs{};
    ASSERT_EQ(encode_feedback_hs(ff, hs), error::ok);
    const auto hs_out = decode_feedback_hs(hs);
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
    const auto decoded = midi_event_packet::decode(bytes);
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
