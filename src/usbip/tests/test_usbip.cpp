// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_usbip.cpp
/// @brief USB/IP management and URB header codecs (USB-IP-001 / USB-IP-002).

#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/usbip/usbip_codec.hpp"
#include "iris/usbip/usbip_server.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstring>
#include <string_view>

using iris::core::error;
using iris::usbip::decode_iso_packet_descriptor;
using iris::usbip::decode_op_common;
using iris::usbip::decode_submit_header;
using iris::usbip::decode_unlink_header;
using iris::usbip::decode_usb_device;
using iris::usbip::encode_iso_packet_descriptor;
using iris::usbip::encode_iso_packet_descriptors;
using iris::usbip::encode_op_req_devlist;
using iris::usbip::encode_submit_header;
using iris::usbip::encode_unlink_header;
using iris::usbip::exported_device;
using iris::usbip::iso_packet_descriptor;
using iris::usbip::k_cmd_submit;
using iris::usbip::k_cmd_unlink;
using iris::usbip::k_dir_in;
using iris::usbip::k_header_size;
using iris::usbip::k_iso_packet_count_none;
using iris::usbip::k_iso_packet_descriptor_size;
using iris::usbip::k_op_common_size;
using iris::usbip::k_op_rep_devlist;
using iris::usbip::k_op_rep_import;
using iris::usbip::k_op_req_devlist;
using iris::usbip::k_op_req_import;
using iris::usbip::k_ret_submit;
using iris::usbip::k_ret_unlink;
using iris::usbip::k_tcp_port;
using iris::usbip::k_usb_device_fixed_size;
using iris::usbip::k_version;
using iris::usbip::server;
using iris::usbip::submit_header;
using iris::usbip::unlink_header;
using iris::usbip::usb_device;
using iris::usbip::usb_interface;
using iris::usbip::client::encode_devlist_request;
using iris::usbip::client::encode_import_request;

namespace
{
void set_cstr(std::span<char> dest, const std::string_view text) noexcept
{
    for (char& c : dest)
    {
        c = '\0';
    }
    const size_t n = text.size() < dest.size() ? text.size() : dest.size() - 1U;
    for (size_t i = 0U; i < n; ++i)
    {
        dest[i] = text[i];
    }
}
} // namespace

TEST(usbip_constants, version_port_and_opcodes)
{
    EXPECT_EQ(k_version, 0x0111U);
    EXPECT_EQ(k_tcp_port, 3240U);
    EXPECT_EQ(server::listen_port(), 3240U);
    EXPECT_EQ(k_op_req_devlist, 0x8005U);
    EXPECT_EQ(k_op_rep_devlist, 0x0005U);
    EXPECT_EQ(k_op_req_import, 0x8003U);
    EXPECT_EQ(k_op_rep_import, 0x0003U);
    EXPECT_EQ(k_cmd_submit, 0x00000001U);
    EXPECT_EQ(k_cmd_unlink, 0x00000002U);
    EXPECT_EQ(k_ret_submit, 0x00000003U);
    EXPECT_EQ(k_ret_unlink, 0x00000004U);
    EXPECT_EQ(k_header_size, 48U);
}

