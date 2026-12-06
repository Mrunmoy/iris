// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 07_uvc_camera_stream.cpp
/// @brief Example 07: USB Video Class 1.5 Camera (uvc_device <-> uvc_host).
///
/// Demonstrates Video Interface Association (IAD), Probe/Commit negotiation,
/// and isochronous video frame packetization (FID/EOF/PTS/SCR) + host reassembly.

#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/uvc_device.hpp"
#include "iris/class/uvc/uvc_host.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/descriptors.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;

constexpr iris::usb::endpoint_address k_video_in{0x81U};
constexpr uint16_t k_iso_mps = 1024U;
constexpr uint32_t k_interval_30fps = 333333U;
constexpr std::array<uint8_t, 16U> k_guid_yuy2{0x59U, 0x55U, 0x59U, 0x32U, 0x00U, 0x00U,
                                               0x10U, 0x00U, 0x80U, 0x00U, 0x00U, 0xAAU,
                                               0x00U, 0x38U, 0x9BU, 0x71U};
constexpr std::array<iris::pal::dcd_endpoint_config, 1U> k_video_eps{iris::pal::dcd_endpoint_config{
    k_video_in, iris::usb::transfer_type::isochronous, k_iso_mps, 1U, 1U}};

struct static_desc_buf
{
    std::array<uint8_t, 256U> bytes{};
    size_t len{0U};

    template <typename Desc>
    [[nodiscard]] bool append(const Desc& d, size_t n) noexcept
    {
        if (n > bytes.size() - len)
        {
            return false;
        }
        if (d.encode(std::span<uint8_t>{bytes}.subspan(len, n)) != error::ok)
        {
            return false;
        }
        len += n;
        return true;
    }

    [[nodiscard]] bool append_if(uint8_t num, uint8_t alt, uint8_t eps, uint8_t sub,
                                 uint8_t proto) noexcept
    {
        iris::usb::interface_descriptor d{};
        d.b_interface_number = num;
        d.b_alternate_setting = alt;
        d.b_num_endpoints = eps;
        d.b_interface_class = iris::uvc::k_cc_video;
        d.b_interface_sub_class = sub;
        d.b_interface_protocol = proto;
        return append(d, iris::usb::interface_descriptor::k_size);
    }
};

class frame_receiver final : public iris::uvc::uvc_frame_listener
{
public:
    explicit frame_receiver(iris::uvc::uvc_host& host) noexcept
        : m_host(host)
    {
    }

    void on_frame(std::span<const uint8_t> frame,
                  const iris::uvc::uvc_frame_meta& meta) noexcept override
    {
        if (frame.size() <= m_last.size())
        {
            std::copy(frame.begin(), frame.end(), m_last.begin());
            m_last_len = frame.size();
            m_last_pts = meta.pts;
            ++m_count;
        }
        m_host.release_frame();
    }

    [[nodiscard]] uint32_t count() const noexcept
    {
        return m_count;
    }
    [[nodiscard]] uint32_t last_pts() const noexcept
    {
        return m_last_pts;
    }
    [[nodiscard]] std::span<const uint8_t> last_frame() const noexcept
    {
        return std::span<const uint8_t>{m_last}.first(m_last_len);
    }

private:
    iris::uvc::uvc_host& m_host;
    std::array<uint8_t, 2048U> m_last{};
    size_t m_last_len{0U};
    uint32_t m_last_pts{0U};
    uint32_t m_count{0U};
};

} // namespace

