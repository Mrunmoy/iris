// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uvc_streaming.cpp
/// @brief End-to-end UVC camera (uvc_device) to UVC host driver (uvc_host) over sim_bus.
/// @note Specs: USB-UVC-1.1 / USB-UVC-1.5 §2.4.3.3 (payload header FID/EOF/PTS/SCR/ERR),
///       §4.2.1.2 (Request Error Code Control), §4.3.1.1 (Probe/Commit 34 B / 48 B);
///       USB-IAD-CLASS-1.0; USB-2.0 §5.6 (isochronous), §9.4.10 (SET_INTERFACE).
///       Requirements: USB-UVC-001..003, USB-HOST-001.

#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_device.hpp"
#include "iris/class/uvc/uvc_host.hpp"
#include "iris/class/uvc/uvc_stream.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::uvc::uvc_version;

// ── file-local ───────────────────────────────────────────────

using bus_type = iris::pal::sim::sim_bus<8U, 8U, 64U>;
using device_stack_type = iris::device::device_stack<4U, 4U, 512U>;
using host_stack_type = iris::host::host_stack<4U>;

constexpr uint8_t k_vc_interface = 0U;
constexpr uint8_t k_vs_interface = 1U;
constexpr iris::usb::endpoint_address k_video_in{0x81U};
constexpr uint16_t k_iso_mps = 1024U;
constexpr uint32_t k_interval_30fps = 333333U;
constexpr size_t k_host_buffer_bytes = 4096U;

// Uncompressed payload §2.1 Table 2-1: YUY2 GUID 32595559-0000-0010-8000-00AA00389B71.
constexpr std::array<uint8_t, 16U> k_guid_yuy2{0x59U, 0x55U, 0x59U, 0x32U, 0x00U, 0x00U,
                                               0x10U, 0x00U, 0x80U, 0x00U, 0x00U, 0xAAU,
                                               0x00U, 0x38U, 0x9BU, 0x71U};

constexpr std::array<iris::pal::dcd_endpoint_config, 1U> k_video_endpoints{
    iris::pal::dcd_endpoint_config{k_video_in, iris::usb::transfer_type::isochronous, k_iso_mps, 1U,
                                   1U}};

struct stream_profile
{
    uvc_version version{uvc_version::v1_5};
    bool emit_eof{true};
};

[[nodiscard]] uint16_t bcd_for(const uvc_version version)
{
    return version == uvc_version::v1_1 ? uint16_t{0x0110U} : uint16_t{0x0150U};
}

template <typename Descriptor>
void append(std::vector<uint8_t>& out, const Descriptor& descriptor, const size_t size)
{
    std::vector<uint8_t> bytes(size);
    ASSERT_EQ(descriptor.encode(bytes), error::ok);
    out.insert(out.end(), bytes.begin(), bytes.end());
}

void append_interface(std::vector<uint8_t>& out, const uint8_t number, const uint8_t alternate,
                      const uint8_t endpoints, const uint8_t sub_class, const uint8_t protocol)
{
    iris::usb::interface_descriptor iface{};
    iface.b_interface_number = number;
    iface.b_alternate_setting = alternate;
    iface.b_num_endpoints = endpoints;
    iface.b_interface_class = iris::uvc::k_cc_video;
    iface.b_interface_sub_class = sub_class;
    iface.b_interface_protocol = protocol;
    append(out, iface, iris::usb::interface_descriptor::k_size);
}

