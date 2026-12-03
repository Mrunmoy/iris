// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uvc.cpp
/// @brief UVC descriptors, probe/commit, and payload header framing.

#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_stream.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>

using iris::core::error;
using iris::usb::setup_packet;
using iris::uvc::camera_terminal_descriptor;
using iris::uvc::format_mjpeg_descriptor;
using iris::uvc::format_uncompressed_descriptor;
using iris::uvc::frame_mjpeg_descriptor;
using iris::uvc::frame_uncompressed_descriptor;
using iris::uvc::is_video_iad;
using iris::uvc::k_cc_video;
using iris::uvc::k_cs_interface;
using iris::uvc::k_get_cur;
using iris::uvc::k_get_def;
using iris::uvc::k_get_info;
using iris::uvc::k_get_len;
using iris::uvc::k_get_max;
using iris::uvc::k_get_min;
using iris::uvc::k_header_eof;
using iris::uvc::k_header_eoh;
using iris::uvc::k_header_error;
using iris::uvc::k_header_fid;
using iris::uvc::k_header_pts;
using iris::uvc::k_header_scr;
using iris::uvc::k_sc_video_interface_collection;
using iris::uvc::k_set_cur;
using iris::uvc::k_vs_commit_control;
using iris::uvc::k_vs_probe_control;
using iris::uvc::output_terminal_descriptor;
using iris::uvc::payload_header;
using iris::uvc::probe_commit_controls;
using iris::uvc::processing_unit_descriptor;
using iris::uvc::toggle_fid;
using iris::uvc::uvc_stream_negotiator;
using iris::uvc::vc_header_descriptor;

TEST(uvc_descriptors, vc_vs_iad_camera_processing_formats)
{
    EXPECT_TRUE(is_video_iad(k_cc_video, k_sc_video_interface_collection, 0U));
    EXPECT_FALSE(is_video_iad(0x01U, k_sc_video_interface_collection, 0U));

    vc_header_descriptor hdr{};
    hdr.w_total_length = 40U;
    std::array<uint8_t, vc_header_descriptor::k_size> hb{};
    ASSERT_EQ(hdr.encode(hb), error::ok);
    EXPECT_EQ(hb[1], k_cs_interface);
    EXPECT_EQ(hb[2], 0x01U);
    ASSERT_TRUE(vc_header_descriptor::decode(hb).has_value());

    camera_terminal_descriptor cam{};
    std::array<uint8_t, camera_terminal_descriptor::k_size> cb{};
    ASSERT_EQ(cam.encode(cb), error::ok);
    EXPECT_EQ(cb[2], 0x02U);
    EXPECT_EQ(cb[4], 0x01U);
    EXPECT_EQ(cb[5], 0x02U);
    ASSERT_TRUE(camera_terminal_descriptor::decode(cb).has_value());

    processing_unit_descriptor pu{};
    std::array<uint8_t, processing_unit_descriptor::k_size> pb{};
    ASSERT_EQ(pu.encode(pb), error::ok);
    EXPECT_EQ(pb[2], 0x05U);
    ASSERT_TRUE(processing_unit_descriptor::decode(pb).has_value());

    output_terminal_descriptor ot{};
    std::array<uint8_t, output_terminal_descriptor::k_size> ob{};
    ASSERT_EQ(ot.encode(ob), error::ok);
    EXPECT_EQ(ob[2], 0x03U);

    format_uncompressed_descriptor unc{};
    unc.guid_format[0] = 0x59U; // 'Y'
    unc.guid_format[1] = 0x55U; // 'U'
    unc.guid_format[2] = 0x59U; // 'Y'
    unc.guid_format[3] = 0x32U; // '2'
    std::array<uint8_t, format_uncompressed_descriptor::k_size> ub{};
    ASSERT_EQ(unc.encode(ub), error::ok);
    EXPECT_EQ(ub[2], 0x04U);
    EXPECT_EQ(ub[0], 27U);
    const iris::core::result<format_uncompressed_descriptor> unc_out =
        format_uncompressed_descriptor::decode(ub);
    ASSERT_TRUE(unc_out.has_value());
    EXPECT_EQ(unc_out.value().guid_format[0], 0x59U);

    frame_uncompressed_descriptor fr{};
    std::array<uint8_t, frame_uncompressed_descriptor::k_size> fb{};
    ASSERT_EQ(fr.encode(fb), error::ok);
    EXPECT_EQ(fb[2], 0x05U);
    ASSERT_TRUE(frame_uncompressed_descriptor::decode(fb).has_value());

    format_mjpeg_descriptor mj{};
    std::array<uint8_t, format_mjpeg_descriptor::k_size> mb{};
    ASSERT_EQ(mj.encode(mb), error::ok);
    EXPECT_EQ(mb[2], 0x06U);
    ASSERT_TRUE(format_mjpeg_descriptor::decode(mb).has_value());

    frame_mjpeg_descriptor mf{};
    std::array<uint8_t, frame_mjpeg_descriptor::k_size> mfb{};
    ASSERT_EQ(mf.encode(mfb), error::ok);
    EXPECT_EQ(mfb[2], 0x07U);
    ASSERT_TRUE(frame_mjpeg_descriptor::decode(mfb).has_value());
}