TEST(usbip_devlist_and_import, round_trip_management_messages)
{
    exported_device slot{};
    set_cstr(slot.device.path, "/sys/devices/pci0000:00/usb1/1-1");
    set_cstr(slot.device.busid, "1-1");
    slot.device.busnum = 1U;
    slot.device.devnum = 2U;
    slot.device.speed = 3U; // high
    slot.device.id_vendor = 0x1209U;
    slot.device.id_product = 0x0001U;
    slot.device.bcd_device = 0x0100U;
    slot.device.b_device_class = 0xEFU;
    slot.device.b_device_sub_class = 0x02U;
    slot.device.b_device_protocol = 0x01U;
    slot.device.b_configuration_value = 1U;
    slot.device.b_num_configurations = 1U;
    slot.device.b_num_interfaces = 2U;
    slot.interfaces[0] = usb_interface{0x02U, 0x02U, 0x01U, 0U};
    slot.interfaces[1] = usb_interface{0x0AU, 0x00U, 0x00U, 0U};

    server srv{};
    ASSERT_EQ(srv.export_device(slot), error::ok);

    std::array<uint8_t, 8U> req_devlist{};
    ASSERT_EQ(encode_devlist_request(req_devlist), error::ok);
    const iris::core::result<iris::usbip::op_common> req_common = decode_op_common(req_devlist);
    ASSERT_TRUE(req_common.has_value());
    EXPECT_EQ(req_common.value().version, k_version);
    EXPECT_EQ(req_common.value().code, k_op_req_devlist);

    std::array<uint8_t, 1024U> reply{};
    const iris::core::result<size_t> devlist_len = srv.handle_devlist(reply);
    ASSERT_TRUE(devlist_len.has_value());
    EXPECT_EQ(devlist_len.value(), k_op_common_size + 4U + k_usb_device_fixed_size + 2U * 4U);

    const iris::core::result<iris::usbip::op_common> rep_common =
        decode_op_common(std::span{reply}.first(k_op_common_size));
    ASSERT_TRUE(rep_common.has_value());
    EXPECT_EQ(rep_common.value().code, k_op_rep_devlist);
    EXPECT_EQ(rep_common.value().status, 0U);

    const iris::core::result<uint32_t> ndev = iris::core::load_be32(reply, 8U);
    ASSERT_TRUE(ndev.has_value());
    EXPECT_EQ(ndev.value(), 1U);

    const iris::core::result<usb_device> device =
        decode_usb_device(std::span{reply}.subspan(12U, k_usb_device_fixed_size));
    ASSERT_TRUE(device.has_value());
    EXPECT_STREQ(device.value().busid.data(), "1-1");
    EXPECT_EQ(device.value().id_vendor, 0x1209U);
    EXPECT_EQ(device.value().b_num_interfaces, 2U);

    std::array<uint8_t, 40U> req_import{};
    const char busid[] = "1-1";
    ASSERT_EQ(encode_import_request(req_import, busid), error::ok);
    const iris::core::result<iris::usbip::op_common> import_common =
        decode_op_common(std::span{req_import}.first(k_op_common_size));
    ASSERT_TRUE(import_common.has_value());
    EXPECT_EQ(import_common.value().code, k_op_req_import);

    std::array<uint8_t, 400U> import_reply{};
    const iris::core::result<size_t> import_len = srv.handle_import(req_import, import_reply);
    ASSERT_TRUE(import_len.has_value());
    EXPECT_EQ(import_len.value(), k_op_common_size + k_usb_device_fixed_size);
    EXPECT_TRUE(srv.import_active());

    const iris::core::result<iris::usbip::op_common> import_rep =
        decode_op_common(std::span{import_reply}.first(k_op_common_size));
    ASSERT_TRUE(import_rep.has_value());
    EXPECT_EQ(import_rep.value().code, k_op_rep_import);
    EXPECT_EQ(import_rep.value().status, 0U);

    // Missing busid yields status = 1.
    std::array<uint8_t, 40U> bad_import{};
    ASSERT_EQ(encode_import_request(bad_import, "9-9"), error::ok);
    server srv2{};
    ASSERT_EQ(srv2.export_device(slot), error::ok);
    const iris::core::result<size_t> bad_len = srv2.handle_import(bad_import, import_reply);
    ASSERT_TRUE(bad_len.has_value());
    EXPECT_EQ(bad_len.value(), k_op_common_size);
    const iris::core::result<iris::usbip::op_common> bad_rep =
        decode_op_common(std::span{import_reply}.first(k_op_common_size));
    ASSERT_TRUE(bad_rep.has_value());
    EXPECT_EQ(bad_rep.value().status, 1U);
    EXPECT_FALSE(srv2.import_active());
}