/// VC (header, camera terminal, processing unit, output terminal) + VS alt 0 (input header,
/// YUY2 format, 320x240 frame) + VS alt 1 (isochronous IN 1024). UVC 1.5 Appendix D layout.
[[nodiscard]] std::vector<uint8_t> make_video_function(const uint16_t bcd_uvc)
{
    using namespace iris::uvc;
    const uint8_t protocol = bcd_uvc == 0x0150U ? k_pc_protocol_15 : uint8_t{0U};
    std::vector<uint8_t> body{};
    append_interface(body, k_vc_interface, 0U, 0U, k_sc_videocontrol, protocol);
    vc_header_descriptor header{};
    header.bcd_uvc = bcd_uvc;
    header.w_total_length = static_cast<uint16_t>(
        vc_header_descriptor::k_size + camera_terminal_descriptor::k_size +
        processing_unit_descriptor::k_size + output_terminal_descriptor::k_size);
    header.ba_interface_nr = k_vs_interface;
    append(body, header, vc_header_descriptor::k_size);
    append(body, camera_terminal_descriptor{}, camera_terminal_descriptor::k_size);
    append(body, processing_unit_descriptor{}, processing_unit_descriptor::k_size);
    append(body, output_terminal_descriptor{}, output_terminal_descriptor::k_size);

    append_interface(body, k_vs_interface, 0U, 0U, k_sc_videostreaming, protocol);
    vs_input_header_descriptor input{};
    input.b_num_formats = 1U;
    input.w_total_length =
        static_cast<uint16_t>(input.wire_size() + format_uncompressed_descriptor::k_size +
                              frame_uncompressed_descriptor::k_size);
    input.b_endpoint_address = k_video_in.raw();
    input.b_terminal_link = 3U;
    append(body, input, input.wire_size());
    format_uncompressed_descriptor format{};
    format.guid_format = k_guid_yuy2;
    append(body, format, format_uncompressed_descriptor::k_size);
    frame_uncompressed_descriptor frame{};
    frame.w_width = 320U;
    frame.w_height = 240U;
    frame.dw_min_bit_rate = 320U * 240U * 16U * 15U;
    frame.dw_max_bit_rate = 320U * 240U * 16U * 30U;
    frame.dw_max_video_frame_buffer_size = 320U * 240U * 2U;
    frame.dw_default_frame_interval = k_interval_30fps;
    frame.dw_frame_interval = k_interval_30fps;
    append(body, frame, frame_uncompressed_descriptor::k_size);

    append_interface(body, k_vs_interface, 1U, 1U, k_sc_videostreaming, protocol);
    iris::usb::endpoint_descriptor endpoint{};
    endpoint.b_endpoint_address = k_video_in.raw();
    endpoint.bm_attributes = 0x05U; // Isochronous, asynchronous (USB-2.0 Table 9-13).
    endpoint.w_max_packet_size = k_iso_mps;
    endpoint.b_interval = 1U;
    append(body, endpoint, iris::usb::endpoint_descriptor::k_size);
    return body;
}

[[nodiscard]] std::vector<uint8_t> make_frame(const size_t size, const uint8_t seed)
{
    std::vector<uint8_t> bytes(size);
    for (size_t i = 0U; i < size; ++i)
    {
        bytes[i] = static_cast<uint8_t>((i * 7U + seed) & 0xFFU);
    }
    return bytes;
}

class frame_sink final : public iris::uvc::uvc_frame_listener
{
public:
    explicit frame_sink(iris::uvc::uvc_host& host)
        : m_host(host)
    {
    }
    void on_frame(const std::span<const uint8_t> frame,
                  const iris::uvc::uvc_frame_meta& meta) noexcept override
    {
        frames.emplace_back(frame.begin(), frame.end());
        metas.push_back(meta);
        m_host.release_frame();
    }
    std::vector<std::vector<uint8_t>> frames{};
    std::vector<iris::uvc::uvc_frame_meta> metas{};

private:
    iris::uvc::uvc_host& m_host;
};

class sent_counter final : public iris::uvc::uvc_device_listener
{
public:
    void on_frame_sent(const uint32_t frame_bytes) noexcept override
    {
        sent.push_back(frame_bytes);
    }
    void on_frame_aborted(const uint32_t /*sent_bytes*/) noexcept override
    {
        ++aborted;
    }
    std::vector<uint32_t> sent{};
    size_t aborted{0U};
};

// ── sim_bus fixture ──────────────────────────────────────────

class uvc_sim_base : public ::testing::TestWithParam<stream_profile>
{
protected:
    uvc_sim_base()
        : m_device_config{k_vc_interface,     k_vs_interface, k_video_in, k_iso_mps,
                          GetParam().version, true,           true,       GetParam().emit_eof}
        , camera{bus.device(), m_device_config}
    {
    }

    void SetUp() override
    {
        const std::vector<uint8_t> body = make_video_function(bcd_for(GetParam().version));
        const iris::usb::interface_association_descriptor iad{
            0U, 2U, iris::uvc::k_cc_video, iris::uvc::k_sc_video_interface_collection, 0U, 0U};
        ASSERT_EQ(builder.add_associated_function(iad, body), error::ok);
        ASSERT_EQ(builder.bind_endpoints({k_vs_interface, 1U, k_video_endpoints}), error::ok);
        ASSERT_TRUE(builder.finish(1U, 0U, 0x80U, 250U).has_value());
        iris::usb::device_descriptor device{};
        device.bcd_usb = 0x0200U;
        device.b_max_packet_size0 = 64U;
        device.id_vendor = 0x1209U;
        device.id_product = 0x0002U;
        device.b_num_configurations = 1U;
        ASSERT_EQ(provider.load(device, builder), error::ok);

        ASSERT_EQ(stack.register_interface_handler(k_vc_interface, camera), error::ok);
        ASSERT_EQ(stack.register_interface_handler(k_vs_interface, camera), error::ok);
        camera.set_listener(&device_events);
        uvc.set_frame_listener(&sink);
        ASSERT_EQ(host.register_class_driver(iris::uvc::k_cc_video, iris::uvc::k_sc_videocontrol,
                                             0xFFU, uvc),
                  error::ok);
        ASSERT_EQ(stack.start(), error::ok);
        ASSERT_EQ(host.start(), error::ok);
    }