int main()
{
    using namespace iris::uvc;

    static_desc_buf body{};
    vc_header_descriptor hdr{};
    hdr.bcd_uvc = 0x0150U;
    hdr.w_total_length = static_cast<uint16_t>(
        vc_header_descriptor::k_size + camera_terminal_descriptor::k_size +
        processing_unit_descriptor::k_size + output_terminal_descriptor::k_size);
    hdr.ba_interface_nr = 1U;

    vs_input_header_descriptor in_hdr{};
    in_hdr.b_num_formats = 1U;
    in_hdr.w_total_length =
        static_cast<uint16_t>(in_hdr.wire_size() + format_uncompressed_descriptor::k_size +
                              frame_uncompressed_descriptor::k_size);
    in_hdr.b_endpoint_address = k_video_in.raw();
    in_hdr.b_terminal_link = 3U;

    format_uncompressed_descriptor fmt{};
    fmt.guid_format = k_guid_yuy2;

    frame_uncompressed_descriptor frm{};
    frm.w_width = 320U;
    frm.w_height = 240U;
    frm.dw_min_bit_rate = 320U * 240U * 16U * 15U;
    frm.dw_max_bit_rate = 320U * 240U * 16U * 30U;
    frm.dw_max_video_frame_buffer_size = 320U * 240U * 2U;
    frm.dw_default_frame_interval = k_interval_30fps;
    frm.dw_frame_interval = k_interval_30fps;

    iris::usb::endpoint_descriptor ep_desc{};
    ep_desc.b_endpoint_address = k_video_in.raw();
    ep_desc.bm_attributes = 0x05U;
    ep_desc.w_max_packet_size = k_iso_mps;
    ep_desc.b_interval = 1U;

    if (!body.append_if(0U, 0U, 0U, k_sc_videocontrol, k_pc_protocol_15) ||
        !body.append(hdr, vc_header_descriptor::k_size) ||
        !body.append(camera_terminal_descriptor{}, camera_terminal_descriptor::k_size) ||
        !body.append(processing_unit_descriptor{}, processing_unit_descriptor::k_size) ||
        !body.append(output_terminal_descriptor{}, output_terminal_descriptor::k_size) ||
        !body.append_if(1U, 0U, 0U, k_sc_videostreaming, k_pc_protocol_15) ||
        !body.append(in_hdr, in_hdr.wire_size()) ||
        !body.append(fmt, format_uncompressed_descriptor::k_size) ||
        !body.append(frm, frame_uncompressed_descriptor::k_size) ||
        !body.append_if(1U, 1U, 1U, k_sc_videostreaming, k_pc_protocol_15) ||
        !body.append(ep_desc, iris::usb::endpoint_descriptor::k_size))
    {
        return 1;
    }

    iris::usb::composite::configuration_builder builder{};
    const iris::usb::interface_association_descriptor iad{
        0U, 2U, k_cc_video, k_sc_video_interface_collection, 0U, 0U};
    if (builder.add_associated_function(
            iad, std::span<const uint8_t>{body.bytes}.first(body.len)) != error::ok ||
        builder.bind_endpoints({1U, 1U, k_video_eps}) != error::ok ||
        !builder.finish(1U, 0U, 0x80U, 250U).has_value())
    {
        return 1;
    }

    iris::usb::device_descriptor dev_desc{};
    dev_desc.bcd_usb = 0x0200U;
    dev_desc.b_max_packet_size0 = 64U;
    dev_desc.id_vendor = 0x1209U;
    dev_desc.id_product = 0x4911U;
    iris::usb::composite::composite_provider provider{};
    if (provider.load(dev_desc, builder) != error::ok)
    {
        return 1;
    }

    iris::pal::sim::sim_bus<8U, 8U, 64U> bus{iris::usb::speed::high, iris::usb::speed::high};
    iris::pal::mock::manual_clock clock{};
    iris::device::device_stack<4U, 4U, 512U> dev_stack{bus.device(), provider};
    uvc_device_config cfg{0U, 1U, k_video_in, k_iso_mps, uvc_version::v1_5, true, true, true};
    uvc_device camera{bus.device(), cfg};

    iris::host::host_stack<4U> host_stack{bus.host(), clock};
    uvc_host uvc{host_stack};
    frame_receiver receiver{uvc};
    uvc.set_frame_listener(&receiver);

    if (dev_stack.register_interface_handler(0U, camera) != error::ok ||
        dev_stack.register_interface_handler(1U, camera) != error::ok ||
        host_stack.register_class_driver(k_cc_video, k_sc_videocontrol, 0xFFU, uvc) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    auto pump_until = [&](auto pred, size_t max_rounds = 400U) -> bool
    {
        for (size_t i = 0U; i < max_rounds; ++i)
        {
            if (pred())
            {
                return true;
            }
            clock.advance_us(10'000U);
            if (host_stack.poll() != error::ok || (bus.step() != error::ok) ||
                dev_stack.poll() != error::ok || host_stack.poll() != error::ok)
            {
                return false;
            }
        }
        return pred();
    };

    std::array<uint8_t, 4096U> host_frame_buf{};
    if (!pump_until([&] { return uvc.state() == uvc_host::phase::idle; }) ||
        uvc.start_stream(1U, 1U, k_interval_30fps, host_frame_buf) != error::ok ||
        !pump_until([&] { return uvc.streaming() && camera.streaming(); }))
    {
        return 1;
    }

    std::array<uint8_t, 1500U> frame{};
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        frame[i] = static_cast<uint8_t>((i * 11U + 3U) & 0xFFU);
    }

    if (camera.submit_frame(frame, 90000U, 120000U, 42U) != error::ok ||
        !pump_until([&] { return receiver.count() == 1U; }) ||
        !std::equal(frame.begin(), frame.end(), receiver.last_frame().begin()))
    {
        return 1;
    }

    std::printf("[07_uvc_camera] UVC 1.5 frame (%zu B, PTS=%u) streamed & verified!\n",
                receiver.last_frame().size(), static_cast<unsigned>(receiver.last_pts()));
    return 0;
}
