// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Control transfers through the device stack: USB-2.0 §5.5.3 (p.39), §5.5.5 (p.43),
// §8.5.3 (p.225-228), §9.3.5 (p.249), §9.2.7 (p.247).

#include "device_test_fixture.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace iris::device::test
{
namespace
{

using control = device_stack_test;

// ── truncation and short packets (§9.3.5, §5.5.3) ───────────

TEST_F(control, in_data_is_truncated_to_wlength)
{
    // §9.3.5: a device must never return more data than wLength; §9.4.3: initial bytes only.
    to_default();
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 8U);
    ASSERT_EQ(bytes.size(), 8U);
    EXPECT_EQ(bytes[7], 64U);
}

TEST_F(control, short_descriptor_ends_with_short_packet_and_no_zlp)
{
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 64U);
    EXPECT_EQ(dcd.pending_buffer(k_ep0_in).size(), 18U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 18U), error::ok);
    poll();
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::status_out);
}

TEST_F(control, exact_multiple_of_max_packet_below_wlength_sends_zlp)
{
    // §8.5.3.2 (p.228): exact multiple of wMaxPacketSize -> zero-length packet.
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 1U), 0U, 255U);
    ASSERT_EQ(dcd.pending_buffer(k_ep0_in).size(), 64U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 64U), error::ok);
    poll();
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_out, 0U), error::ok);
    poll();
    EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
}

TEST_F(control, exact_multiple_with_small_ep0_sends_zlp)
{
    descriptors.device = k_device_descriptor_mps8;
    to_default(speed::full);
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 4U), 0U, 32U);
    ASSERT_EQ(dcd.pending_buffer(k_ep0_in).size(), 16U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 16U), error::ok);
    poll();
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
}

TEST_F(control, exact_multiple_equal_to_wlength_sends_no_zlp)
{
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 1U), 0U, 64U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 64U), error::ok);
    poll();
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
}

TEST_F(control, multi_packet_read_is_one_submission)
{
    // §8.5.3: the controller splits the Data stage into max-packet transactions.
    to_default();
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 2U), 0U, 255U);
    ASSERT_EQ(bytes.size(), 130U);
    EXPECT_EQ(bytes[0], 0x20U);
    EXPECT_EQ(bytes[129], static_cast<uint8_t>(0x20U + 129U));
}

TEST_F(control, read_larger_than_ep0_buffer_stalls)
{
    // Ep0BufferSize is 256; a 300-byte answer requested in full cannot be sent unclipped.
    to_default();
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 3U), 0U,
                 300U);
}

TEST_F(control, read_clipped_by_wlength_within_buffer_succeeds)
{
    to_default();
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 3U), 0U, 200U);
    EXPECT_EQ(bytes.size(), 200U);
}

TEST_F(control, zero_wlength_get_descriptor_has_no_data_stage)
{
    // §9.3.5: wLength zero means there is no Data stage; the status is an IN.
    to_default();
    no_data(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U);
}

TEST_F(control, status_out_before_data_completion_finishes_transfer)
{
    // §8.5.3.3 (p.228).
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_out, 0U), error::ok);
    poll();
    EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
}

// ── SETUP aborts the previous transfer (§5.5.5) ─────────────

TEST_F(control, new_setup_mid_data_stage_aborts_old_transfer)
{
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 2U), 0U, 255U);
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    ASSERT_EQ(bytes.size(), 18U);
    EXPECT_EQ(bytes[1], k_desc_device);
}

TEST_F(control, new_setup_mid_zlp_aborts_old_transfer)
{
    to_default();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 1U), 0U, 255U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 64U), error::ok);
    poll();
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    no_data(k_out_device, k_set_address, 3U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
}

TEST_F(control, new_setup_mid_status_aborts_set_address)
{
    // The aborted SET_ADDRESS never commits; the new request is served normally.
    to_default();
    send_setup(k_out_device, k_set_address, 9U, 0U, 0U);
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    EXPECT_EQ(bytes.size(), 18U);
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(dcd.address(), 0U);
}

TEST_F(control, new_setup_mid_write_drops_partial_request)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x01U, 0U, 0U, 8U);
    ASSERT_TRUE(dcd.has_pending(k_ep0_out));
    no_data(k_out_device | k_type_vendor, 0x02U, 0U, 0U);
    ASSERT_EQ(handler.calls, 1U);
    EXPECT_EQ(handler.last_setup.b_request, 0x02U);
}