TEST(uvc_probe_commit_negotiation, set_get_cur_and_commit)
{
    uvc_stream_negotiator neg{1U};
    std::array<uint8_t, probe_commit_controls::k_size> buf{};

    setup_packet get_len{};
    get_len.bm_request_type = 0xA1U;
    get_len.b_request = k_get_len;
    get_len.w_value = static_cast<uint16_t>(k_vs_probe_control << 8U);
    get_len.w_index = 1U;
    get_len.w_length = 2U;
    iris::core::result<size_t> n = neg.handle_request(get_len, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 2U);
    EXPECT_EQ(buf[0], 48U);

    setup_packet get_info = get_len;
    get_info.b_request = k_get_info;
    get_info.w_length = 1U;
    n = neg.handle_request(get_info, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(buf[0], 0x03U);

    probe_commit_controls probe{};
    probe.b_format_index = 1U;
    probe.b_frame_index = 1U;
    probe.dw_frame_interval = 333333U;
    ASSERT_EQ(probe.encode(buf), error::ok);

    setup_packet set_probe{};
    set_probe.bm_request_type = 0x21U;
    set_probe.b_request = k_set_cur;
    set_probe.w_value = static_cast<uint16_t>(k_vs_probe_control << 8U);
    set_probe.w_index = 1U;
    set_probe.w_length = 48U;
    n = neg.handle_request(set_probe, buf);
    ASSERT_TRUE(n.has_value());

    setup_packet get_probe = set_probe;
    get_probe.bm_request_type = 0xA1U;
    get_probe.b_request = k_get_cur;
    n = neg.handle_request(get_probe, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 48U);
    EXPECT_EQ(neg.probe().b_format_index, 1U);
    EXPECT_NE(neg.probe().dw_max_payload_transfer_size, 0U);

    get_probe.b_request = k_get_min;
    ASSERT_TRUE(neg.handle_request(get_probe, buf).has_value());
    get_probe.b_request = k_get_max;
    ASSERT_TRUE(neg.handle_request(get_probe, buf).has_value());
    get_probe.b_request = k_get_def;
    ASSERT_TRUE(neg.handle_request(get_probe, buf).has_value());

    setup_packet set_commit = set_probe;
    set_commit.w_value = static_cast<uint16_t>(k_vs_commit_control << 8U);
    ASSERT_EQ(neg.probe().encode(buf), error::ok);
    n = neg.handle_request(set_commit, buf);
    ASSERT_TRUE(n.has_value());
    EXPECT_TRUE(neg.committed());
    EXPECT_EQ(neg.commit().b_frame_index, 1U);

    setup_packet get_commit = set_commit;
    get_commit.bm_request_type = 0xA1U;
    get_commit.b_request = k_get_cur;
    ASSERT_TRUE(neg.handle_request(get_commit, buf).has_value());

    // Commit does not support GET_MIN.
    get_commit.b_request = k_get_min;
    EXPECT_EQ(neg.handle_request(get_commit, buf).err(), error::stall);
}

TEST(uvc_payload_header_framing, fid_eof_pts_scr_error)
{
    payload_header hdr{};
    hdr.bm_header_info = static_cast<uint8_t>(k_header_fid | k_header_eof | k_header_pts |
                                              k_header_scr | k_header_error | k_header_eoh);
    hdr.dw_presentation_time = 0x11223344U;
    hdr.scr_source_time_clock = 0xAABBCCDDU;
    hdr.scr_sof_counter = 0x0123U;
    EXPECT_EQ(hdr.header_length(), 12U);

    std::array<uint8_t, 12U> bytes{};
    ASSERT_EQ(hdr.encode(bytes), error::ok);
    EXPECT_EQ(bytes[0], 12U);
    EXPECT_EQ(bytes[1] & k_header_fid, k_header_fid);
    EXPECT_EQ(bytes[1] & k_header_eof, k_header_eof);
    EXPECT_EQ(bytes[1] & k_header_error, k_header_error);

    const iris::core::result<payload_header> decoded = payload_header::decode(bytes);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_TRUE(decoded.value().fid());
    EXPECT_TRUE(decoded.value().eof());
    EXPECT_TRUE(decoded.value().error());
    EXPECT_EQ(decoded.value().dw_presentation_time, 0x11223344U);
    EXPECT_EQ(decoded.value().scr_source_time_clock, 0xAABBCCDDU);
    EXPECT_EQ(decoded.value().scr_sof_counter, 0x0123U);

    const uint8_t toggled = toggle_fid(decoded.value().bm_header_info);
    EXPECT_EQ(toggled & k_header_fid, 0U);

    payload_header minimal{};
    minimal.bm_header_info = k_header_eoh;
    std::array<uint8_t, 2U> minb{};
    ASSERT_EQ(minimal.encode(minb), error::ok);
    EXPECT_EQ(minb[0], 2U);
    ASSERT_TRUE(payload_header::decode(minb).has_value());
}

// ── USB-UVC-002 version and envelope regressions ───────────────
TEST(UvcRemediation, VersionsNegotiationAndErrors)
{
    using namespace iris::uvc;
    for (uvc_version version : {uvc_version::v1_1, uvc_version::v1_5})
    {
        uvc_stream_negotiator neg(3, version);
        std::array<uint8_t, 48> data{};
        const uint16_t length = static_cast<uint16_t>(version);
        setup_packet setup{0xA1, k_get_len, 0x0100, 3, 2};
        ASSERT_TRUE(neg.handle_request(setup, data));
        EXPECT_EQ(data[0], length);
        setup = {0xA1, k_get_min, 0x0100, 3, length};
        ASSERT_TRUE(neg.handle_request(setup, data));
        const iris::core::result<probe_commit_controls> min =
            probe_commit_controls::decode(std::span<const uint8_t>{data}.first(length), version);
        ASSERT_TRUE(min);
        setup.b_request = k_get_max;
        ASSERT_TRUE(neg.handle_request(setup, data));
        const iris::core::result<probe_commit_controls> max =
            probe_commit_controls::decode(std::span<const uint8_t>{data}.first(length), version);
        ASSERT_TRUE(max);
        EXPECT_LE(min.value().dw_frame_interval, max.value().dw_frame_interval);
        setup.b_request = k_get_res;
        ASSERT_TRUE(neg.handle_request(setup, data));
        const iris::core::result<probe_commit_controls> res =
            probe_commit_controls::decode(std::span<const uint8_t>{data}.first(length), version);
        ASSERT_TRUE(res);
        EXPECT_EQ(res.value().dw_frame_interval, 1);
        probe_commit_controls bad;
        bad.version = version;
        bad.b_format_index = 255;
        bad.b_frame_index = 0;
        bad.dw_frame_interval = 1;
        bad.dw_max_video_frame_size = 1;
        bad.dw_max_payload_transfer_size = 1;
        bad.dw_clock_frequency = 1;
        ASSERT_EQ(bad.encode(data), error::ok);
        setup = {0x21, k_set_cur, 0x0100, 3, length};
        ASSERT_TRUE(neg.handle_request(setup, data));
        EXPECT_EQ(neg.probe().b_format_index, 1);
        EXPECT_EQ(neg.probe().b_frame_index, 1);
        EXPECT_EQ(neg.probe().dw_frame_interval, 333333);
        EXPECT_EQ(neg.probe().dw_max_video_frame_size, 153600);
        EXPECT_EQ(neg.probe().dw_max_payload_transfer_size, 1024);
        EXPECT_EQ(neg.probe().dw_clock_frequency, 48000000);
        setup.w_value = 0x0200;
        EXPECT_FALSE(neg.handle_request(setup, data));
        EXPECT_EQ(neg.last_error_code(), 4);
        EXPECT_FALSE(neg.committed());
        ASSERT_EQ(neg.probe().encode(data), error::ok);
        ASSERT_TRUE(neg.handle_request(setup, data));
        EXPECT_TRUE(neg.committed());
        EXPECT_EQ(neg.last_error_code(), 0);
        for (uint8_t type : {uint8_t{0xA1}, uint8_t{0x20}, uint8_t{0x22}, uint8_t{0x01}})
        {
            setup.bm_request_type = type;
            EXPECT_FALSE(neg.handle_request(setup, data));
        }
        setup = {0xA1, k_get_cur, 0x0100, 3, length};
        for (uint16_t index : {uint16_t{2}, uint16_t{0x0103}})
        {
            setup.w_index = index;
            EXPECT_FALSE(neg.handle_request(setup, data));
        }
        setup.w_index = 3;
        setup.w_value = 0x0101;
        EXPECT_FALSE(neg.handle_request(setup, data));
        setup.w_value = 0x0300;
        EXPECT_FALSE(neg.handle_request(setup, data));
        setup.w_value = 0x0100;
        setup.w_length = static_cast<uint16_t>(length - 1);
        EXPECT_FALSE(neg.handle_request(setup, data));
        setup.w_length = length;
        EXPECT_FALSE(neg.handle_request(setup, std::span<uint8_t>{data}.first(length - 1U)));
    }
}
TEST(UvcRemediation, InputHeaderAndDescriptorInvariants)
{
    using namespace iris::uvc;
    EXPECT_FALSE(is_video_iad(k_cc_video, k_sc_video_interface_collection, 1));
    vs_input_header_descriptor header;
    header.b_num_formats = 2;
    header.w_total_length = 15;
    header.bma_controls[1] = 3;
    std::array<uint8_t, 32> wire{};
    ASSERT_EQ(header.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 15);
    EXPECT_EQ(wire[12], 1);
    const iris::core::result<vs_input_header_descriptor> decoded =
        vs_input_header_descriptor::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().bma_controls[1], 3);
    wire[12] = 2;
    EXPECT_FALSE(vs_input_header_descriptor::decode(wire));
    wire[12] = 1;
    wire[7] = 2;
    EXPECT_FALSE(vs_input_header_descriptor::decode(wire));
    header.b_endpoint_address = 1;
    EXPECT_EQ(header.encode(wire), error::invalid_argument);
    vc_header_descriptor vc;
    vc.b_in_collection = 2;
    EXPECT_EQ(vc.encode(wire), error::invalid_argument);
    frame_uncompressed_descriptor frame;
    frame.b_frame_index = 0;
    EXPECT_EQ(frame.encode(wire), error::invalid_argument);
    format_mjpeg_descriptor format;
    format.b_copy_protect = 2;
    EXPECT_EQ(format.encode(wire), error::invalid_argument);
    const std::array<uint8_t, 3> extension{3, 0, 0};
    EXPECT_FALSE(payload_header::decode(extension));
}

