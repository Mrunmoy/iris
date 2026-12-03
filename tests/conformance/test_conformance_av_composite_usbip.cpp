// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_conformance_av_composite_usbip.cpp
/// @brief End-to-end conformance for UAC/MIDI, UVC, composite IAD, USB/IP, and the USB 3.2 /
///        xHCI forward-compat seams.
/// @note Requirement IDs come from docs/SPEC_TRACEABILITY.md (hyphens become underscores in
///       test names). Spec IDs come from docs/SPEC_MANIFEST.md; documents live in references/.

#include "iris/class/uac/descriptors.hpp"
#include "iris/class/uac/midi.hpp"
#include "iris/class/uac/uac.hpp"
#include "iris/class/uvc/descriptors.hpp"
#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_stream.hpp"
#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/drivers/xhci/xhci_seams.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usb/types.hpp"
#include "iris/usb/usb3_seams.hpp"
#include "iris/usbip/usbip_codec.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::usb::endpoint_address;
using iris::usb::setup_packet;

// ── file-local ───────────────────────────────────────────────

// USB-2.0 Table 9-4 standard request codes and Table 9-5 descriptor types.
constexpr uint8_t k_get_status = 0x00U;
constexpr uint8_t k_set_address = 0x05U;
constexpr uint8_t k_get_descriptor = 0x06U;
constexpr uint8_t k_get_configuration = 0x08U;
constexpr uint8_t k_set_configuration = 0x09U;
constexpr uint8_t k_get_interface = 0x0AU;
constexpr uint8_t k_set_interface = 0x0BU;
constexpr uint16_t k_langid_en_us = 0x0409U;

constexpr endpoint_address k_ep0_out{0x00U};
constexpr endpoint_address k_ep0_in{0x80U};
constexpr endpoint_address k_ep1_out{0x01U}; // UAC isochronous OUT (alt 1).
constexpr endpoint_address k_ep2_in{0x82U};  // Vendor bulk IN.

using test_dcd = iris::pal::mock::mock_device_controller<512U, 32U>;
using test_stack = iris::device::device_stack<8U, 8U, 256U>;

[[nodiscard]] constexpr uint16_t descriptor_value(const uint8_t type, const uint8_t index) noexcept
{
    return static_cast<uint16_t>((type << 8U) | index);
}

/// Drives complete control transfers (SETUP, Data, Status) through the mock DCD into a real
/// device_stack, as a host controller would. USB-2.0 §8.5.3, §5.5.
class ep0_host
{
public:
    ep0_host(test_dcd& dcd, iris::device::device_stack_core& stack) noexcept
        : m_dcd(dcd)
        , m_stack(stack)
    {
    }

    /// Perform one control transfer. Returns the Data stage byte count, or error::stall when
    /// the device answered with a protocol STALL (USB-2.0 §8.5.3.4).
    [[nodiscard]] result<size_t> transfer(const setup_packet& setup,
                                          const std::span<uint8_t> data) noexcept
    {
        if (const error e = m_dcd.inject_setup(setup); e != error::ok)
        {
            return e;
        }
        if (const error e = m_stack.poll(); e != error::ok)
        {
            return e;
        }
        if (m_dcd.is_stalled(k_ep0_in))
        {
            return error::stall;
        }
        if (setup.w_length == 0U)
        {
            return finish_status_in(0U);
        }
        if ((setup.bm_request_type & 0x80U) != 0U)
        {
            return read_data(data);
        }
        if (data.size() < setup.w_length || !m_dcd.has_pending(k_ep0_out))
        {
            return error::invalid_length;
        }
        if (const error e = m_dcd.complete_out_transfer(k_ep0_out, data.first(setup.w_length));
            e != error::ok)
        {
            return e;
        }
        if (const error e = m_stack.poll(); e != error::ok)
        {
            return e;
        }
        if (m_dcd.is_stalled(k_ep0_in))
        {
            return error::stall;
        }
        return finish_status_in(setup.w_length);
    }

    /// Convenience wrapper for a control read into a vector.
    [[nodiscard]] result<std::vector<uint8_t>> read(const setup_packet& setup)
    {
        std::vector<uint8_t> bytes(setup.w_length);
        const result<size_t> n = transfer(setup, bytes);
        if (!n)
        {
            return n.err();
        }
        bytes.resize(n.value());
        return bytes;
    }

    /// Attach, reset (full speed), and assign @p address. USB-2.0 §9.1.1, §9.4.6.
    [[nodiscard]] error enumerate_to_address(const uint8_t address) noexcept
    {
        if (const error e = m_stack.start(); e != error::ok)
        {
            return e;
        }
        if (const error e = m_dcd.inject_bus_reset(iris::usb::speed::full); e != error::ok)
        {
            return e;
        }
        if (const error e = m_stack.poll(); e != error::ok)
        {
            return e;
        }
        const result<size_t> n = transfer(setup_packet{0x00U, k_set_address, address, 0U, 0U}, {});
        return n ? error::ok : n.err();
    }

private:
    [[nodiscard]] result<size_t> finish_status_in(const size_t count) noexcept
    {
        if (!m_dcd.has_pending(k_ep0_in) || !m_dcd.pending_buffer(k_ep0_in).empty())
        {
            return error::invalid_state;
        }
        if (const error e = m_dcd.complete_transfer(k_ep0_in, 0U); e != error::ok)
        {
            return e;
        }
        if (const error e = m_stack.poll(); e != error::ok)
        {
            return e;
        }
        return count;
    }

    [[nodiscard]] result<size_t> read_data(const std::span<uint8_t> data) noexcept
    {
        size_t total = 0U;
        // Bounded: data stage plus an optional terminating ZLP (USB-2.0 §5.5.3).
        for (size_t guard = 0U; guard < 4U && m_dcd.has_pending(k_ep0_in); ++guard)
        {
            const std::span<uint8_t> sent = m_dcd.pending_buffer(k_ep0_in);
            if (total + sent.size() > data.size())
            {
                return error::overflow;
            }
            std::copy(sent.begin(), sent.end(), data.begin() + static_cast<std::ptrdiff_t>(total));
            total += sent.size();
            if (const error e =
                    m_dcd.complete_transfer(k_ep0_in, static_cast<uint32_t>(sent.size()));
                e != error::ok)
            {
                return e;
            }
            if (const error e = m_stack.poll(); e != error::ok)
            {
                return e;
            }
        }
        if (!m_dcd.has_pending(k_ep0_out))
        {
            return error::invalid_state;
        }
        if (const error e = m_dcd.complete_out_transfer(k_ep0_out, {}); e != error::ok)
        {
            return e;
        }
        if (const error e = m_stack.poll(); e != error::ok)
        {
            return e;
        }
        return total;
    }

    test_dcd& m_dcd;
    iris::device::device_stack_core& m_stack;
};

template <size_t N>
void append(std::vector<uint8_t>& out, const std::array<uint8_t, N>& bytes)
{
    out.insert(out.end(), bytes.begin(), bytes.end());
}

[[nodiscard]] std::array<uint8_t, iris::usb::interface_descriptor::k_size>
make_interface(const uint8_t number, const uint8_t alternate, const uint8_t num_endpoints,
               const uint8_t iface_class, const uint8_t sub_class, const uint8_t protocol)
{
    iris::usb::interface_descriptor iface{};
    iface.b_interface_number = number;
    iface.b_alternate_setting = alternate;
    iface.b_num_endpoints = num_endpoints;
    iface.b_interface_class = iface_class;
    iface.b_interface_sub_class = sub_class;
    iface.b_interface_protocol = protocol;
    std::array<uint8_t, iris::usb::interface_descriptor::k_size> wire{};
    EXPECT_EQ(iface.encode(wire), error::ok);
    return wire;
}

[[nodiscard]] std::array<uint8_t, iris::usb::endpoint_descriptor::k_size>
make_endpoint(const uint8_t address, const uint8_t attributes, const uint16_t max_packet,
              const uint8_t interval)
{
    iris::usb::endpoint_descriptor ep{};
    ep.b_endpoint_address = address;
    ep.bm_attributes = attributes;
    ep.w_max_packet_size = max_packet;
    ep.b_interval = interval;
    std::array<uint8_t, iris::usb::endpoint_descriptor::k_size> wire{};
    EXPECT_EQ(ep.encode(wire), error::ok);
    return wire;
}

// Endpoint layouts referenced by the composite builder; must outlive the provider.
constexpr std::array<iris::pal::dcd_endpoint_config, 1> k_audio_alt1_eps{
    iris::pal::dcd_endpoint_config{k_ep1_out, iris::usb::transfer_type::isochronous, 192U, 1U, 1U}};
constexpr std::array<iris::pal::dcd_endpoint_config, 1> k_vendor_eps{
    iris::pal::dcd_endpoint_config{k_ep2_in, iris::usb::transfer_type::bulk, 64U, 1U, 0U}};

/// Composite device: [IAD audio: IF0 AC, IF1 AS(alt0 zero-bw, alt1 iso)] +
/// [IAD video: IF2 VC, IF3 VS] + IF4 vendor bulk (no IAD). Strings 1..3.
class composite_device
{
public:
    static constexpr uint8_t k_interfaces = 5U;