    /// One cooperative round: host, bus, device, host; advances timers during enumeration.
    [[nodiscard]] ::testing::AssertionResult pump_once()
    {
        if (host.state_on_port(1U) == iris::host::device_attach_state::attached)
        {
            clock.advance_us(iris::host::host_stack_core::k_attach_debounce_us);
        }
        else if (host.state_on_port(1U) == iris::host::device_attach_state::defaulted &&
                 host.address_on_port(1U) == 0U)
        {
            clock.advance_us(iris::host::host_stack_core::k_reset_recovery_us);
        }
        if (const error err = host.poll(); err != error::ok)
        {
            return ::testing::AssertionFailure() << "host poll " << static_cast<int>(err);
        }
        if (const error err = bus.step(); err != error::ok && err != error::queue_full)
        {
            return ::testing::AssertionFailure() << "bus step " << static_cast<int>(err);
        }
        if (const error err = stack.poll(); err != error::ok)
        {
            return ::testing::AssertionFailure() << "device poll " << static_cast<int>(err);
        }
        if (const error err = host.poll(); err != error::ok)
        {
            return ::testing::AssertionFailure() << "host poll " << static_cast<int>(err);
        }
        clock.advance_us(2000U);
        phases.push_back(uvc.state());
        return ::testing::AssertionSuccess();
    }

    [[nodiscard]] ::testing::AssertionResult pump_until(const std::function<bool()>& done,
                                                        const size_t max_rounds = 512U)
    {
        for (size_t i = 0U; i < max_rounds; ++i)
        {
            if (done())
            {
                return ::testing::AssertionSuccess();
            }
            const ::testing::AssertionResult round = pump_once();
            if (!round)
            {
                return round;
            }
        }
        return done() ? ::testing::AssertionSuccess()
                      : ::testing::AssertionFailure() << "condition not reached";
    }

    [[nodiscard]] ::testing::AssertionResult enumerate_and_start()
    {
        const ::testing::AssertionResult bound = pump_until(
            [this]
            {
                return uvc.state() == iris::uvc::uvc_host::phase::idle &&
                       stack.state() == iris::device::device_state::configured;
            });
        if (!bound)
        {
            return bound;
        }
        phases.clear();
        if (const error err = uvc.start_stream(1U, 1U, k_interval_30fps, host_buffer);
            err != error::ok)
        {
            return ::testing::AssertionFailure() << "start_stream " << static_cast<int>(err);
        }
        return pump_until([this] { return uvc.streaming() && camera.streaming(); });
    }

    /// Submit one frame and pump until the camera has released it.
    [[nodiscard]] ::testing::AssertionResult send_frame(const std::vector<uint8_t>& frame,
                                                        const uint32_t pts)
    {
        if (const error err =
                camera.submit_frame(frame, pts, pts * 3U, static_cast<uint16_t>(pts & 0x7FFU));
            err != error::ok)
        {
            return ::testing::AssertionFailure() << "submit_frame " << static_cast<int>(err);
        }
        return pump_until([this] { return camera.frame_complete(); });
    }

    iris::uvc::uvc_device_config m_device_config;
    bus_type bus{iris::usb::speed::high, iris::usb::speed::high};
    iris::usb::composite::configuration_builder builder{};
    iris::usb::composite::composite_provider provider{};
    device_stack_type stack{bus.device(), provider};
    iris::uvc::uvc_device camera;
    iris::pal::mock::manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    iris::uvc::uvc_host uvc{host};
    frame_sink sink{uvc};
    sent_counter device_events{};
    std::array<uint8_t, k_host_buffer_bytes> host_buffer{};
    std::vector<iris::uvc::uvc_host::phase> phases{};
};

class uvc_streaming : public uvc_sim_base
{
};

class uvc_implicit_boundary : public uvc_sim_base
{
};

} // namespace

// ── end-to-end streaming ─────────────────────────────────────