TEST(usbip_submit_and_unlink_urb, forty_eight_byte_headers_and_iso)
{
    submit_header cmd{};
    cmd.basic.command = k_cmd_submit;
    cmd.basic.seqnum = 0x0D05U;
    cmd.basic.devid = (1U << 16U) | 15U;
    cmd.basic.direction = k_dir_in;
    cmd.basic.ep = 1U;
    cmd.transfer_flags = 0x200U;
    cmd.transfer_buffer_length = 64U;
    cmd.start_frame = 0U;
    cmd.number_of_packets = k_iso_packet_count_none;
    cmd.interval = 4U;

    std::array<uint8_t, k_header_size> wire{};
    ASSERT_EQ(encode_submit_header(wire, cmd), error::ok);
    EXPECT_EQ(wire.size(), 48U);

    // Match the RST HID example command word layout (big-endian).
    EXPECT_EQ(wire[0], 0x00U);
    EXPECT_EQ(wire[1], 0x00U);
    EXPECT_EQ(wire[2], 0x00U);
    EXPECT_EQ(wire[3], 0x01U);

    const iris::core::result<submit_header> decoded = decode_submit_header(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().basic.seqnum, 0x0D05U);
    EXPECT_EQ(decoded.value().basic.devid, (1U << 16U) | 15U);
    EXPECT_EQ(decoded.value().transfer_buffer_length, 64U);
    EXPECT_EQ(decoded.value().number_of_packets, k_iso_packet_count_none);

    server srv{};
    std::array<uint8_t, k_header_size> ret_wire{};
    const iris::core::result<size_t> ret_len = srv.handle_cmd_submit(cmd, 0, 64U, ret_wire);
    ASSERT_TRUE(ret_len.has_value());
    EXPECT_EQ(ret_len.value(), k_header_size);
    const iris::core::result<submit_header> ret = decode_submit_header(ret_wire);
    ASSERT_TRUE(ret.has_value());
    EXPECT_EQ(ret.value().basic.command, k_ret_submit);
    EXPECT_EQ(ret.value().basic.seqnum, cmd.basic.seqnum);
    EXPECT_EQ(ret.value().basic.devid, 0U);
    EXPECT_EQ(ret.value().transfer_flags, 0U); // status
    EXPECT_EQ(ret.value().transfer_buffer_length, 64U);

    unlink_header unlink{};
    unlink.basic.command = k_cmd_unlink;
    unlink.basic.seqnum = 0x0D06U;
    unlink.unlink_seqnum = 0x0D05U;
    std::array<uint8_t, k_header_size> unlink_wire{};
    ASSERT_EQ(encode_unlink_header(unlink_wire, unlink), error::ok);
    const iris::core::result<unlink_header> unlink_decoded = decode_unlink_header(unlink_wire);
    ASSERT_TRUE(unlink_decoded.has_value());
    EXPECT_EQ(unlink_decoded.value().unlink_seqnum, 0x0D05U);

    const iris::core::result<size_t> unlink_ret_len = srv.handle_cmd_unlink(unlink, true, ret_wire);
    ASSERT_TRUE(unlink_ret_len.has_value());
    const iris::core::result<unlink_header> unlink_ret = decode_unlink_header(ret_wire);
    ASSERT_TRUE(unlink_ret.has_value());
    EXPECT_EQ(unlink_ret.value().basic.command, k_ret_unlink);
    EXPECT_EQ(static_cast<int32_t>(unlink_ret.value().unlink_seqnum), -104);

    // Best-effort iso_packet_descriptor array (kernel uapi layout).
    std::array<iso_packet_descriptor, 2U> iso{{
        iso_packet_descriptor{0U, 512U, 512U, 0U},
        iso_packet_descriptor{512U, 512U, 256U, 0U},
    }};
    std::array<uint8_t, 2U * k_iso_packet_descriptor_size> iso_wire{};
    ASSERT_EQ(encode_iso_packet_descriptors(iso_wire, iso), error::ok);
    const iris::core::result<iso_packet_descriptor> one =
        decode_iso_packet_descriptor(std::span{iso_wire}.first(16U));
    ASSERT_TRUE(one.has_value());
    EXPECT_EQ(one.value().offset, 0U);
    EXPECT_EQ(one.value().length, 512U);
    EXPECT_EQ(one.value().actual_length, 512U);

    iso_packet_descriptor round{};
    ASSERT_EQ(encode_iso_packet_descriptor(iso_wire, iso[1]), error::ok);
    const iris::core::result<iso_packet_descriptor> two = decode_iso_packet_descriptor(iso_wire);
    ASSERT_TRUE(two.has_value());
    round = two.value();
    EXPECT_EQ(round.offset, 512U);
    EXPECT_EQ(round.actual_length, 256U);
}

TEST(usbip_codec, truncated_headers_fail)
{
    std::array<uint8_t, 7U> too_small{};
    EXPECT_EQ(encode_op_req_devlist(too_small), error::invalid_length);
    EXPECT_FALSE(decode_op_common(too_small).has_value());

    std::array<uint8_t, 47U> short_header{};
    submit_header cmd{};
    cmd.basic.command = k_cmd_submit;
    EXPECT_EQ(encode_submit_header(short_header, cmd), error::invalid_length);
}