    [[nodiscard]] error build()
    {
        // Audio function (UAC2 IAD: bFunctionClass AUDIO, protocol IP_VERSION_02_00).
        std::vector<uint8_t> audio{};
        append(audio,
               make_interface(0U, 0U, 0U, iris::uac::k_audio_class,
                              iris::uac::k_subclass_audiocontrol, iris::uac::k_ip_version_02_00));
        iris::uac::ac_header_descriptor_uac2 ac_header{};
        ac_header.w_total_length = iris::uac::ac_header_descriptor_uac2::k_size;
        std::array<uint8_t, iris::uac::ac_header_descriptor_uac2::k_size> ac_wire{};
        if (const error e = ac_header.encode(ac_wire); e != error::ok)
        {
            return e;
        }
        append(audio, ac_wire);
        append(audio,
               make_interface(1U, 0U, 0U, iris::uac::k_audio_class,
                              iris::uac::k_subclass_audiostreaming, iris::uac::k_ip_version_02_00));
        append(audio,
               make_interface(1U, 1U, 1U, iris::uac::k_audio_class,
                              iris::uac::k_subclass_audiostreaming, iris::uac::k_ip_version_02_00));
        append(audio, make_endpoint(k_ep1_out.raw(), 0x05U, 192U, 1U)); // iso, async
        const iris::usb::interface_association_descriptor audio_iad{
            0U, 2U, iris::uac::k_audio_class, 0x00U, iris::uac::k_ip_version_02_00, 0U};
        if (const error e = m_builder.add_associated_function(audio_iad, audio); e != error::ok)
        {
            return e;
        }

        // Video function (UVC IAD: CC_VIDEO / SC_VIDEO_INTERFACE_COLLECTION / protocol 0).
        std::vector<uint8_t> video{};
        append(video, make_interface(2U, 0U, 0U, iris::uvc::k_cc_video,
                                     iris::uvc::k_sc_videocontrol, iris::uvc::k_pc_protocol_15));
        iris::uvc::vc_header_descriptor vc_header{};
        vc_header.w_total_length = iris::uvc::vc_header_descriptor::k_size;
        vc_header.ba_interface_nr = 3U;
        std::array<uint8_t, iris::uvc::vc_header_descriptor::k_size> vc_wire{};
        if (const error e = vc_header.encode(vc_wire); e != error::ok)
        {
            return e;
        }
        append(video, vc_wire);
        append(video, make_interface(3U, 0U, 0U, iris::uvc::k_cc_video,
                                     iris::uvc::k_sc_videostreaming, iris::uvc::k_pc_protocol_15));
        const iris::usb::interface_association_descriptor video_iad{
            2U, 2U, iris::uvc::k_cc_video, iris::uvc::k_sc_video_interface_collection, 0U, 0U};
        if (const error e = m_builder.add_associated_function(video_iad, video); e != error::ok)
        {
            return e;
        }

        // Vendor function: single interface, no IAD.
        std::vector<uint8_t> vendor{};
        append(vendor, make_interface(4U, 0U, 1U, 0xFFU, 0U, 0U));
        append(vendor, make_endpoint(k_ep2_in.raw(), 0x02U, 64U, 0U));
        if (const error e = m_builder.add_interface_group(vendor, 1U); e != error::ok)
        {
            return e;
        }

        if (const error e = m_builder.bind_endpoints(
                iris::usb::composite::endpoint_binding{1U, 1U, k_audio_alt1_eps});
            e != error::ok)
        {
            return e;
        }
        if (const error e = m_builder.bind_endpoints(
                iris::usb::composite::endpoint_binding{4U, 0U, k_vendor_eps});
            e != error::ok)
        {
            return e;
        }
        const result<std::span<const uint8_t>> config = m_builder.finish(1U, 0U, 0x80U, 50U);
        if (!config)
        {
            return config.err();
        }

        iris::usb::device_descriptor device{};
        device.bcd_usb = 0x0200U;
        device.b_max_packet_size0 = 64U;
        device.id_vendor = 0x1209U;
        device.id_product = 0x0C0DU;
        device.bcd_device = 0x0100U;
        device.i_manufacturer = 1U;
        device.i_product = 2U;
        device.i_serial_number = 3U;
        device.b_num_configurations = 1U;
        if (const error e = m_provider.load(device, m_builder); e != error::ok)
        {
            return e;
        }
        if (const error e = m_provider.set_string_zero(k_string_zero); e != error::ok)
        {
            return e;
        }
        if (const error e = m_provider.set_string(1U, k_string_1); e != error::ok)
        {
            return e;
        }
        if (const error e = m_provider.set_string(2U, k_string_2); e != error::ok)
        {
            return e;
        }
        return m_provider.set_string(3U, k_string_3);
    }

    [[nodiscard]] const iris::usb::composite::configuration_builder& builder() const noexcept
    {
        return m_builder;
    }

    [[nodiscard]] const iris::usb::composite::composite_provider& provider() const noexcept
    {
        return m_provider;
    }

    static constexpr std::array<uint8_t, 4> k_string_zero{4U, 3U, 0x09U, 0x04U};
    static constexpr std::array<uint8_t, 6> k_string_1{6U, 3U, 'I', 0U, 'r', 0U};
    static constexpr std::array<uint8_t, 6> k_string_2{6U, 3U, 'A', 0U, 'V', 0U};
    static constexpr std::array<uint8_t, 6> k_string_3{6U, 3U, '4', 0U, '2', 0U};

private:
    iris::usb::composite::configuration_builder m_builder{};
    iris::usb::composite::composite_provider m_provider{};
};

/// USB/IP executor that forwards EP0 URBs into a real device_stack (LINUX-USBIP
/// USBIP_CMD_SUBMIT carries the 8-byte SETUP for control endpoints).
class device_stack_executor final : public iris::usbip::urb_executor
{
public:
    explicit device_stack_executor(ep0_host& host) noexcept
        : m_host(host)
    {
    }

    [[nodiscard]] result<size_t> execute(const iris::usbip::submit_header& cmd,
                                         const std::span<uint8_t> data) noexcept override
    {
        ++calls;
        if (cmd.basic.ep != 0U)
        {
            return error::unsupported;
        }
        const result<setup_packet> setup = iris::usb::decode_setup(cmd.setup);
        if (!setup)
        {
            return setup.err();
        }
        return m_host.transfer(setup.value(), data);
    }

    size_t calls{0U};

private:
    ep0_host& m_host;
};

void set_cstr(std::span<char> dest, const char* text) noexcept
{
    std::fill(dest.begin(), dest.end(), '\0');
    for (size_t i = 0U; i + 1U < dest.size() && text[i] != '\0'; ++i)
    {
        dest[i] = text[i];
    }
}

[[nodiscard]] iris::usbip::submit_header make_control_submit(const uint32_t seqnum,
                                                             const setup_packet& setup)
{
    iris::usbip::submit_header cmd{};
    cmd.basic.command = iris::usbip::k_cmd_submit;
    cmd.basic.seqnum = seqnum;
    cmd.basic.devid = (1U << 16U) | 2U; // busnum 1, devnum 2.
    cmd.basic.direction =
        (setup.bm_request_type & 0x80U) != 0U ? iris::usbip::k_dir_in : iris::usbip::k_dir_out;
    cmd.basic.ep = 0U;
    cmd.transfer_buffer_length = setup.w_length;
    cmd.number_of_packets = iris::usbip::k_iso_packet_count_none;
    EXPECT_EQ(iris::usb::encode_setup(setup, cmd.setup), error::ok);
    return cmd;
}

} // namespace

// ═════════════════════════════════════════════════════════════
// USB-UAC-001: UAC 1.0 / 2.0 descriptors
// ═════════════════════════════════════════════════════════════

// USB-UAC-001 — USB-UAC-1.0 §4.3.2, §4.5.2; Formats 1.0 §2.2.5; USB-UAC-2.0 §4.7.2, §4.9.2;
// Formats 2.0 §2.3.1.6 (6-byte Type I Format descriptor).
TEST(ConformanceUac, USB_UAC_001_Uac1Uac2DescriptorLayouts)
{
    using namespace iris::uac;

    // UAC1 AC header: bcdADC 1.00, CS_INTERFACE/HEADER, one streaming interface.
    ac_header_descriptor_uac1 hdr1{};
    hdr1.w_total_length = 39U;
    std::array<uint8_t, ac_header_descriptor_uac1::k_size> h1{};
    ASSERT_EQ(hdr1.encode(h1), error::ok);
    EXPECT_EQ(h1[0], 9U);
    EXPECT_EQ(h1[1], k_cs_interface);
    EXPECT_EQ(h1[2], static_cast<uint8_t>(ac_subtype::header));
    EXPECT_EQ(h1[3], 0x00U);
    EXPECT_EQ(h1[4], 0x01U);
    const result<ac_header_descriptor_uac1> h1_rt = ac_header_descriptor_uac1::decode(h1);
    ASSERT_TRUE(h1_rt.has_value());
    EXPECT_EQ(h1_rt.value().w_total_length, 39U);

    // UAC1 Feature Unit with bControlSize 1 and Mute|Volume per channel.
    feature_unit_descriptor_uac1 fu{};
    std::array<uint8_t, feature_unit_descriptor_uac1::k_size> fub{};
    ASSERT_EQ(fu.encode(fub), error::ok);
    EXPECT_EQ(fub[2], static_cast<uint8_t>(ac_subtype::feature_unit));
    EXPECT_EQ(fub[5], 1U);
    EXPECT_EQ(fub[6] & 0x03U, 0x03U);
    ASSERT_TRUE(feature_unit_descriptor_uac1::decode(fub).has_value());

    // UAC1 Type I format: tSamFreq is a 3-byte little-endian field (Formats 1.0 Table 2-2).
    type_i_format_descriptor fmt1{};
    fmt1.t_sam_freq = 44100U;
    std::array<uint8_t, type_i_format_descriptor::k_size> f1{};
    ASSERT_EQ(fmt1.encode(f1), error::ok);
    EXPECT_EQ(f1[0], 11U);
    EXPECT_EQ(f1[2], static_cast<uint8_t>(as_subtype::format_type));
    EXPECT_EQ(f1[3], k_format_type_i);
    EXPECT_EQ(f1[8], 0x44U);
    EXPECT_EQ(f1[9], 0xACU);
    EXPECT_EQ(f1[10], 0x00U);
    const result<type_i_format_descriptor> f1_rt = type_i_format_descriptor::decode(f1);
    ASSERT_TRUE(f1_rt.has_value());
    EXPECT_EQ(f1_rt.value().t_sam_freq, 44100U);

    // UAC2 AC header: bcdADC 2.00.
    ac_header_descriptor_uac2 hdr2{};
    std::array<uint8_t, ac_header_descriptor_uac2::k_size> h2{};
    ASSERT_EQ(hdr2.encode(h2), error::ok);
    EXPECT_EQ(h2[0], 9U);
    EXPECT_EQ(h2[3], 0x00U);
    EXPECT_EQ(h2[4], 0x02U);
    ASSERT_TRUE(ac_header_descriptor_uac2::decode(h2).has_value());

    // UAC2 Clock Source: subtype 0x0A, 8 bytes; bClockID 0 is reserved.
    clock_source_descriptor clk{};
    std::array<uint8_t, clock_source_descriptor::k_size> cb{};
    ASSERT_EQ(clk.encode(cb), error::ok);
    EXPECT_EQ(cb[0], 8U);
    EXPECT_EQ(cb[2], static_cast<uint8_t>(ac_subtype::clock_source));
    clk.b_clock_id = 0U;
    EXPECT_EQ(clk.encode(cb), error::invalid_argument);

    // UAC2 AS General: 16 bytes.
    as_general_descriptor_uac2 as2{};
    std::array<uint8_t, as_general_descriptor_uac2::k_size> a2{};
    ASSERT_EQ(as2.encode(a2), error::ok);
    EXPECT_EQ(a2[0], 16U);
    ASSERT_TRUE(as_general_descriptor_uac2::decode(a2).has_value());

    // Formats 2.0 §2.3.1.6: Type I Format is 6 bytes (bSubslotSize 1..4,
    // bBitResolution <= 8 * bSubslotSize).
    type_i_format_descriptor_uac2 fmt2{};
    fmt2.b_subslot_size = 3U;
    fmt2.b_bit_resolution = 24U;
    std::array<uint8_t, type_i_format_descriptor_uac2::k_size> f2{};
    ASSERT_EQ(fmt2.encode(f2), error::ok);
    EXPECT_EQ(f2[0], 6U);
    EXPECT_EQ(f2[1], k_cs_interface);
    EXPECT_EQ(f2[2], static_cast<uint8_t>(as_subtype::format_type));
    EXPECT_EQ(f2[3], k_format_type_i);
    EXPECT_EQ(f2[4], 3U);
    EXPECT_EQ(f2[5], 24U);
    ASSERT_TRUE(type_i_format_descriptor_uac2::decode(f2).has_value());
    fmt2.b_bit_resolution = 25U;
    EXPECT_EQ(fmt2.encode(f2), error::invalid_argument);
    fmt2.b_subslot_size = 5U;
    fmt2.b_bit_resolution = 16U;
    EXPECT_EQ(fmt2.encode(f2), error::invalid_argument);
    std::array<uint8_t, type_i_format_descriptor_uac2::k_size> bad_subslot = f2;
    bad_subslot[4] = 0U;
    EXPECT_FALSE(type_i_format_descriptor_uac2::decode(bad_subslot).has_value());

    // USB-UAC-1.0 §4.5.1 / UAC2 §4.9.1: alternate setting 0 is the zero-bandwidth setting.
    const std::array<as_alternate_setting_info, 2> good{{{0U, 0U}, {1U, 1U}}};
    EXPECT_TRUE(is_valid_alt_setting_layout(good));
    const std::array<as_alternate_setting_info, 2> alt0_with_ep{{{0U, 1U}, {1U, 1U}}};
    EXPECT_FALSE(is_valid_alt_setting_layout(alt0_with_ep));
}