TEST(UvcRemediation, Version15ExtensionRoundTrip)
{
    probe_commit_controls controls;
    controls.b_usage = 1;
    controls.b_bit_depth_luma = 8;
    controls.bm_settings = 1;
    controls.b_max_number_of_ref_frames_plus1 = 2;
    controls.bm_rate_control_modes = 0x1234;
    controls.bm_layout_per_stream = {0x0123, 0x4567, 0x89AB, 0xCDEF};
    std::array<uint8_t, 48> wire{};
    ASSERT_EQ(controls.encode(wire), error::ok);
    const iris::core::result<probe_commit_controls> decoded = probe_commit_controls::decode(wire);
    ASSERT_TRUE(decoded);
    EXPECT_EQ(decoded.value().b_usage, 1);
    EXPECT_EQ(decoded.value().bm_rate_control_modes, 0x1234);
    EXPECT_EQ(decoded.value().bm_layout_per_stream, controls.bm_layout_per_stream);
    EXPECT_FALSE(probe_commit_controls::decode(wire, static_cast<iris::uvc::uvc_version>(0)));
    controls.version = static_cast<iris::uvc::uvc_version>(0);
    EXPECT_EQ(controls.encode(wire), error::invalid_argument);
}

TEST(UvcRemediation, RejectsReservedInterlaceFlags)
{
    format_uncompressed_descriptor descriptor;
    std::array<uint8_t, 27> wire{};
    for (uint8_t reserved : {uint8_t{8}, uint8_t{64}, uint8_t{128}})
    {
        descriptor.bm_interlace_flags = reserved;
        EXPECT_EQ(descriptor.encode(wire), error::invalid_argument);
        descriptor.bm_interlace_flags = 0;
        ASSERT_EQ(descriptor.encode(wire), error::ok);
        wire[25] = reserved;
        EXPECT_FALSE(format_uncompressed_descriptor::decode(wire));
    }
}