// USB-UVC-001..003, USB-HOST-001: enumerate, negotiate, stream two frames, drop ERR and
// overflow frames, recover on the next FID, and stop on alternate setting zero.
TEST_P(uvc_streaming, negotiates_streams_recovers_and_stops)
{
    using phase = iris::uvc::uvc_host::phase;
    const stream_profile profile = GetParam();
    ASSERT_TRUE(enumerate_and_start());

    // Discovery from the configuration descriptor.
    EXPECT_EQ(uvc.version(), profile.version);
    EXPECT_EQ(uvc.bcd_uvc(), bcd_for(profile.version));
    EXPECT_EQ(uvc.vc_interface(), k_vc_interface);
    EXPECT_EQ(uvc.vs_interface(), k_vs_interface);
    EXPECT_EQ(uvc.vs_endpoint(), k_video_in);
    ASSERT_EQ(uvc.formats().size(), 1U);
    EXPECT_EQ(uvc.formats()[0].subtype,
              static_cast<uint8_t>(iris::uvc::vs_subtype::format_uncompressed));
    EXPECT_EQ(uvc.formats()[0].guid, k_guid_yuy2);
    EXPECT_EQ(uvc.formats()[0].bits_per_pixel, 16U);
    ASSERT_EQ(uvc.frames().size(), 1U);
    EXPECT_EQ(uvc.frames()[0].width, 320U);
    EXPECT_EQ(uvc.frames()[0].height, 240U);
    EXPECT_EQ(uvc.frames()[0].interval_count, 1U);
    EXPECT_EQ(uvc.frames()[0].intervals[0], k_interval_30fps);
    ASSERT_EQ(uvc.alt_settings().size(), 1U);
    EXPECT_EQ(uvc.alt_settings()[0].alternate_setting, 1U);
    EXPECT_EQ(uvc.alt_settings()[0].max_packet_size, k_iso_mps);
    EXPECT_EQ(uvc.alt_settings()[0].transactions_per_microframe, 1U);

    // SET_CUR(PROBE) -> GET_CUR(PROBE) -> SET_CUR(COMMIT) -> SET_INTERFACE(vs, 1).
    std::vector<phase> order{};
    for (const phase p : phases)
    {
        if (order.empty() || order.back() != p)
        {
            order.push_back(p);
        }
    }
    const std::vector<phase> expected{phase::probe_get, phase::commit_set, phase::select_alt,
                                      phase::streaming};
    ASSERT_GE(order.size(), expected.size());
    EXPECT_TRUE(std::equal(expected.begin(), expected.end(), order.end() - 4));
    EXPECT_TRUE(camera.negotiator().committed());
    EXPECT_EQ(camera.negotiator().commit().version, profile.version);
    EXPECT_EQ(camera.negotiator().commit().b_format_index, 1U);
    EXPECT_EQ(camera.negotiator().commit().b_frame_index, 1U);
    EXPECT_EQ(camera.negotiator().commit().dw_frame_interval, k_interval_30fps);
    EXPECT_EQ(uvc.negotiated().dw_max_payload_transfer_size, 1024U);
    EXPECT_EQ(uvc.negotiated().dw_max_video_frame_size, 320U * 240U * 2U);
    EXPECT_EQ(uvc.selected_alt(), 1U);
    ASSERT_TRUE(stack.alternate_setting(k_vs_interface).has_value());
    EXPECT_EQ(stack.alternate_setting(k_vs_interface).value(), 1U);

    // Two consecutive 2,500-byte frames: 3 payloads each (1012 + 1012 + 476 behind 12-byte
    // headers), FID 0 then 1, EOF on the last payload, PTS identical across a frame.
    const std::vector<uint8_t> frame_a = make_frame(2500U, 0x11U);
    const std::vector<uint8_t> frame_b = make_frame(2500U, 0x5AU);
    EXPECT_FALSE(camera.fid());
    ASSERT_TRUE(send_frame(frame_a, 1000U));
    EXPECT_EQ(camera.packets_sent(), 3U);
    EXPECT_TRUE(camera.fid());
    ASSERT_TRUE(send_frame(frame_b, 2000U));
    EXPECT_EQ(camera.packets_sent(), 6U);
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 2U; }));
    ASSERT_EQ(sink.frames.size(), 2U);
    EXPECT_EQ(sink.frames[0], frame_a);
    EXPECT_EQ(sink.frames[1], frame_b);
    EXPECT_EQ(sink.metas[0].pts, 1000U);
    EXPECT_EQ(sink.metas[1].pts, 2000U);
    EXPECT_TRUE(sink.metas[0].has_pts);
    EXPECT_FALSE(sink.metas[0].fid);
    EXPECT_TRUE(sink.metas[1].fid);
    EXPECT_TRUE(sink.metas[0].eof);
    EXPECT_TRUE(sink.metas[1].eof);
    EXPECT_EQ(uvc.last_frame_size(), 2500U);
    EXPECT_EQ(uvc.last_pts(), 2000U);
    EXPECT_EQ(device_events.sent, (std::vector<uint32_t>{2500U, 2500U}));

    // ERR=1 on every payload of frame C: dropped, frame D (next FID) recovers.
    camera.flag_stream_error();
    ASSERT_TRUE(send_frame(make_frame(2500U, 0x22U), 3000U));
    const std::vector<uint8_t> frame_d = make_frame(2400U, 0x33U);
    ASSERT_TRUE(send_frame(frame_d, 4000U));
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 3U; }));
    EXPECT_EQ(uvc.error_frames(), 1U);
    EXPECT_EQ(sink.frames.back(), frame_d);
    EXPECT_EQ(sink.metas.back().pts, 4000U);

    // Frame E exceeds the 4 KiB host buffer: dropped without writing past it; F recovers.
    host_buffer.fill(0U);
    ASSERT_TRUE(send_frame(make_frame(5000U, 0x44U), 5000U));
    const std::vector<uint8_t> frame_f = make_frame(2500U, 0x55U);
    ASSERT_TRUE(send_frame(frame_f, 6000U));
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 4U; }));
    EXPECT_EQ(uvc.overflow_frames(), 1U);
    EXPECT_EQ(sink.frames.back(), frame_f);
    EXPECT_EQ(sink.metas.back().pts, 6000U);
    EXPECT_EQ(uvc.last_error(), error::ok);

    // stop_stream: cancel the isochronous IN request and select alternate setting zero.
    ASSERT_EQ(uvc.stop_stream(), error::ok);
    EXPECT_EQ(uvc.state(), phase::stopping);
    ASSERT_TRUE(pump_until([this] { return uvc.state() == phase::idle && !camera.streaming(); }));
    ASSERT_TRUE(stack.alternate_setting(k_vs_interface).has_value());
    EXPECT_EQ(stack.alternate_setting(k_vs_interface).value(), 0U);
    EXPECT_EQ(uvc.selected_alt(), 0U);
    EXPECT_EQ(uvc.last_error(), error::ok);
    EXPECT_EQ(camera.submit_frame(frame_a, 1U, 1U, 1U), error::invalid_state);
    EXPECT_EQ(uvc.stop_stream(), error::invalid_state);
    EXPECT_EQ(device_events.aborted, 0U);

    // The stream can be reopened after a clean stop.
    phases.clear();
    ASSERT_EQ(uvc.start_stream(1U, 1U, k_interval_30fps, host_buffer), error::ok);
    ASSERT_TRUE(pump_until([this] { return uvc.streaming() && camera.streaming(); }));
    ASSERT_TRUE(send_frame(frame_a, 7000U));
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 5U; }));
    EXPECT_EQ(sink.frames.back(), frame_a);
    EXPECT_FALSE(sink.metas.back().fid);
}