// ═════════════════════════════════════════════════════════════
// USB-UAC-002: Mute / Volume / Clock Source controls, explicit feedback
// ═════════════════════════════════════════════════════════════

// USB-UAC-002 — USB-UAC-1.0 §5.2.2.4.3 (Mute/Volume CUR/MIN/MAX/RES); USB-UAC-2.0 §5.2.2,
// §5.2.5.1 (Clock Source), §5.2.5.7 (Feature Unit); USB-2.0 §5.12.4.2 (feedback format).
TEST(ConformanceUac, USB_UAC_002_ControlsDirectionAddressingLengthAndClamp)
{
    using namespace iris::uac;

    // UAC1 Feature Unit: entity 5 on AC interface 0, two channels.
    feature_unit_controls_uac1 fu1{};
    fu1.interface_number = 0U;
    fu1.entity_id = 5U;
    fu1.channel_count = 2U;
    fu1.volume_min = -2560; // -10 dB
    fu1.volume_max = 0;
    fu1.volume_res = 256; // 1 dB
    std::array<uint8_t, 8> buf{};

    // Addressing: wIndex = (entity << 8) | interface; wrong entity or interface STALLs.
    const setup_packet get_vol{0xA1U, k_uac1_get_cur,
                               static_cast<uint16_t>(k_fu_volume_control << 8U), 0x0500U, 2U};
    ASSERT_TRUE(fu1.handle_request(get_vol, buf).has_value());
    setup_packet wrong = get_vol;
    wrong.w_index = 0x0600U;
    EXPECT_EQ(fu1.handle_request(wrong, buf).err(), error::stall);
    wrong.w_index = 0x0501U;
    EXPECT_EQ(fu1.handle_request(wrong, buf).err(), error::stall);
    // Channel number above bNrChannels STALLs.
    wrong = get_vol;
    wrong.w_value = static_cast<uint16_t>((k_fu_volume_control << 8U) | 3U);
    EXPECT_EQ(fu1.handle_request(wrong, buf).err(), error::stall);

    // Direction: a GET code sent with host-to-device bmRequestType is not a valid SET.
    setup_packet set_vol{0x21U, k_uac1_set_cur, static_cast<uint16_t>(k_fu_volume_control << 8U),
                         0x0500U, 2U};
    wrong = set_vol;
    wrong.b_request = k_uac1_get_cur;
    EXPECT_EQ(fu1.handle_request(wrong, buf).err(), error::stall);

    // wLength: Volume is 2 bytes, Mute is 1 byte.
    wrong = set_vol;
    wrong.w_length = 1U;
    EXPECT_EQ(fu1.handle_request(wrong, buf).err(), error::invalid_length);

    // Clamp: +5 dB above MAX clamps to MAX; -20 dB below MIN clamps to MIN.
    ASSERT_EQ(iris::core::store_le16(buf, 0U, static_cast<uint16_t>(int16_t{1280})), error::ok);
    ASSERT_TRUE(fu1.handle_request(set_vol, buf).has_value());
    EXPECT_EQ(fu1.volume_cur, 0);
    ASSERT_EQ(iris::core::store_le16(buf, 0U, static_cast<uint16_t>(int16_t{-5120})), error::ok);
    ASSERT_TRUE(fu1.handle_request(set_vol, buf).has_value());
    EXPECT_EQ(fu1.volume_cur, -2560);
    // Quantisation to RES: -300/256 dB rounds down to the -2 dB step below MAX.
    ASSERT_EQ(iris::core::store_le16(buf, 0U, static_cast<uint16_t>(int16_t{-300})), error::ok);
    ASSERT_TRUE(fu1.handle_request(set_vol, buf).has_value());
    EXPECT_EQ(fu1.volume_cur, -512);

    // MIN / MAX / RES readback.
    setup_packet get_range = get_vol;
    get_range.b_request = k_uac1_get_min;
    ASSERT_TRUE(fu1.handle_request(get_range, buf).has_value());
    EXPECT_EQ(static_cast<int16_t>(iris::core::load_le16(buf, 0U).value()), -2560);
    get_range.b_request = k_uac1_get_res;
    ASSERT_TRUE(fu1.handle_request(get_range, buf).has_value());
    EXPECT_EQ(iris::core::load_le16(buf, 0U).value(), 256U);

    // Mute SET_CUR (1 byte) then GET_CUR.
    const setup_packet set_mute{0x21U, k_uac1_set_cur,
                                static_cast<uint16_t>(k_fu_mute_control << 8U), 0x0500U, 1U};
    buf[0] = 1U;
    ASSERT_TRUE(fu1.handle_request(set_mute, buf).has_value());
    EXPECT_TRUE(fu1.mute);

    // UAC2 Feature Unit: RANGE uses wNumSubRanges; a 2-byte initial query returns just the count
    // so the host can size the full request (UAC2 §5.2.1 layout 2 parameter block).
    feature_unit_controls_uac2 fu2{};
    fu2.entity_id = 6U;
    const setup_packet range2{0xA1U, k_uac2_range, static_cast<uint16_t>(k_fu_volume_control << 8U),
                              0x0600U, 2U};
    std::array<uint8_t, 8> rbuf{};
    const result<size_t> count_only =
        fu2.handle_request(range2, std::span<uint8_t>{rbuf}.first(2U));
    ASSERT_TRUE(count_only.has_value());
    EXPECT_EQ(count_only.value(), 2U);
    EXPECT_EQ(iris::core::load_le16(rbuf, 0U).value(), 1U);
    setup_packet range_full = range2;
    range_full.w_length = 8U;
    const result<size_t> full = fu2.handle_request(range_full, rbuf);
    ASSERT_TRUE(full.has_value());
    EXPECT_EQ(full.value(), 8U);
    // RANGE is GET-only.
    setup_packet range_set = range2;
    range_set.bm_request_type = 0x21U;
    EXPECT_FALSE(fu2.handle_request(range_set, rbuf).has_value());

    // UAC2 Clock Source: SAM_FREQ CUR (4 bytes), RANGE (14 bytes), channel must be 0.
    clock_source_controls clock{};
    clock.interface_number = 0U;
    clock.entity_id = 4U;
    const setup_packet clk_range{0xA1U, k_uac2_range,
                                 static_cast<uint16_t>(k_cs_sam_freq_control << 8U), 0x0400U, 2U};
    std::array<uint8_t, 14> cbuf{};
    const result<size_t> clk_count = clock.handle_request(clk_range, cbuf);
    ASSERT_TRUE(clk_count.has_value());
    EXPECT_EQ(clk_count.value(), 2U);
    EXPECT_EQ(iris::core::load_le16(cbuf, 0U).value(), 1U);
    setup_packet clk_bad = clk_range;
    clk_bad.w_value = static_cast<uint16_t>((k_cs_sam_freq_control << 8U) | 1U);
    EXPECT_EQ(clock.handle_request(clk_bad, cbuf).err(), error::stall);
    const setup_packet clk_set{0x21U, k_uac2_cur,
                               static_cast<uint16_t>(k_cs_sam_freq_control << 8U), 0x0400U, 4U};
    ASSERT_EQ(iris::core::store_le32(cbuf, 0U, 96000U), error::ok);
    ASSERT_TRUE(clock.handle_request(clk_set, cbuf).has_value());
    EXPECT_EQ(clock.sample_freq_cur, clock.sample_freq_max); // clamped
    setup_packet clk_short = clk_set;
    clk_short.w_length = 3U;
    EXPECT_EQ(clock.handle_request(clk_short, cbuf).err(), error::invalid_length);

    // USB-2.0 §5.12.4.2: FS feedback is 10.14 in 3 bytes; HS is 16.16 in 4 bytes (top 4 bits 0).
    feedback_value fs{48U, 0x0000U};
    std::array<uint8_t, 3> fs_wire{};
    ASSERT_EQ(encode_feedback_fs(fs, fs_wire), error::ok);
    EXPECT_EQ(fs_wire[0], 0x00U);
    EXPECT_EQ(fs_wire[1], 0x00U);
    EXPECT_EQ(fs_wire[2], 0x0CU); // 48 << 14 = 0x0C0000
    const result<feedback_value> fs_rt = decode_feedback_fs(fs_wire);
    ASSERT_TRUE(fs_rt.has_value());
    EXPECT_EQ(fs_rt.value().integer_samples, 48U);
    EXPECT_EQ(encode_feedback_fs(feedback_value{1U, 0x4000U}, fs_wire), error::invalid_argument);

    feedback_value hs{6U, 0x8000U}; // 6.5 samples per microframe.
    std::array<uint8_t, 4> hs_wire{};
    ASSERT_EQ(encode_feedback_hs(hs, hs_wire), error::ok);
    EXPECT_EQ(iris::core::load_le32(hs_wire, 0U).value(), 0x00068000U);
    const result<feedback_value> hs_rt = decode_feedback_hs(hs_wire);
    ASSERT_TRUE(hs_rt.has_value());
    EXPECT_EQ(hs_rt.value().integer_samples, 6U);
    EXPECT_EQ(hs_rt.value().fraction, 0x8000U);
    hs_wire[3] = 0x10U;
    EXPECT_EQ(decode_feedback_hs(hs_wire).err(), error::malformed);
}

