// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Class, vendor, and interface-owned standard requests routed to control_handler by recipient
// (control_handler.hpp). USB-2.0 §9.2.6.5 / §9.7.3 class requests, Table 9-2 (p.248) type and
// recipient fields, Figures 9-2/9-3 (p.249) wIndex layouts.

#include "device_test_fixture.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace iris::device::test
{
namespace
{

using routing = device_stack_test;

constexpr uint8_t k_hid_get_descriptor_report = 0x22U; // descriptor type, class defined

// ── device recipient ─────────────────────────────────────────

TEST_F(routing, vendor_device_in_request_reaches_device_handler)
{
    recording_handler handler{};
    handler.reply = {0xDEU, 0xADU, 0xBEU};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    const std::vector<uint8_t> bytes = read(k_in_device | k_type_vendor, 0x42U, 7U, 9U, 10U);
    EXPECT_EQ(bytes, (std::vector<uint8_t>{0xDEU, 0xADU, 0xBEU}));
    EXPECT_EQ(handler.data_size, 10U);
    EXPECT_EQ(handler.last_setup.w_value, 7U);
    EXPECT_EQ(handler.last_setup.w_index, 9U);
}

TEST_F(routing, class_device_request_reaches_device_handler)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    no_data(k_out_device | k_type_class, 0x01U, 0U, 0U);
    EXPECT_EQ(handler.calls, 1U);
    EXPECT_TRUE(handler.received.empty());
}

TEST_F(routing, device_request_is_routed_in_default_state)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_default();
    no_data(k_out_device | k_type_vendor, 0x01U, 0U, 0U);
    EXPECT_EQ(handler.calls, 1U);
}

TEST_F(routing, device_request_without_device_handler_stalls)
{
    recording_handler iface{};
    ASSERT_EQ(stack.register_interface_handler(0U, iface), error::ok);
    to_configured();
    expect_stall(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 4U);
    EXPECT_EQ(iface.calls, 0U);
}

TEST_F(routing, handler_buffer_is_clipped_to_ep0_capacity)
{
    // control_handler.hpp: data is min(wLength, buffer capacity).
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 1000U);
    EXPECT_EQ(handler.data_size, 256U);
}

TEST_F(routing, handler_error_stalls)
{
    // §8.5.3.4 (p.228): a request the device cannot complete -> protocol STALL.
    recording_handler handler{};
    handler.reply_error = error::unsupported;
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    expect_stall(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 4U);
    expect_stall(k_out_device | k_type_vendor, 0x43U, 0U, 0U, 0U);
}

TEST_F(routing, handler_claiming_more_than_buffer_stalls)
{
    recording_handler handler{};
    handler.reply_length_override = size_t{11U};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    expect_stall(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 10U);
}

TEST_F(routing, handler_reply_shorter_than_wlength_on_packet_boundary_sends_zlp)
{
    // §5.5.3 (p.39) applies to class and vendor replies as well.
    recording_handler handler{};
    handler.reply = std::vector<uint8_t>(64U, 0x77U);
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 100U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 64U), error::ok);
    poll();
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
}

TEST_F(routing, handler_empty_reply_is_zero_length_data_stage)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    const std::vector<uint8_t> bytes = read(k_in_device | k_type_vendor, 0x42U, 0U, 0U, 8U);
    EXPECT_TRUE(bytes.empty());
}

// ── interface recipient ──────────────────────────────────────

TEST_F(routing, class_interface_request_reaches_owner_by_index_low_byte)
{
    recording_handler zero{};
    recording_handler one{};
    one.reply = {5U};
    ASSERT_EQ(stack.register_interface_handler(0U, zero), error::ok);
    ASSERT_EQ(stack.register_interface_handler(1U, one), error::ok);
    to_configured();
    // wIndex[15:8] is class defined (for example an audio entity ID) and is passed through.
    EXPECT_EQ(read(k_in_interface | k_type_class, 0x81U, 0x0100U, 0x0301U, 1U),
              std::vector<uint8_t>{5U});
    EXPECT_EQ(one.calls, 1U);
    EXPECT_EQ(zero.calls, 0U);
    EXPECT_EQ(one.last_setup.w_index, 0x0301U);
}

TEST_F(routing, class_interface_write_delivers_data_to_owner)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    write(k_out_interface | k_type_class, 0x20U, 0U, 0U, {0x80U, 0x25U, 0U, 0U, 0U, 0U, 8U});
    ASSERT_EQ(handler.received.size(), 7U);
    EXPECT_EQ(handler.received[1], 0x25U);
}