INSTANTIATE_TEST_SUITE_P(uvc_profiles, uvc_streaming,
                         ::testing::Values(stream_profile{uvc_version::v1_1, true},
                                           stream_profile{uvc_version::v1_5, true}),
                         [](const ::testing::TestParamInfo<stream_profile>& param_info)
                         {
                             return param_info.param.version == uvc_version::v1_1 ? "uvc11"
                                                                                  : "uvc15";
                         });

// USB-UVC-003: §2.4.3.3 D1 is optional; a FID toggle alone closes the previous frame.
TEST_P(uvc_implicit_boundary, fid_toggle_without_eof_delivers_previous_frame)
{
    ASSERT_TRUE(enumerate_and_start());
    const std::vector<uint8_t> frame_a = make_frame(2500U, 0x61U);
    const std::vector<uint8_t> frame_b = make_frame(1800U, 0x62U);
    ASSERT_TRUE(send_frame(frame_a, 100U));
    for (size_t i = 0U; i < 8U; ++i)
    {
        ASSERT_TRUE(pump_once());
    }
    EXPECT_EQ(uvc.frames_received(), 0U);
    ASSERT_TRUE(send_frame(frame_b, 200U));
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 1U; }));
    ASSERT_EQ(sink.frames.size(), 1U);
    EXPECT_EQ(sink.frames[0], frame_a);
    EXPECT_FALSE(sink.metas[0].eof);
    EXPECT_FALSE(sink.metas[0].fid);
    EXPECT_EQ(sink.metas[0].pts, 100U);
    ASSERT_TRUE(send_frame(frame_a, 300U));
    ASSERT_TRUE(pump_until([this] { return uvc.frames_received() == 2U; }));
    EXPECT_EQ(sink.frames[1], frame_b);
    EXPECT_TRUE(sink.metas[1].fid);
}