// ═════════════════════════════════════════════════════════════
// USB-MIDI-001: Event packets
// ═════════════════════════════════════════════════════════════

// USB-MIDI-001 — USB-MIDI-1.0 §4 (Table 4-1 Code Index Number classifications; unused MIDI_x
// bytes are padded with zero).
TEST(ConformanceMidi, USB_MIDI_001_EventPacketCinAndZeroPadding)
{
    using namespace iris::uac;

    // Table 4-1 payload sizes for every CIN.
    EXPECT_EQ(midi_cin_payload_size(midi_cin::system_common_2), 2U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::system_common_3), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::sysex_starts), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::system_common_1_or_sysex_ends_1), 1U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::sysex_ends_2), 2U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::sysex_ends_3), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::note_off), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::note_on), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::poly_keypress), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::control_change), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::program_change), 2U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::channel_pressure), 2U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::pitch_bend), 3U);
    EXPECT_EQ(midi_cin_payload_size(midi_cin::single_byte), 1U);

    // Program change on cable 2: 2C Cn pp 00 — byte 3 padded even if caller left data in it.
    midi_event_packet pc{};
    pc.cable = 2U;
    pc.cin = midi_cin::program_change;
    pc.midi = {0xC3U, 0x05U, 0x77U};
    std::array<uint8_t, k_midi_event_packet_size> wire{};
    ASSERT_EQ(pc.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 0x2CU);
    EXPECT_EQ(wire[1], 0xC3U);
    EXPECT_EQ(wire[2], 0x05U);
    EXPECT_EQ(wire[3], 0x00U);

    // Single byte (real-time clock) on cable 15: FF F8 00 00.
    midi_event_packet rt{};
    rt.cable = 15U;
    rt.cin = midi_cin::single_byte;
    rt.midi = {0xF8U, 0x11U, 0x22U};
    ASSERT_EQ(rt.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 0xFFU);
    EXPECT_EQ(wire[2], 0x00U);
    EXPECT_EQ(wire[3], 0x00U);

    // Decoder zeroes unused bytes received from a non-conforming peer.
    const std::array<uint8_t, 4> noisy{0x05U, 0xF7U, 0xAAU, 0xBBU};
    const result<midi_event_packet> dec = midi_event_packet::decode(noisy);
    ASSERT_TRUE(dec.has_value());
    EXPECT_EQ(dec.value().cin, midi_cin::system_common_1_or_sysex_ends_1);
    EXPECT_EQ(dec.value().midi[1], 0U);
    EXPECT_EQ(dec.value().midi[2], 0U);

    // Cable number is 4 bits; packets are exactly 4 bytes.
    midi_event_packet bad{};
    bad.cable = 16U;
    EXPECT_EQ(bad.encode(wire), error::invalid_argument);
    EXPECT_EQ(pc.encode(std::span<uint8_t>{wire}.first(3U)), error::invalid_length);
    EXPECT_FALSE(midi_event_packet::decode(std::span<const uint8_t>{noisy}.first(3U)).has_value());
}

// ═════════════════════════════════════════════════════════════
// USB-UVC-001..003: descriptors, Probe/Commit, payload headers
// ═════════════════════════════════════════════════════════════

// USB-UVC-001 — USB-UVC-1.5 §3.6 (IAD: bFunctionProtocol "Not used. Must be set to
// PC_PROTOCOL_UNDEFINED"), §3.7.2 (VC header), §3.9.2.1 Table 3-14 (VS Input Header 13+p).
TEST(ConformanceUvc, USB_UVC_001_VideoIadAndInputHeader)
{
    using namespace iris::uvc;

    EXPECT_TRUE(is_video_iad(k_cc_video, k_sc_video_interface_collection, 0U));
    EXPECT_FALSE(is_video_iad(k_cc_video, k_sc_video_interface_collection, k_pc_protocol_15));
    EXPECT_FALSE(is_video_iad(k_cc_video, k_sc_videocontrol, 0U));

    vc_header_descriptor vc{};
    vc.w_total_length = 13U;
    std::array<uint8_t, vc_header_descriptor::k_size> vcb{};
    ASSERT_EQ(vc.encode(vcb), error::ok);
    EXPECT_EQ(vcb[0], 13U);
    EXPECT_EQ(vcb[1], k_cs_interface);
    EXPECT_EQ(vcb[2], static_cast<uint8_t>(vc_subtype::header));
    EXPECT_EQ(vcb[3], 0x50U); // bcdUVC 1.50
    EXPECT_EQ(vcb[4], 0x01U);
    EXPECT_EQ(vcb[11], 1U); // bInCollection
    ASSERT_TRUE(vc_header_descriptor::decode(vcb).has_value());

    vs_input_header_descriptor in{};
    in.b_num_formats = 2U;
    in.w_total_length = 15U;
    in.b_endpoint_address = 0x81U;
    in.b_terminal_link = 3U;
    in.bma_controls[0] = 0x00U;
    in.bma_controls[1] = 0x01U;
    std::array<uint8_t, 32> inb{};
    ASSERT_EQ(in.encode(inb), error::ok);
    EXPECT_EQ(inb[0], 15U); // 13 + p
    EXPECT_EQ(inb[2], static_cast<uint8_t>(vs_subtype::input_header));
    EXPECT_EQ(inb[3], 2U);
    EXPECT_EQ(inb[6], 0x81U);
    EXPECT_EQ(inb[12], 1U); // bControlSize
    EXPECT_EQ(inb[14], 0x01U);
    const result<vs_input_header_descriptor> in_rt = vs_input_header_descriptor::decode(inb);
    ASSERT_TRUE(in_rt.has_value());
    EXPECT_EQ(in_rt.value().b_num_formats, 2U);
    EXPECT_EQ(in_rt.value().bma_controls[1], 0x01U);

    // Endpoint must be IN; bmaControls reserved bits must be zero.
    vs_input_header_descriptor bad = in;
    bad.b_endpoint_address = 0x01U;
    EXPECT_EQ(bad.encode(inb), error::invalid_argument);
    bad = in;
    bad.bma_controls[0] = 0x40U;
    EXPECT_EQ(bad.encode(inb), error::invalid_argument);

    // Uncompressed / MJPEG format and frame descriptor subtypes (Table A-6).
    format_uncompressed_descriptor fu{};
    std::array<uint8_t, format_uncompressed_descriptor::k_size> fub{};
    ASSERT_EQ(fu.encode(fub), error::ok);
    EXPECT_EQ(fub[2], static_cast<uint8_t>(vs_subtype::format_uncompressed));
    frame_mjpeg_descriptor fm{};
    std::array<uint8_t, frame_mjpeg_descriptor::k_size> fmb{};
    ASSERT_EQ(fm.encode(fmb), error::ok);
    EXPECT_EQ(fmb[2], static_cast<uint8_t>(vs_subtype::frame_mjpeg));
}

// USB-UVC-002 — USB-UVC-1.5 §4.3.1.1 Tables 4-75..4-77 (Probe/Commit; UVC 1.1 = 34 bytes,
// UVC 1.5 = 48 bytes), §4.2.1.2 Table 4-7 (VC_REQUEST_ERROR_CODE_CONTROL codes).
TEST(ConformanceUvc, USB_UVC_002_ProbeCommitUvc11AndUvc15)
{
    using namespace iris::uvc;

    for (const uvc_version version : {uvc_version::v1_1, uvc_version::v1_5})
    {
        SCOPED_TRACE(static_cast<int>(version));
        const uint16_t length = static_cast<uint16_t>(version);
        uvc_stream_negotiator neg{1U, version};
        std::array<uint8_t, probe_commit_controls::k_size> buf{};

        // GET_LEN reports the version-specific control size.
        const setup_packet get_len{0xA1U, k_get_len,
                                   static_cast<uint16_t>(k_vs_probe_control << 8U), 1U, 2U};
        ASSERT_TRUE(neg.handle_request(get_len, buf).has_value());
        EXPECT_EQ(iris::core::load_le16(buf, 0U).value(), length);

        // GET_INFO: GET and SET supported.
        setup_packet get_info = get_len;
        get_info.b_request = k_get_info;
        get_info.w_length = 1U;
        ASSERT_TRUE(neg.handle_request(get_info, buf).has_value());
        EXPECT_EQ(buf[0], 0x03U);

        // GET_MIN / GET_MAX / GET_RES / GET_DEF on Probe.
        setup_packet get_probe{0xA1U, k_get_min, static_cast<uint16_t>(k_vs_probe_control << 8U),
                               1U, length};
        for (const uint8_t req : {k_get_min, k_get_max, k_get_def, k_get_res})
        {
            get_probe.b_request = req;
            const result<size_t> n = neg.handle_request(get_probe, buf);
            ASSERT_TRUE(n.has_value());
            EXPECT_EQ(n.value(), length);
        }
        const result<probe_commit_controls> res =
            probe_commit_controls::decode(std::span<const uint8_t>{buf}.first(length), version);
        ASSERT_TRUE(res.has_value());
        EXPECT_EQ(res.value().dw_frame_interval, 1U);

        // SET_CUR(Probe) -> device fills dwMaxVideoFrameSize / dwMaxPayloadTransferSize.
        probe_commit_controls want{};
        want.version = version;
        want.b_format_index = 1U;
        want.b_frame_index = 1U;
        want.dw_frame_interval = 666666U;
        ASSERT_EQ(want.encode(buf), error::ok);
        const setup_packet set_probe{0x21U, k_set_cur,
                                     static_cast<uint16_t>(k_vs_probe_control << 8U), 1U, length};
        ASSERT_TRUE(neg.handle_request(set_probe, buf).has_value());
        EXPECT_EQ(neg.last_error_code(), 0U);
        EXPECT_NE(neg.probe().dw_max_payload_transfer_size, 0U);
        EXPECT_NE(neg.probe().dw_max_video_frame_size, 0U);

        // Wrong wLength for the selected version is rejected.
        setup_packet wrong_len = set_probe;
        wrong_len.w_length = version == uvc_version::v1_1 ? 48U : 34U;
        EXPECT_FALSE(neg.handle_request(wrong_len, buf).has_value());

        // SET_CUR(Commit) with values that differ from the negotiated Probe fails (Out of range).
        probe_commit_controls mismatched = neg.probe();
        mismatched.dw_max_payload_transfer_size += 1U;
        ASSERT_EQ(mismatched.encode(buf), error::ok);
        const setup_packet set_commit{0x21U, k_set_cur,
                                      static_cast<uint16_t>(k_vs_commit_control << 8U), 1U, length};
        EXPECT_EQ(neg.handle_request(set_commit, buf).err(), error::stall);
        EXPECT_FALSE(neg.committed());
        EXPECT_EQ(neg.last_error_code(), 0x04U);

        // Matching Commit succeeds and clears the error code.
        ASSERT_EQ(neg.probe().encode(buf), error::ok);
        ASSERT_TRUE(neg.handle_request(set_commit, buf).has_value());
        EXPECT_TRUE(neg.committed());
        EXPECT_EQ(neg.last_error_code(), 0x00U);
        EXPECT_EQ(neg.commit().dw_frame_interval, neg.probe().dw_frame_interval);

        // Commit supports only CUR/LEN/INFO; GET_RES on Commit is an invalid request.
        setup_packet commit_res{0xA1U, k_get_res, static_cast<uint16_t>(k_vs_commit_control << 8U),
                                1U, length};
        EXPECT_EQ(neg.handle_request(commit_res, buf).err(), error::stall);
        EXPECT_EQ(neg.last_error_code(), 0x07U);

        // Unknown control selector: Invalid control.
        setup_packet bad_cs = get_len;
        bad_cs.w_value = static_cast<uint16_t>(0x03U << 8U);
        EXPECT_FALSE(neg.handle_request(bad_cs, buf).has_value());
        EXPECT_EQ(neg.last_error_code(), 0x06U);

        // Wrong interface: Invalid request.
        setup_packet bad_if = get_len;
        bad_if.w_index = 2U;
        EXPECT_FALSE(neg.handle_request(bad_if, buf).has_value());
        EXPECT_EQ(neg.last_error_code(), 0x07U);
    }
}