// ── LINUX-USBIP validation and session regressions ─────────────
TEST(UsbipRemediation, ImportValidationAndPadding)
{
    using namespace iris::usbip;
    std::array<uint8_t, 40> request{};
    ASSERT_EQ(encode_op_req_import(request, "1-1"), error::ok);
    request[0] ^= 1;
    EXPECT_FALSE(decode_op_req_import_busid(request));
    request[0] ^= 1;
    request[7] = 1;
    EXPECT_FALSE(decode_op_req_import_busid(request));
    request[7] = 0;
    for (size_t i = 8; i < 40; ++i)
    {
        request[i] = 'x';
    }
    EXPECT_FALSE(decode_op_req_import_busid(request));
    std::array<char, 33> long_id{};
    long_id.fill('x');
    long_id[32] = 0;
    EXPECT_EQ(encode_op_req_import(request, long_id), error::invalid_argument);
    const std::array<char, 3> unterminated{'1', '-', '1'};
    EXPECT_EQ(encode_op_req_import(request, unterminated), error::invalid_argument);
    submit_header ret;
    ret.basic.command = k_ret_submit;
    ret.setup.fill(0xFF);
    std::array<uint8_t, 48> wire{};
    ASSERT_EQ(encode_submit_header(wire, ret), error::ok);
    for (size_t i = 40; i < 48; ++i)
    {
        EXPECT_EQ(wire[i], 0);
    }
    ret.basic.command = 99;
    EXPECT_EQ(encode_submit_header(wire, ret), error::malformed);
    wire[3] = 99;
    EXPECT_FALSE(decode_submit_header(wire));
    EXPECT_FALSE(decode_unlink_header(wire));
}
TEST(UsbipRemediation, PendingUnlinkAndSessionPreservation)
{
    using namespace iris::usbip;
    server srv;
    exported_device device;
    device.device.busid = {'1', '-', '1', 0};
    ASSERT_EQ(srv.export_device(device), error::ok);
    std::array<uint8_t, 40> request{};
    std::array<uint8_t, 400> reply{};
    EXPECT_EQ(srv.register_pending_urb(1), error::invalid_state);
    ASSERT_EQ(encode_op_req_import(request, device.device.busid), error::ok);
    ASSERT_TRUE(srv.handle_import(request, reply));
    ASSERT_TRUE(srv.is_imported());
    ASSERT_TRUE(srv.handle_import(request, reply));
    EXPECT_EQ(decode_op_common(reply).value().status, 1);
    EXPECT_TRUE(srv.is_imported());
    ASSERT_EQ(encode_op_req_import(request, "missing"), error::ok);
    ASSERT_TRUE(srv.handle_import(request, reply));
    EXPECT_TRUE(srv.is_imported());
    EXPECT_EQ(srv.imported_busid()[0], '1');
    for (uint32_t i = 0; i < 16; ++i)
    {
        ASSERT_EQ(srv.register_pending_urb(i), error::ok);
    }
    EXPECT_EQ(srv.register_pending_urb(0), error::already_exists);
    EXPECT_EQ(srv.register_pending_urb(16), error::table_full);
    unlink_header unlink;
    unlink.basic.command = k_cmd_unlink;
    unlink.basic.seqnum = 30;
    unlink.unlink_seqnum = 4;
    ASSERT_TRUE(srv.handle_cmd_unlink(unlink, reply));
    EXPECT_EQ(static_cast<int32_t>(decode_unlink_header(reply).value().unlink_seqnum), -104);
    ASSERT_TRUE(srv.complete_urb(4, 0, 18, reply));
    EXPECT_EQ(srv.complete_urb(4, 0, 18, reply).value(), 0);
    ASSERT_TRUE(srv.handle_cmd_unlink(unlink, reply));
    EXPECT_EQ(decode_unlink_header(reply).value().unlink_seqnum, 0);
    EXPECT_EQ(srv.complete_urb(5, 0, 18, reply).value(), 48);
    EXPECT_EQ(srv.complete_urb(5, 0, 18, reply).value(), 0);
    srv.disconnect();
    EXPECT_FALSE(srv.is_imported());
    EXPECT_TRUE(srv.imported_busid().empty());
    ASSERT_EQ(encode_op_req_import(request, device.device.busid), error::ok);
    ASSERT_TRUE(srv.handle_import(request, reply));
    EXPECT_EQ(srv.register_pending_urb(0), error::ok);
    srv.reset();
    EXPECT_FALSE(srv.is_imported());
}

TEST(UsbipRemediation, FailedReplyPreservesPendingUrb)
{
    using namespace iris::usbip;
    server srv;
    exported_device device;
    device.device.busid = {'1', '-', '1', 0};
    ASSERT_EQ(srv.export_device(device), error::ok);
    std::array<uint8_t, 40> request{};
    std::array<uint8_t, 400> reply{};
    ASSERT_EQ(encode_op_req_import(request, device.device.busid), error::ok);
    ASSERT_TRUE(srv.handle_import(request, reply));
    ASSERT_EQ(srv.register_pending_urb(9), error::ok);
    EXPECT_FALSE(srv.complete_urb(9, 0, 0, std::span<uint8_t>{reply}.first(47)));
    unlink_header unlink;
    unlink.basic.command = k_cmd_unlink;
    unlink.unlink_seqnum = 9;
    EXPECT_FALSE(srv.handle_cmd_unlink(unlink, std::span<uint8_t>{reply}.first(47)));
    EXPECT_EQ(srv.complete_urb(9, 0, 0, reply).value(), 48);
    EXPECT_EQ(srv.complete_urb(9, 0, 0, reply).value(), 0);
}