TEST_F(control, setup_after_stall_recovers)
{
    // §8.5.3.4 (p.228): the protocol STALL lasts until the next SETUP.
    to_default();
    expect_stall(k_in_device, 0xFFU, 0U, 0U, 2U);
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    EXPECT_EQ(bytes.size(), 18U);
}

// ── host-to-device data stage ────────────────────────────────

TEST_F(control, write_delivers_exactly_wlength_bytes_to_handler)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    write(k_out_device | k_type_vendor, 0x33U, 0x1234U, 0U, {1U, 2U, 3U, 4U, 5U});
    ASSERT_EQ(handler.calls, 1U);
    ASSERT_EQ(handler.received.size(), 5U);
    EXPECT_EQ(handler.received[0], 1U);
    EXPECT_EQ(handler.received[4], 5U);
    EXPECT_EQ(handler.last_setup.w_value, 0x1234U);
}

TEST_F(control, handler_is_not_called_before_data_arrives)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 3U);
    EXPECT_EQ(handler.calls, 0U);
    EXPECT_EQ(dcd.pending_buffer(k_ep0_out).size(), 3U);
}

TEST_F(control, short_write_data_stage_stalls_without_calling_handler)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 4U);
    const std::vector<uint8_t> payload{1U, 2U};
    ASSERT_EQ(dcd.complete_out_transfer(k_ep0_out, payload), error::ok);
    poll();
    EXPECT_EQ(handler.calls, 0U);
    EXPECT_TRUE(ep0_stalled());
}

TEST_F(control, write_refused_by_handler_stalls_status)
{
    recording_handler handler{};
    handler.reply_error = error::unsupported;
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 2U);
    const std::vector<uint8_t> payload{1U, 2U};
    ASSERT_EQ(dcd.complete_out_transfer(k_ep0_out, payload), error::ok);
    poll();
    EXPECT_EQ(handler.calls, 1U);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
}

TEST_F(control, write_longer_than_ep0_buffer_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    expect_stall(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 257U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(control, write_of_full_ep0_buffer_succeeds)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    write(k_out_device | k_type_vendor, 0x33U, 0U, 0U, std::vector<uint8_t>(256U, 0x5AU));
    EXPECT_EQ(handler.received.size(), 256U);
}

TEST_F(control, write_without_handler_stalls_before_data_stage)
{
    // §9.2.7 (p.247): STALL at the earliest Data stage transaction is preferred.
    to_address();
    expect_stall(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 4U);
}

TEST_F(control, write_data_stage_failure_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 4U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_out, 0U, transfer_status::failed), error::ok);
    poll();
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(handler.calls, 0U);
}

// ── controller failures in the control pipe ─────────────────

TEST_F(control, data_submit_failure_stalls_and_reports)
{
    to_default();
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_in_device, k_get_descriptor,
                                            descriptor_value(k_desc_device, 0U), 0U, 18U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
}

TEST_F(control, status_submit_failure_stalls_and_reports)
{
    to_default();
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_device, k_set_address, 4U, 0U, 0U}), error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
}

TEST_F(control, write_status_submit_failure_stalls_and_reports)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x33U, 0U, 0U, 1U);
    const std::vector<uint8_t> payload{9U};
    ASSERT_EQ(dcd.complete_out_transfer(k_ep0_out, payload), error::ok);
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
}

TEST_F(control, stall_failure_is_reported)
{
    to_default();
    dcd.fail_next(dcd_method::stall_endpoint, error::io_error);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_in_device, 0xFEU, 0U, 0U, 1U}), error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
}

TEST_F(control, failed_status_stage_stalls_and_skips_post_status_action)
{
    to_default();
    send_setup(k_out_device, k_set_address, 4U, 0U, 0U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U, transfer_status::failed), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_TRUE(ep0_stalled());
}

TEST_F(control, reserved_request_type_stalls)
{
    // Table 9-2: type 3 is reserved.
    to_address();
    expect_stall(k_in_device | k_type_reserved, 0U, 0U, 0U, 2U);
    expect_stall(k_out_device | k_type_reserved, 0U, 0U, 0U, 0U);
}

TEST_F(control, reserved_request_type_with_out_data_stalls_before_handler)
{
    // Reserved OUT with a Data stage must STALL at SETUP time; a device handler must not run.
    recording_handler device_handler{};
    ASSERT_EQ(stack.register_device_handler(device_handler), error::ok);
    to_address();
    expect_stall(k_out_device | k_type_reserved, 0x10U, 0U, 0U, 1U);
    EXPECT_EQ(device_handler.calls, 0U);
    EXPECT_FALSE(dcd.has_pending(k_ep0_out));
}

} // namespace
} // namespace iris::device::test