// USB-UVC-003 — USB-UVC-1.5 §2.4.3.3 Table 2-5 (payload header: bHeaderLength, bmHeaderInfo
// FID/EOF/PTS/SCR/ERR/EOH, PTS 4 bytes, SCR 6 bytes with 11-bit SOF counter).
TEST(ConformanceUvc, USB_UVC_003_PayloadHeaderFidEofPtsScr)
{
    using namespace iris::uvc;

    // Frame 0: two payloads with FID=0; EOF on the last.
    payload_header first{};
    first.bm_header_info = k_header_eoh;
    payload_header last{};
    last.bm_header_info = static_cast<uint8_t>(k_header_eoh | k_header_eof | k_header_pts);
    last.dw_presentation_time = 0x01020304U;
    std::array<uint8_t, 12> wire{};
    ASSERT_EQ(first.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 2U);
    EXPECT_EQ(wire[1] & k_header_fid, 0U);
    ASSERT_EQ(last.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 6U);
    EXPECT_EQ(iris::core::load_le32(wire, 2U).value(), 0x01020304U);

    // Frame 1: FID toggles.
    const uint8_t next_info = toggle_fid(first.bm_header_info);
    EXPECT_EQ(next_info & k_header_fid, k_header_fid);
    EXPECT_EQ(toggle_fid(next_info) & k_header_fid, 0U);

    // PTS + SCR: 2 + 4 + 6 = 12 bytes; SCR SOF counter bits D47..D43 reserved.
    payload_header full{};
    full.bm_header_info = static_cast<uint8_t>(k_header_eoh | k_header_fid | k_header_pts |
                                               k_header_scr | k_header_error);
    full.dw_presentation_time = 0xCAFEF00DU;
    full.scr_source_time_clock = 0x12345678U;
    full.scr_sof_counter = 0x07FFU;
    ASSERT_EQ(full.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 12U);
    EXPECT_EQ(iris::core::load_le16(wire, 10U).value(), 0x07FFU);
    const result<payload_header> dec = payload_header::decode(wire);
    ASSERT_TRUE(dec.has_value());
    EXPECT_TRUE(dec.value().fid());
    EXPECT_TRUE(dec.value().error());
    EXPECT_TRUE(dec.value().has_pts());
    EXPECT_TRUE(dec.value().has_scr());
    EXPECT_EQ(dec.value().scr_sof_counter, 0x07FFU);
    full.scr_sof_counter = 0x0800U;
    EXPECT_EQ(full.encode(wire), error::invalid_argument);

    // Every payload header has at least 2 bytes and EOH set.
    payload_header no_eoh{};
    no_eoh.bm_header_info = k_header_fid;
    EXPECT_NE(no_eoh.encode(wire), error::ok);
    const std::array<uint8_t, 2> too_short_len{1U, k_header_eoh};
    EXPECT_FALSE(payload_header::decode(too_short_len).has_value());
    const std::array<uint8_t, 3> pts_truncated{
        3U, static_cast<uint8_t>(k_header_eoh | k_header_pts), 0U};
    EXPECT_FALSE(payload_header::decode(pts_truncated).has_value());
}

// ═════════════════════════════════════════════════════════════
// USB-IAD-001: composite builder wired into device_stack
// ═════════════════════════════════════════════════════════════

// USB-IAD-001 — USB-2.0 IAD ECN §9.X.Y Table 9-Z (8-byte IAD, bInterfaceCount != 0,
// contiguous interfaces); USB-IAD-CLASS-1.0 Table 1-1 (device class 0xEF/0x02/0x01).
TEST(ConformanceComposite, USB_IAD_001_BuilderAtomicityAndBodyValidation)
{
    using iris::usb::interface_association_descriptor;
    using iris::usb::composite::configuration_builder;

    configuration_builder builder{};
    const std::array<uint8_t, 9> if0 = make_interface(0U, 0U, 0U, 0x01U, 0x01U, 0U);

    // Atomicity: a rejected function leaves no bytes or interface numbers behind.
    interface_association_descriptor iad{0U, 1U, 0x01U, 0U, 0U, 0U};
    const std::array<uint8_t, 9> wrong_number = make_interface(1U, 0U, 0U, 0x01U, 0x01U, 0U);
    EXPECT_EQ(builder.add_associated_function(iad, wrong_number), error::malformed);
    EXPECT_EQ(builder.interface_count(), 0U);
    EXPECT_FALSE(builder.uses_iad());

    // bInterfaceCount = 0 and bFunctionClass = 0 are rejected.
    interface_association_descriptor zero_count = iad;
    zero_count.b_interface_count = 0U;
    EXPECT_EQ(builder.add_associated_function(zero_count, if0), error::invalid_argument);
    interface_association_descriptor zero_class = iad;
    zero_class.b_function_class = 0U;
    EXPECT_EQ(builder.add_associated_function(zero_class, if0), error::invalid_argument);

    // Non-contiguous bFirstInterface.
    interface_association_descriptor gap = iad;
    gap.b_first_interface = 1U;
    EXPECT_EQ(builder.add_associated_function(gap, wrong_number), error::invalid_argument);

    // Body claiming 2 interfaces but defining only one alt-0 interface.
    interface_association_descriptor two = iad;
    two.b_interface_count = 2U;
    EXPECT_EQ(builder.add_associated_function(two, if0), error::malformed);

    // Truncated descriptor inside the body.
    std::array<uint8_t, 9> truncated = if0;
    truncated[0] = 12U;
    EXPECT_NE(builder.add_associated_function(iad, truncated), error::ok);
    EXPECT_EQ(builder.interface_count(), 0U);

    ASSERT_EQ(builder.add_associated_function(iad, if0), error::ok);
    EXPECT_TRUE(builder.uses_iad());

    // USB-2.0 §9.6.3 Table 9-10: bmAttributes D7 reserved-set-to-one, D4..D0 reserved zero.
    EXPECT_EQ(builder.finish(1U, 0U, 0x00U, 50U).err(), error::invalid_argument);
    EXPECT_EQ(builder.finish(1U, 0U, 0x81U, 50U).err(), error::invalid_argument);
    EXPECT_EQ(builder.finish(0U, 0U, 0x80U, 50U).err(), error::invalid_argument);
    const result<std::span<const uint8_t>> cfg = builder.finish(1U, 0U, 0xA0U, 50U);
    ASSERT_TRUE(cfg.has_value());
    EXPECT_EQ(cfg.value()[7], 0xA0U);
    EXPECT_EQ(cfg.value()[9], 8U); // IAD bLength
    EXPECT_EQ(cfg.value()[10], iris::usb::ch9::k_descriptor_interface_association);
    // Finished builders refuse further functions.
    EXPECT_EQ(builder.add_interface_group(if0, 1U), error::invalid_state);
}