INSTANTIATE_TEST_SUITE_P(uvc_no_eof, uvc_implicit_boundary,
                         ::testing::Values(stream_profile{uvc_version::v1_5, false}));

// ── device adapter units ─────────────────────────────────────

namespace
{

using mock_dcd = iris::pal::mock::mock_device_controller<64U, 32U>;

[[nodiscard]] iris::usb::setup_packet vs_request(const uint8_t request, const uint8_t selector,
                                                 const uint16_t length)
{
    const uint8_t type = (request & 0x80U) != 0U ? uint8_t{0xA1U} : uint8_t{0x21U};
    return iris::usb::setup_packet{type, request, static_cast<uint16_t>(selector << 8U),
                                   k_vs_interface, length};
}

[[nodiscard]] iris::usb::setup_packet error_code_request(const uint8_t request)
{
    return iris::usb::setup_packet{
        0xA1U, request, static_cast<uint16_t>(iris::uvc::k_vc_request_error_code_control << 8U),
        k_vc_interface, 1U};
}

} // namespace

// USB-UVC-002: VC_REQUEST_ERROR_CODE_CONTROL reports and then clears the last error (§4.2.1.2).
TEST(uvc_device_requests, error_code_control_tracks_vs_and_vc_failures)
{
    for (const uvc_version version : {uvc_version::v1_1, uvc_version::v1_5})
    {
        mock_dcd dcd{};
        iris::uvc::uvc_device_config config{};
        config.version = version;
        iris::uvc::uvc_device camera{dcd, config};
        const uint16_t size = static_cast<uint16_t>(static_cast<size_t>(version));
        std::array<uint8_t, 64U> data{};

        // Wrong wLength for the selected Probe/Commit layout -> Invalid Request (0x07).
        const uint16_t wrong = version == uvc_version::v1_1 ? uint16_t{48U} : uint16_t{34U};
        EXPECT_FALSE(
            camera
                .handle_request(
                    vs_request(iris::uvc::k_get_cur, iris::uvc::k_vs_probe_control, wrong), data)
                .has_value());
        result<size_t> code = camera.handle_request(error_code_request(iris::uvc::k_get_cur), data);
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(code.value(), 1U);
        EXPECT_EQ(data[0], 0x07U);
        code = camera.handle_request(error_code_request(iris::uvc::k_get_cur), data);
        ASSERT_TRUE(code.has_value());
        EXPECT_EQ(data[0], 0x00U);

        // Unknown VS selector -> Invalid Control (0x06).
        EXPECT_FALSE(
            camera.handle_request(vs_request(iris::uvc::k_get_cur, 0x09U, size), data).has_value());
        ASSERT_TRUE(camera.handle_request(error_code_request(iris::uvc::k_get_cur), data));
        EXPECT_EQ(data[0], 0x06U);

        // Unsupported VC control and request.
        iris::usb::setup_packet bad = error_code_request(iris::uvc::k_get_cur);
        bad.w_value = 0x0100U;
        EXPECT_EQ(camera.handle_request(bad, data).err(), error::stall);
        EXPECT_EQ(camera.request_error_code(), 0x06U);
        EXPECT_EQ(camera.handle_request(error_code_request(iris::uvc::k_get_min), data).err(),
                  error::stall);
        EXPECT_EQ(camera.request_error_code(), 0x07U);
        ASSERT_TRUE(camera.handle_request(error_code_request(iris::uvc::k_get_info), data));
        EXPECT_EQ(data[0], 0x01U);
        EXPECT_EQ(camera.request_error_code(), 0x00U);

        // Probe GET_CUR succeeds with the version's wire size.
        const result<size_t> probe = camera.handle_request(
            vs_request(iris::uvc::k_get_cur, iris::uvc::k_vs_probe_control, size), data);
        ASSERT_TRUE(probe.has_value());
        EXPECT_EQ(probe.value(), size);

        // Standard and vendor requests are not served by the camera function.
        EXPECT_EQ(camera.handle_request({0x81U, 6U, 0x2200U, 0U, 9U}, data).err(),
                  error::unsupported);
        EXPECT_EQ(camera.handle_request({0xA1U, 0x81U, 0x0100U, 5U, size}, data).err(),
                  error::unsupported);
    }
}