TEST_F(routing, interface_request_without_owner_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_in_interface | k_type_class, 0x81U, 0U, 1U, 1U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, interface_request_for_interface_outside_configuration_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(3U, handler), error::ok);
    to_configured();
    expect_stall(k_in_interface | k_type_class, 0x81U, 0U, 3U, 1U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, interface_request_before_configuration_stalls)
{
    // Interfaces exist only in the Configured state (§9.1.1.5).
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_address();
    expect_stall(k_in_interface | k_type_class, 0x81U, 0U, 0U, 1U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, standard_interface_get_descriptor_goes_to_owner)
{
    // control_handler.hpp: e.g. HID GET_DESCRIPTOR(Report) addressed to an interface.
    recording_handler handler{};
    handler.reply = {0x05U, 0x01U, 0x09U, 0x02U};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    const std::vector<uint8_t> bytes =
        read(k_in_interface, k_get_descriptor, descriptor_value(k_hid_get_descriptor_report, 0U),
             0U, 64U);
    EXPECT_EQ(bytes.size(), 4U);
    EXPECT_EQ(handler.last_setup.b_request, k_get_descriptor);
}

TEST_F(routing, standard_interface_get_descriptor_without_owner_stalls)
{
    to_configured();
    expect_stall(k_in_interface, k_get_descriptor,
                 descriptor_value(k_hid_get_descriptor_report, 0U), 0U, 64U);
}

TEST_F(routing, standard_interface_get_descriptor_with_reserved_index_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_in_interface, k_get_descriptor,
                 descriptor_value(k_hid_get_descriptor_report, 0U), 0x0100U, 64U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, standard_interface_set_descriptor_goes_to_owner)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    write(k_out_interface, k_set_descriptor, descriptor_value(k_hid_get_descriptor_report, 0U), 1U,
          {1U, 2U});
    EXPECT_EQ(handler.calls, 1U);
}

TEST_F(routing, undefined_standard_interface_request_goes_to_owner)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    no_data(k_out_interface, 0x30U, 0U, 0U);
    EXPECT_EQ(handler.calls, 1U);
}

TEST_F(routing, defined_standard_request_to_interface_is_not_routed)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_out_interface, k_set_address, 5U, 0U, 0U);
    expect_stall(k_in_interface, k_get_configuration, 0U, 0U, 1U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, one_handler_may_own_several_interfaces)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    no_data(k_out_interface | k_type_class, 0x22U, 0U, 0U);
    no_data(k_out_interface | k_type_class, 0x22U, 0U, 1U);
    EXPECT_EQ(handler.calls, 2U);
    EXPECT_EQ(handler.configurations.size(), 1U);
}

// ── endpoint recipient ───────────────────────────────────────

TEST_F(routing, class_endpoint_request_reaches_interface_owning_endpoint)
{
    recording_handler zero{};
    recording_handler one{};
    ASSERT_EQ(stack.register_interface_handler(0U, zero), error::ok);
    ASSERT_EQ(stack.register_interface_handler(1U, one), error::ok);
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    no_data(k_out_endpoint | k_type_class, 0x01U, 0x0100U, k_ep2_out.raw());
    EXPECT_EQ(one.calls, 1U);
    no_data(k_out_endpoint | k_type_class, 0x01U, 0x0100U, k_ep1_in.raw());
    EXPECT_EQ(zero.calls, 1U);
}

TEST_F(routing, endpoint_request_for_closed_endpoint_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    expect_stall(k_out_endpoint | k_type_class, 0x01U, 0U, k_ep2_out.raw(), 0U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, endpoint_request_for_endpoint_zero_or_reserved_bits_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_out_endpoint | k_type_class, 0x01U, 0U, 0x00U, 0U);
    expect_stall(k_out_endpoint | k_type_class, 0x01U, 0U, 0x91U, 0U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(routing, endpoint_request_without_owner_handler_stalls)
{
    to_configured();
    expect_stall(k_out_endpoint | k_type_vendor, 0x01U, 0U, k_ep1_in.raw(), 0U);
}

TEST_F(routing, endpoint_request_before_configuration_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_address();
    expect_stall(k_out_endpoint | k_type_class, 0x01U, 0U, k_ep1_in.raw(), 0U);
}

// ── other and reserved recipients ────────────────────────────

TEST_F(routing, other_and_reserved_recipients_stall)
{
    // Table 9-2: recipient 3 = Other, 4..31 reserved; no handler owns them.
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_in_device | k_type_class | 0x03U, 0x00U, 0U, 1U, 4U);
    expect_stall(k_out_device | k_type_vendor | 0x04U, 0x00U, 0U, 0U, 0U);
    expect_stall(k_out_device | k_type_vendor | 0x1FU, 0x00U, 0U, 0U, 0U);
    EXPECT_EQ(handler.calls, 0U);
}

} // namespace
} // namespace iris::device::test