// USB-IAD-001 — as above, plus USB-2.0 §9.4.3 / §9.4.7 / §9.4.10 exercised end to end through
// iris::device::device_stack: GET_DESCRIPTOR(device/config/string 1..3), SET_CONFIGURATION,
// zero-endpoint interfaces, and SET_INTERFACE opening only the bound endpoints.
TEST(ConformanceComposite, USB_IAD_001_CompositeEnumeratesThroughDeviceStack)
{
    composite_device composite{};
    ASSERT_EQ(composite.build(), error::ok);
    EXPECT_TRUE(composite.builder().uses_iad());
    EXPECT_EQ(composite.builder().interface_count(), composite_device::k_interfaces);

    test_dcd dcd{};
    test_stack stack{dcd, composite.provider()};
    ep0_host host{dcd, stack};
    ASSERT_EQ(host.enumerate_to_address(9U), error::ok);
    EXPECT_EQ(stack.state(), iris::device::device_state::address);
    EXPECT_EQ(stack.address(), 9U);

    // Device descriptor carries the Multi-Interface Function class codes.
    const result<std::vector<uint8_t>> dev =
        host.read(setup_packet{0x80U, k_get_descriptor,
                               descriptor_value(iris::usb::ch9::k_descriptor_device, 0U), 0U, 18U});
    ASSERT_TRUE(dev.has_value());
    ASSERT_EQ(dev.value().size(), 18U);
    EXPECT_EQ(dev.value()[4], iris::usb::ch9::k_iad_device_class);
    EXPECT_EQ(dev.value()[5], iris::usb::ch9::k_iad_device_sub_class);
    EXPECT_EQ(dev.value()[6], iris::usb::ch9::k_iad_device_protocol);
    EXPECT_EQ(dev.value()[17], 1U);

    // Configuration: 9-byte header first, then the full wTotalLength.
    const result<std::vector<uint8_t>> head = host.read(
        setup_packet{0x80U, k_get_descriptor,
                     descriptor_value(iris::usb::ch9::k_descriptor_configuration, 0U), 0U, 9U});
    ASSERT_TRUE(head.has_value());
    ASSERT_EQ(head.value().size(), 9U);
    const uint16_t total = static_cast<uint16_t>(head.value()[2] | (head.value()[3] << 8U));
    EXPECT_EQ(head.value()[4], composite_device::k_interfaces);
    EXPECT_EQ(head.value()[7] & 0x80U, 0x80U);
    const result<std::vector<uint8_t>> config = host.read(
        setup_packet{0x80U, k_get_descriptor,
                     descriptor_value(iris::usb::ch9::k_descriptor_configuration, 0U), 0U, total});
    ASSERT_TRUE(config.has_value());
    ASSERT_EQ(config.value().size(), total);

    // Walk: both IADs precede their first interface and describe contiguous ranges; the video
    // IAD uses bFunctionProtocol 0 (USB-UVC-1.5 §3.6).
    size_t iad_count = 0U;
    iris::usb::descriptor_walker walker{config.value()};
    std::vector<uint8_t> iad_firsts{};
    for (size_t guard = 0U; guard < 64U; ++guard)
    {
        const result<std::span<const uint8_t>> d = walker.next();
        if (!d)
        {
            EXPECT_EQ(d.err(), error::not_found);
            break;
        }
        if (d.value()[1] == iris::usb::ch9::k_descriptor_interface_association)
        {
            const result<iris::usb::interface_association_descriptor> iad =
                iris::usb::interface_association_descriptor::decode(d.value());
            ASSERT_TRUE(iad.has_value());
            iad_firsts.push_back(iad.value().b_first_interface);
            if (iad.value().b_function_class == iris::uvc::k_cc_video)
            {
                EXPECT_TRUE(iris::uvc::is_video_iad(iad.value().b_function_class,
                                                    iad.value().b_function_sub_class,
                                                    iad.value().b_function_protocol));
            }
            ++iad_count;
        }
    }
    EXPECT_EQ(iad_count, 2U);
    EXPECT_EQ(iad_firsts, (std::vector<uint8_t>{0U, 2U}));

    // Multi-string lookup 1..3 with LANGID 0x0409, plus string descriptor zero.
    const result<std::vector<uint8_t>> s0 = host.read(
        setup_packet{0x80U, k_get_descriptor,
                     descriptor_value(iris::usb::ch9::k_descriptor_string, 0U), 0U, 255U});
    ASSERT_TRUE(s0.has_value());
    EXPECT_EQ(s0.value(), (std::vector<uint8_t>(composite_device::k_string_zero.begin(),
                                                composite_device::k_string_zero.end())));
    const std::array<std::span<const uint8_t>, 3> expected_strings{
        composite_device::k_string_1, composite_device::k_string_2, composite_device::k_string_3};
    for (uint8_t index = 1U; index <= 3U; ++index)
    {
        const result<std::vector<uint8_t>> s = host.read(setup_packet{
            0x80U, k_get_descriptor, descriptor_value(iris::usb::ch9::k_descriptor_string, index),
            k_langid_en_us, 255U});
        ASSERT_TRUE(s.has_value());
        const std::span<const uint8_t> want = expected_strings[index - 1U];
        EXPECT_TRUE(std::equal(s.value().begin(), s.value().end(), want.begin(), want.end()))
            << "string " << static_cast<int>(index);
    }
    const result<std::vector<uint8_t>> missing = host.read(setup_packet{
        0x80U, k_get_descriptor, descriptor_value(iris::usb::ch9::k_descriptor_string, 4U),
        k_langid_en_us, 255U});
    EXPECT_EQ(missing.err(), error::stall);

    // SET_CONFIGURATION(1): zero-endpoint AC/AS-alt0/VC/VS interfaces open nothing; the vendor
    // bulk endpoint opens.
    std::array<uint8_t, 2> scratch{};
    ASSERT_TRUE(
        host.transfer(setup_packet{0x00U, k_set_configuration, 1U, 0U, 0U}, {}).has_value());
    EXPECT_EQ(stack.state(), iris::device::device_state::configured);
    EXPECT_TRUE(dcd.is_open(k_ep2_in));
    EXPECT_FALSE(dcd.is_open(k_ep1_out));
    const result<size_t> cfg_val =
        host.transfer(setup_packet{0x80U, k_get_configuration, 0U, 0U, 1U}, scratch);
    ASSERT_TRUE(cfg_val.has_value());
    EXPECT_EQ(scratch[0], 1U);

    // SET_INTERFACE(IF1, alt 1) opens the isochronous endpoint; back to alt 0 closes it.
    ASSERT_TRUE(host.transfer(setup_packet{0x01U, k_set_interface, 1U, 1U, 0U}, {}).has_value());
    EXPECT_TRUE(dcd.is_open(k_ep1_out));
    const result<size_t> alt = host.transfer(setup_packet{0x81U, k_get_interface, 0U, 1U, 1U},
                                             std::span<uint8_t>{scratch}.first(1U));
    ASSERT_TRUE(alt.has_value());
    EXPECT_EQ(scratch[0], 1U);
    ASSERT_TRUE(host.transfer(setup_packet{0x01U, k_set_interface, 0U, 1U, 0U}, {}).has_value());
    EXPECT_FALSE(dcd.is_open(k_ep1_out));

    // Alternate setting that does not exist and an interface beyond bNumInterfaces STALL.
    EXPECT_EQ(host.transfer(setup_packet{0x01U, k_set_interface, 2U, 1U, 0U}, {}).err(),
              error::stall);
    EXPECT_EQ(host.transfer(setup_packet{0x81U, k_get_interface, 0U, 5U, 1U}, scratch).err(),
              error::stall);

    // Interface GET_STATUS on a zero-endpoint interface succeeds (USB-2.0 §9.4.5).
    const result<size_t> st = host.transfer(setup_packet{0x81U, k_get_status, 0U, 2U, 2U}, scratch);
    ASSERT_TRUE(st.has_value());
    EXPECT_EQ(st.value(), 2U);
}

// ═════════════════════════════════════════════════════════════
// USB-IP-001 / USB-IP-002: management and URB traffic
// ═════════════════════════════════════════════════════════════