// USB-UVC-002 / USB-UVC-003: bandwidth requires Commit; payload layout from the packetizer.
TEST(uvc_device_packetizer, requires_commit_and_splits_with_consistent_headers)
{
    mock_dcd dcd{};
    ASSERT_EQ(dcd.init(), error::ok);
    ASSERT_EQ(dcd.open_endpoint(k_video_endpoints[0]), error::ok);
    iris::uvc::uvc_device_config config{};
    config.max_payload_bytes = 512U;
    iris::uvc::uvc_device camera{dcd, config};
    const auto complete = [&dcd, &camera](const iris::pal::transfer_status status)
    {
        ASSERT_TRUE(dcd.has_pending(k_video_in));
        ASSERT_EQ(dcd.complete_transfer(k_video_in, 0U, status), error::ok);
        iris::pal::dcd_event event{};
        ASSERT_TRUE(dcd.poll_event(event));
        camera.on_transfer_complete(event);
    };
    std::array<uint8_t, 64U> data{};
    EXPECT_EQ(camera.on_interface_changed(k_vs_interface, 1U), error::invalid_state);
    EXPECT_FALSE(camera.streaming());
    EXPECT_EQ(camera.submit_frame(data, 0U, 0U, 0U), error::invalid_state);

    // Probe (GET_CUR copy echoed by SET_CUR), then Commit the negotiated block.
    const uint16_t size = 48U;
    ASSERT_TRUE(camera.handle_request(
        vs_request(iris::uvc::k_get_cur, iris::uvc::k_vs_probe_control, size), data));
    ASSERT_TRUE(
        camera.handle_request(vs_request(iris::uvc::k_set_cur, iris::uvc::k_vs_probe_control, size),
                              std::span<uint8_t>{data}.first(size)));
    ASSERT_TRUE(camera.handle_request(
        vs_request(iris::uvc::k_get_cur, iris::uvc::k_vs_probe_control, size), data));
    ASSERT_TRUE(camera.handle_request(
        vs_request(iris::uvc::k_set_cur, iris::uvc::k_vs_commit_control, size),
        std::span<uint8_t>{data}.first(size)));
    ASSERT_TRUE(camera.negotiator().committed());
    EXPECT_EQ(camera.on_interface_changed(k_vc_interface, 1U), error::ok);
    EXPECT_FALSE(camera.streaming());
    ASSERT_EQ(camera.on_interface_changed(k_vs_interface, 1U), error::ok);
    ASSERT_TRUE(camera.streaming());
    EXPECT_FALSE(camera.next_payload_packet().has_value());

    const std::vector<uint8_t> frame = make_frame(1200U, 0x7EU);
    EXPECT_EQ(camera.submit_frame({}, 0U, 0U, 0U), error::invalid_argument);
    EXPECT_EQ(camera.submit_frame(frame, 0U, 0U, 0x800U), error::invalid_argument);
    ASSERT_EQ(camera.submit_frame(frame, 0xA1B2C3D4U, 0x01020304U, 0x123U), error::ok);
    EXPECT_EQ(camera.submit_frame(frame, 0U, 0U, 0U), error::busy);
    EXPECT_FALSE(camera.frame_complete());

    // 1200 bytes at 500 per payload (512 - 12-byte header): 500 + 500 + 200.
    std::vector<uint8_t> rebuilt{};
    for (size_t packet = 0U; packet < 3U; ++packet)
    {
        ASSERT_TRUE(dcd.last_call().has_value());
        const std::span<uint8_t> bytes = dcd.last_call().value().buffer;
        const result<iris::uvc::payload_header> header = iris::uvc::payload_header::decode(bytes);
        ASSERT_TRUE(header.has_value());
        EXPECT_EQ(header.value().header_length(), 12U);
        EXPECT_FALSE(header.value().fid());
        EXPECT_FALSE(header.value().error());
        EXPECT_TRUE(header.value().has_pts());
        EXPECT_TRUE(header.value().has_scr());
        EXPECT_EQ(header.value().dw_presentation_time, 0xA1B2C3D4U);
        EXPECT_EQ(header.value().scr_source_time_clock, 0x01020304U);
        EXPECT_EQ(header.value().scr_sof_counter, 0x123U);
        EXPECT_EQ(header.value().eof(), packet == 2U);
        EXPECT_EQ(bytes.size(), packet == 2U ? 212U : 512U);
        rebuilt.insert(rebuilt.end(), bytes.begin() + 12, bytes.end());
        complete(iris::pal::transfer_status::completed);
    }
    EXPECT_EQ(rebuilt, frame);
    EXPECT_TRUE(camera.frame_complete());
    EXPECT_TRUE(camera.fid());
    EXPECT_EQ(camera.frames_sent(), 1U);
    EXPECT_EQ(camera.packets_sent(), 3U);

    // A failed payload aborts the frame and still toggles FID for host resynchronisation.
    sent_counter events{};
    camera.set_listener(&events);
    ASSERT_EQ(camera.submit_frame(frame, 1U, 1U, 1U), error::ok);
    complete(iris::pal::transfer_status::failed);
    EXPECT_TRUE(camera.frame_complete());
    EXPECT_FALSE(camera.fid());
    EXPECT_EQ(events.aborted, 1U);

    // ERR (D6) marks the remaining payloads of the frame.
    camera.flag_stream_error();
    ASSERT_EQ(camera.submit_frame(frame, 1U, 1U, 1U), error::ok);
    ASSERT_TRUE(dcd.last_call().has_value());
    const result<iris::uvc::payload_header> flagged =
        iris::uvc::payload_header::decode(dcd.last_call().value().buffer);
    ASSERT_TRUE(flagged.has_value());
    EXPECT_TRUE(flagged.value().error());

    // Alternate setting zero stops streaming; the cancelled payload aborts the frame.
    ASSERT_EQ(camera.on_interface_changed(k_vs_interface, 0U), error::ok);
    EXPECT_FALSE(camera.streaming());
    complete(iris::pal::transfer_status::cancelled);
    EXPECT_TRUE(camera.frame_complete());
    EXPECT_EQ(events.aborted, 2U);
    EXPECT_FALSE(dcd.has_pending(k_video_in));
}

