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
    const auto unc_out = format_uncompressed_descriptor::decode(ub);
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
    auto n = neg.handle_request(get_len, buf);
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

    const auto decoded = payload_header::decode(bytes);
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