// USB-IP-001 — LINUX-USBIP "Protocol Version", OP_REQ_DEVLIST/OP_REP_DEVLIST,
// OP_REQ_IMPORT/OP_REP_IMPORT (big-endian, version 0x0111, status 0 = OK).
TEST(ConformanceUsbip, USB_IP_001_DevlistAndImportSessionRules)
{
    composite_device composite{};
    ASSERT_EQ(composite.build(), error::ok);
    const iris::usb::device_descriptor& dd = composite.provider().device();

    iris::usbip::exported_device slot{};
    set_cstr(slot.device.path, "/sys/devices/iris/usb1/1-2");
    set_cstr(slot.device.busid, "1-2");
    slot.device.busnum = 1U;
    slot.device.devnum = 2U;
    slot.device.speed = 2U; // USB_SPEED_FULL
    slot.device.id_vendor = dd.id_vendor;
    slot.device.id_product = dd.id_product;
    slot.device.bcd_device = dd.bcd_device;
    slot.device.b_device_class = dd.b_device_class;
    slot.device.b_device_sub_class = dd.b_device_sub_class;
    slot.device.b_device_protocol = dd.b_device_protocol;
    slot.device.b_configuration_value = 1U;
    slot.device.b_num_configurations = 1U;
    slot.device.b_num_interfaces = composite_device::k_interfaces;
    slot.interfaces[0] = {iris::uac::k_audio_class, iris::uac::k_subclass_audiocontrol, 0x20U, 0U};
    slot.interfaces[1] = {iris::uac::k_audio_class, iris::uac::k_subclass_audiostreaming, 0x20U,
                          0U};
    slot.interfaces[2] = {iris::uvc::k_cc_video, iris::uvc::k_sc_videocontrol, 1U, 0U};
    slot.interfaces[3] = {iris::uvc::k_cc_video, iris::uvc::k_sc_videostreaming, 1U, 0U};
    slot.interfaces[4] = {0xFFU, 0U, 0U, 0U};

    iris::usbip::server srv{};
    ASSERT_EQ(srv.export_device(slot), error::ok);
    EXPECT_EQ(srv.exported_count(), 1U);

    // OP_REQ_DEVLIST wire form.
    std::array<uint8_t, iris::usbip::k_op_common_size> req{};
    ASSERT_EQ(iris::usbip::client::encode_devlist_request(req), error::ok);
    EXPECT_EQ(req[0], 0x01U);
    EXPECT_EQ(req[1], 0x11U);
    EXPECT_EQ(req[2], 0x80U);
    EXPECT_EQ(req[3], 0x05U);

    // OP_REP_DEVLIST: header, device count, 312-byte device, 4 bytes per interface.
    std::array<uint8_t, 1024> reply{};
    const result<size_t> n = srv.handle_devlist(reply);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), iris::usbip::k_op_common_size + 4U + iris::usbip::k_usb_device_fixed_size +
                             composite_device::k_interfaces * iris::usbip::k_usb_interface_size);
    const result<iris::usbip::op_common> common = iris::usbip::decode_op_common(reply);
    ASSERT_TRUE(common.has_value());
    EXPECT_EQ(common.value().version, iris::usbip::k_version);
    EXPECT_EQ(common.value().code, iris::usbip::k_op_rep_devlist);
    EXPECT_EQ(common.value().status, 0U);
    EXPECT_EQ(iris::core::load_be32(reply, 8U).value(), 1U);
    const result<iris::usbip::usb_device> listed = iris::usbip::decode_usb_device(
        std::span<const uint8_t>{reply}.subspan(12U, iris::usbip::k_usb_device_fixed_size));
    ASSERT_TRUE(listed.has_value());
    EXPECT_EQ(listed.value().id_vendor, 0x1209U);
    EXPECT_EQ(listed.value().b_device_class, iris::usb::ch9::k_iad_device_class);
    EXPECT_EQ(listed.value().b_num_interfaces, composite_device::k_interfaces);
    const size_t iface_off = 12U + iris::usbip::k_usb_device_fixed_size;
    for (size_t i = 0U; i < composite_device::k_interfaces; ++i)
    {
        const result<iris::usbip::usb_interface> iface = iris::usbip::decode_usb_interface(
            std::span<const uint8_t>{reply}.subspan(iface_off + i * 4U, 4U));
        ASSERT_TRUE(iface.has_value());
        EXPECT_EQ(iface.value().b_interface_class, slot.interfaces[i].b_interface_class);
        EXPECT_EQ(iface.value().padding, 0U);
    }

    // OP_REQ_IMPORT with a bad version or non-zero status is malformed; no session is opened.
    std::array<uint8_t, 40> import_req{};
    ASSERT_EQ(iris::usbip::client::encode_import_request(import_req, "1-2"), error::ok);
    std::array<uint8_t, 40> bad_version = import_req;
    bad_version[1] = 0x10U;
    EXPECT_EQ(srv.handle_import(bad_version, reply).err(), error::malformed);
    std::array<uint8_t, 40> bad_status = import_req;
    bad_status[7] = 1U;
    EXPECT_EQ(srv.handle_import(bad_status, reply).err(), error::malformed);
    EXPECT_FALSE(srv.import_active());

    // Unknown busid: status 1, header-only reply.
    std::array<uint8_t, 40> unknown{};
    ASSERT_EQ(iris::usbip::client::encode_import_request(unknown, "9-9"), error::ok);
    const result<size_t> miss = srv.handle_import(unknown, reply);
    ASSERT_TRUE(miss.has_value());
    EXPECT_EQ(miss.value(), iris::usbip::k_op_common_size);
    EXPECT_EQ(iris::usbip::decode_op_common(reply).value().status, 1U);
    EXPECT_FALSE(srv.import_active());

    // Successful import: status 0, 8 + 312 bytes.
    const result<size_t> ok = srv.handle_import(import_req, reply);
    ASSERT_TRUE(ok.has_value());
    EXPECT_EQ(ok.value(), iris::usbip::k_op_common_size + iris::usbip::k_usb_device_fixed_size);
    const result<iris::usbip::op_common> rep = iris::usbip::decode_op_common(reply);
    ASSERT_TRUE(rep.has_value());
    EXPECT_EQ(rep.value().code, iris::usbip::k_op_rep_import);
    EXPECT_EQ(rep.value().status, 0U);
    EXPECT_TRUE(srv.import_active());

    // A second import while the session is held is refused and preserves the session.
    const result<size_t> again = srv.handle_import(import_req, reply);
    ASSERT_TRUE(again.has_value());
    EXPECT_EQ(iris::usbip::decode_op_common(reply).value().status, 1U);
    EXPECT_TRUE(srv.import_active());
    EXPECT_EQ(srv.imported_busid()[0], '1');
    EXPECT_EQ(srv.imported_busid()[2], '2');

    // Disconnect releases the session so a new import can succeed.
    srv.disconnect();
    EXPECT_FALSE(srv.import_active());
    const result<size_t> reimport = srv.handle_import(import_req, reply);
    ASSERT_TRUE(reimport.has_value());
    EXPECT_EQ(iris::usbip::decode_op_common(reply).value().status, 0U);
}

// USB-IP-002 — LINUX-USBIP usbip_header_basic, USBIP_CMD_SUBMIT / USBIP_RET_SUBMIT (48-byte
// header, IN data follows), USBIP_CMD_UNLINK / USBIP_RET_UNLINK (-ECONNRESET when the URB was
// still pending, 0 otherwise; the unlinked URB must not produce a RET_SUBMIT).
TEST(ConformanceUsbip, USB_IP_002_SubmitToDeviceStackAndUnlink)
{
    composite_device composite{};
    ASSERT_EQ(composite.build(), error::ok);
    test_dcd dcd{};
    test_stack stack{dcd, composite.provider()};
    ep0_host host{dcd, stack};
    // vhci_hcd performs reset + SET_ADDRESS locally; the exported device is already addressed.
    ASSERT_EQ(host.enumerate_to_address(2U), error::ok);
    device_stack_executor executor{host};

    iris::usbip::server srv{};
    iris::usbip::exported_device slot{};
    set_cstr(slot.device.busid, "1-2");
    slot.device.busnum = 1U;
    slot.device.devnum = 2U;
    slot.device.b_num_interfaces = 0U;
    ASSERT_EQ(srv.export_device(slot), error::ok);
    srv.set_executor(executor);

    // CMD_SUBMIT before import is refused.
    std::array<uint8_t, 256> data{};
    std::array<uint8_t, 512> reply{};
    const iris::usbip::submit_header get_dev = make_control_submit(
        1U, setup_packet{0x80U, k_get_descriptor,
                         descriptor_value(iris::usb::ch9::k_descriptor_device, 0U), 0U, 18U});
    EXPECT_EQ(srv.handle_cmd_submit(get_dev, data, reply).err(), error::invalid_state);
    EXPECT_EQ(executor.calls, 0U);

    std::array<uint8_t, 40> import_req{};
    ASSERT_EQ(iris::usbip::client::encode_import_request(import_req, "1-2"), error::ok);
    ASSERT_TRUE(srv.handle_import(import_req, reply).has_value());
    ASSERT_TRUE(srv.import_active());

    // CMD_SUBMIT GET_DESCRIPTOR(device) -> real device_stack -> RET_SUBMIT + 18 bytes.
    const result<size_t> n = srv.handle_cmd_submit(get_dev, data, reply);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), iris::usbip::k_header_size + 18U);
    EXPECT_EQ(executor.calls, 1U);
    const result<iris::usbip::submit_header> ret = iris::usbip::decode_submit_header(reply);
    ASSERT_TRUE(ret.has_value());
    EXPECT_EQ(ret.value().basic.command, iris::usbip::k_ret_submit);
    EXPECT_EQ(ret.value().basic.seqnum, 1U);
    EXPECT_EQ(ret.value().transfer_flags, 0U);          // status
    EXPECT_EQ(ret.value().transfer_buffer_length, 18U); // actual_length
    EXPECT_EQ(reply[iris::usbip::k_header_size + 0U], 18U);
    EXPECT_EQ(reply[iris::usbip::k_header_size + 1U], iris::usb::ch9::k_descriptor_device);
    EXPECT_EQ(reply[iris::usbip::k_header_size + 4U], iris::usb::ch9::k_iad_device_class);
    EXPECT_EQ(reply[iris::usbip::k_header_size + 8U], 0x09U); // idVendor 0x1209 LE
    EXPECT_EQ(reply[iris::usbip::k_header_size + 9U], 0x12U);

    // CMD_SUBMIT SET_CONFIGURATION(1) (OUT, no data) configures the real stack.
    const iris::usbip::submit_header set_cfg =
        make_control_submit(2U, setup_packet{0x00U, k_set_configuration, 1U, 0U, 0U});
    const result<size_t> cfg = srv.handle_cmd_submit(set_cfg, data, reply);
    ASSERT_TRUE(cfg.has_value());
    EXPECT_EQ(cfg.value(), iris::usbip::k_header_size);
    EXPECT_EQ(iris::usbip::decode_submit_header(reply).value().transfer_flags, 0U);
    EXPECT_EQ(stack.state(), iris::device::device_state::configured);
    EXPECT_TRUE(dcd.is_open(k_ep2_in));

    // A request the device STALLs reports -EPIPE (-32) in RET_SUBMIT.status.
    const iris::usbip::submit_header bad = make_control_submit(
        3U, setup_packet{0x80U, k_get_descriptor,
                         descriptor_value(iris::usb::ch9::k_descriptor_string, 9U), k_langid_en_us,
                         255U});
    const result<size_t> stalled = srv.handle_cmd_submit(bad, data, reply);
    ASSERT_TRUE(stalled.has_value());
    EXPECT_EQ(stalled.value(), iris::usbip::k_header_size);
    const result<iris::usbip::submit_header> stall_ret = iris::usbip::decode_submit_header(reply);
    ASSERT_TRUE(stall_ret.has_value());
    EXPECT_EQ(static_cast<int32_t>(stall_ret.value().transfer_flags), -32);
    EXPECT_EQ(stall_ret.value().transfer_buffer_length, 0U);

    // Malformed submit (ep > 15) is rejected before reaching the executor.
    iris::usbip::submit_header bad_ep = get_dev;
    bad_ep.basic.seqnum = 4U;
    bad_ep.basic.ep = 16U;
    const size_t calls_before = executor.calls;
    EXPECT_EQ(srv.handle_cmd_submit(bad_ep, data, reply).err(), error::malformed);
    EXPECT_EQ(executor.calls, calls_before);

    // CMD_UNLINK of a still-pending URB: RET_UNLINK status -ECONNRESET, and the later
    // completion is suppressed (no RET_SUBMIT is emitted).
    ASSERT_EQ(srv.register_pending_urb(0x40U), error::ok);
    iris::usbip::unlink_header unlink{};
    unlink.basic.command = iris::usbip::k_cmd_unlink;
    unlink.basic.seqnum = 0x41U;
    unlink.unlink_seqnum = 0x40U;
    const result<size_t> un = srv.handle_cmd_unlink(unlink, reply);
    ASSERT_TRUE(un.has_value());
    EXPECT_EQ(un.value(), iris::usbip::k_header_size);
    const result<iris::usbip::unlink_header> un_ret = iris::usbip::decode_unlink_header(reply);
    ASSERT_TRUE(un_ret.has_value());
    EXPECT_EQ(un_ret.value().basic.command, iris::usbip::k_ret_unlink);
    EXPECT_EQ(un_ret.value().basic.seqnum, 0x41U);
    EXPECT_EQ(static_cast<int32_t>(un_ret.value().unlink_seqnum), -104);
    const result<size_t> late = srv.complete_urb(0x40U, 0, 18U, reply);
    ASSERT_TRUE(late.has_value());
    EXPECT_EQ(late.value(), 0U);

    // CMD_UNLINK of an already-completed URB (seqnum 1): status 0.
    unlink.basic.seqnum = 0x42U;
    unlink.unlink_seqnum = 1U;
    ASSERT_TRUE(srv.handle_cmd_unlink(unlink, reply).has_value());
    const result<iris::usbip::unlink_header> done = iris::usbip::decode_unlink_header(reply);
    ASSERT_TRUE(done.has_value());
    EXPECT_EQ(done.value().unlink_seqnum, 0U);

    // A pending URB that was not unlinked completes normally exactly once.
    ASSERT_EQ(srv.register_pending_urb(0x50U), error::ok);
    const result<size_t> normal = srv.complete_urb(0x50U, 0, 4U, reply);
    ASSERT_TRUE(normal.has_value());
    EXPECT_EQ(normal.value(), iris::usbip::k_header_size);
    EXPECT_EQ(iris::usbip::decode_submit_header(reply).value().basic.seqnum, 0x50U);
    const result<size_t> twice = srv.complete_urb(0x50U, 0, 4U, reply);
    ASSERT_TRUE(twice.has_value());
    EXPECT_EQ(twice.value(), 0U);

    // Disconnect drops pending URBs.
    ASSERT_EQ(srv.register_pending_urb(0x60U), error::ok);
    srv.disconnect();
    EXPECT_EQ(srv.register_pending_urb(0x61U), error::invalid_state);
}