// ── host driver discovery units ──────────────────────────────

namespace
{

[[nodiscard]] iris::host::interface_binding vc_binding(const std::span<const uint8_t> config)
{
    iris::host::interface_binding binding{};
    binding.device_address = 1U;
    binding.configuration_value = 1U;
    binding.interface_number = k_vc_interface;
    binding.interface_class = iris::uvc::k_cc_video;
    binding.interface_sub_class = iris::uvc::k_sc_videocontrol;
    binding.bus_speed = iris::usb::speed::high;
    binding.root_port = 1U;
    binding.ep0_mps = 64U;
    binding.config_descriptor = config;
    return binding;
}

} // namespace

// USB-UVC-001: bcdUVC selects the Probe/Commit layout; unknown versions and broken trees fail.
TEST(uvc_host_discovery, rejects_unknown_versions_and_malformed_trees)
{
    bus_type bus{iris::usb::speed::high, iris::usb::speed::high};
    iris::pal::mock::manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    iris::uvc::uvc_host uvc{host};
    std::array<uint8_t, 16U> buffer{};

    EXPECT_EQ(uvc.start_stream(1U, 1U, k_interval_30fps, buffer), error::invalid_state);
    EXPECT_EQ(uvc.stop_stream(), error::invalid_state);

    const std::vector<uint8_t> uvc10 = make_video_function(0x0100U);
    EXPECT_EQ(uvc.on_bound(vc_binding(uvc10)), error::unsupported);
    EXPECT_EQ(uvc.state(), iris::uvc::uvc_host::phase::unbound);

    std::vector<uint8_t> truncated = make_video_function(0x0150U);
    truncated[truncated.size() - 7U] = 0x40U; // Endpoint bLength beyond the buffer.
    EXPECT_EQ(uvc.on_bound(vc_binding(truncated)), error::malformed);

    std::vector<uint8_t> no_iso = make_video_function(0x0110U);
    no_iso.resize(no_iso.size() - 16U); // Drop the alt 1 interface and endpoint.
    EXPECT_EQ(uvc.on_bound(vc_binding(no_iso)), error::unsupported);

    iris::host::interface_binding hid = vc_binding(no_iso);
    hid.interface_class = 0x03U;
    EXPECT_EQ(uvc.on_bound(hid), error::unsupported);

    const std::vector<uint8_t> good = make_video_function(0x0110U);
    ASSERT_EQ(uvc.on_bound(vc_binding(good)), error::ok);
    EXPECT_EQ(uvc.version(), uvc_version::v1_1);
    EXPECT_EQ(uvc.on_bound(vc_binding(good)), error::busy);
    EXPECT_EQ(uvc.start_stream(9U, 1U, k_interval_30fps, buffer), error::not_found);
    EXPECT_EQ(uvc.start_stream(1U, 1U, k_interval_30fps, {}), error::invalid_argument);
    EXPECT_EQ(uvc.start_stream(1U, 1U, 0U, buffer), error::invalid_argument);
    uvc.on_unbound(vc_binding(good));
    EXPECT_EQ(uvc.state(), iris::uvc::uvc_host::phase::unbound);
}