// ═════════════════════════════════════════════════════════════
// USB-SS-SEAM-001 / USB-HC-XHCI-001 (aliases USB_32_001 / USB_XHCI_001)
// ═════════════════════════════════════════════════════════════

// USB-SS-SEAM-001 (alias USB_32_001) — USB-3.2 §9.6.2 Table 9-12 (BOS, 5 bytes),
// Table 9-14 (capability codes), Table 9-15 (USB 2.0 Extension, 7 bytes), Table 9-16
// (SuperSpeed capability, 10 bytes), Table 9-28 (SS Endpoint Companion, 6 bytes),
// Table 9-29 (SSP Isoch Companion, 8 bytes); Table 9-6 descriptor types.
TEST(ConformanceUsb3Seams, USB_SS_SEAM_001_BosAndSsCompanionCodecs)
{
    using namespace iris::usb::usb3;

    EXPECT_EQ(k_descriptor_bos, iris::usb::ch9::k_descriptor_bos);
    EXPECT_EQ(k_descriptor_device_capability, iris::usb::ch9::k_descriptor_device_capability);
    EXPECT_EQ(k_descriptor_ss_ep_companion, 48U);
    EXPECT_EQ(k_descriptor_ssp_iso_ep_companion, 49U);
    EXPECT_EQ(ss_device_capability::wire_size(), 10U);
    EXPECT_EQ(ss_endpoint_companion::wire_size(), 6U);
    EXPECT_EQ(ssp_isoc_endpoint_companion::wire_size(), 8U);
    EXPECT_TRUE(is_known_capability(static_cast<uint8_t>(device_capability_type::usb20_extension)));
    EXPECT_TRUE(is_known_capability(static_cast<uint8_t>(device_capability_type::superspeed_plus)));
    EXPECT_FALSE(is_known_capability(0x00U));
    EXPECT_FALSE(is_known_capability(0x12U));

    // BOS = header + USB 2.0 Extension (LPM); wTotalLength covers both.
    iris::usb::usb20_extension_descriptor ext{};
    ext.b_dev_capability_type = static_cast<uint8_t>(device_capability_type::usb20_extension);
    ext.bm_attributes = k_usb20_extension_lpm_bit;
    iris::usb::bos_descriptor bos{};
    bos.w_total_length = static_cast<uint16_t>(k_bos_size + k_usb20_extension_size);
    bos.b_num_device_caps = 1U;
    std::array<uint8_t, k_bos_size + k_usb20_extension_size> blob{};
    ASSERT_EQ(bos.encode(std::span<uint8_t>{blob}.first(k_bos_size)), error::ok);
    ASSERT_EQ(ext.encode(std::span<uint8_t>{blob}.subspan(k_bos_size)), error::ok);
    EXPECT_EQ(blob[0], k_bos_size);
    EXPECT_EQ(blob[1], k_descriptor_bos);
    EXPECT_EQ(blob[2], 12U);
    EXPECT_EQ(blob[4], 1U);
    EXPECT_EQ(blob[5], k_usb20_extension_size);
    EXPECT_EQ(blob[6], k_descriptor_device_capability);
    EXPECT_EQ(blob[7], 0x02U);
    EXPECT_EQ(blob[8], 0x02U); // LPM bit

    // Walk and decode the BOS set.
    iris::usb::descriptor_walker walker{blob};
    const result<std::span<const uint8_t>> first = walker.next();
    ASSERT_TRUE(first.has_value());
    const result<iris::usb::bos_descriptor> bos_rt =
        iris::usb::bos_descriptor::decode(first.value());
    ASSERT_TRUE(bos_rt.has_value());
    EXPECT_EQ(bos_rt.value().w_total_length, blob.size());
    const result<std::span<const uint8_t>> second = walker.next();
    ASSERT_TRUE(second.has_value());
    const result<iris::usb::usb20_extension_descriptor> ext_rt =
        iris::usb::usb20_extension_descriptor::decode(second.value());
    ASSERT_TRUE(ext_rt.has_value());
    EXPECT_EQ(ext_rt.value().bm_attributes & k_usb20_extension_lpm_bit, k_usb20_extension_lpm_bit);
    EXPECT_EQ(walker.next().err(), error::not_found);

    // Malformed BOS: bLength and bDescriptorType must match.
    std::array<uint8_t, k_bos_size> bad_bos{};
    std::copy_n(blob.begin(), k_bos_size, bad_bos.begin());
    bad_bos[1] = k_descriptor_device_capability;
    EXPECT_EQ(iris::usb::bos_descriptor::decode(bad_bos).err(), error::malformed);

    // SuperSpeed Endpoint Companion: hand-assembled per Table 9-28, walked as a 6-byte entry.
    const std::array<uint8_t, k_ss_ep_companion_size> companion{
        k_ss_ep_companion_size, k_descriptor_ss_ep_companion, 15U, 0x00U, 0x00U, 0x04U};
    iris::usb::descriptor_walker cw{companion};
    const result<std::span<const uint8_t>> centry = cw.next();
    ASSERT_TRUE(centry.has_value());
    EXPECT_EQ(centry.value().size(), ss_endpoint_companion::wire_size());
    EXPECT_EQ(centry.value()[1], k_descriptor_ss_ep_companion);
    EXPECT_EQ(iris::core::load_le16(centry.value(), 4U).value(), 1024U); // wBytesPerInterval

    // USB-3.2 §9.6.1: bMaxPacketSize0 exponent for SuperSpeed (2^9 = 512).
    EXPECT_EQ(k_ss_b_max_packet_size0, 0x09U);
}

// USB-HC-XHCI-001 (alias USB_XHCI_001) — USB-HC-XHCI-1.2B §5.3 Table 5-9 (capability
// registers), §5.4 Table 5-18 (operational registers, PORTSC at 0x400 + 0x10*(n-1)),
// Table 5-20 (USBCMD), §6.4.6 Table 6-91 (TRB Type IDs in Control dword bits 15:10).
TEST(ConformanceXhciSeams, USB_HC_XHCI_001_TrbCapabilityAndPortscSeams)
{
    using namespace iris::drivers::xhci;

    EXPECT_EQ(k_cap_caplength, 0x00U);
    EXPECT_EQ(k_cap_hciversion, 0x02U);
    EXPECT_EQ(k_cap_hcsparams1, 0x04U);
    EXPECT_EQ(k_cap_hcsparams2, 0x08U);
    EXPECT_EQ(k_cap_hcsparams3, 0x0CU);
    EXPECT_EQ(k_cap_hccparams1, 0x10U);
    EXPECT_EQ(k_cap_dboff, 0x14U);
    EXPECT_EQ(k_cap_rtsoff, 0x18U);
    EXPECT_EQ(k_cap_hccparams2, 0x1CU);

    EXPECT_EQ(k_op_usbcmd, 0x00U);
    EXPECT_EQ(k_op_usbsts, 0x04U);
    EXPECT_EQ(k_op_pagesize, 0x08U);
    EXPECT_EQ(k_op_dnctrl, 0x14U);
    EXPECT_EQ(k_op_crcr, 0x18U);
    EXPECT_EQ(k_op_dcbaap, 0x30U);
    EXPECT_EQ(k_op_config, 0x38U);
    EXPECT_EQ(k_usbcmd_run_stop, 0x1U);
    EXPECT_EQ(k_usbcmd_hcrst, 0x2U);
    EXPECT_EQ(k_usbcmd_lhcrst, 0x80U);
    EXPECT_EQ(k_usbsts_hch, 0x1U);
    EXPECT_EQ(k_usbsts_cnr, 0x800U);

    // PORTSC: port numbering is 1-based; port 0 yields the explicit 0 sentinel, never an
    // underflowed offset.
    EXPECT_EQ(portsc_offset(0U), 0U);
    EXPECT_EQ(portsc_offset(1U), 0x400U);
    EXPECT_EQ(portsc_offset(2U), 0x410U);
    EXPECT_EQ(portsc_offset(255U), 0x400U + 254U * 0x10U);

    // TRB: 16 bytes; type field in bits 15:10 of the Control dword; round trip for every
    // defined type and preservation of neighbouring bits on unpack.
    EXPECT_EQ(k_trb_size, 16U);
    for (const trb_type t :
         {trb_type::normal, trb_type::setup_stage, trb_type::data_stage, trb_type::status_stage,
          trb_type::isoch, trb_type::link, trb_type::event_data, trb_type::no_op,
          trb_type::enable_slot_command, trb_type::address_device_command,
          trb_type::configure_endpoint_command, trb_type::no_op_command, trb_type::transfer_event,
          trb_type::command_completion_event, trb_type::port_status_change_event,
          trb_type::mfindex_wrap_event})
    {
        const uint32_t control = pack_trb_type(t) | 0x1U /* cycle bit */ | 0xFFFF0000U;
        EXPECT_EQ(unpack_trb_type(control), t);
        EXPECT_EQ(pack_trb_type(t) & ~(k_trb_type_mask << k_trb_type_shift), 0U);
    }
    EXPECT_EQ(pack_trb_type(trb_type::link), 6U << 10U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::get_extended_property_command), 24U);
    EXPECT_EQ(static_cast<uint8_t>(trb_type::doorbell_event), 36U);
}
