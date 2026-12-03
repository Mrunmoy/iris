// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Standard device requests: USB-2.0 §9.4 (p.250-260), Table 9-3 (p.250), Request Error
// §9.2.7 (p.247). "Policy" marks cases the specification leaves unspecified; those document
// iris' choice (see device_stack_core), not a requirement.

#include "device_test_fixture.hpp"

#include <gtest/gtest.h>

#include <vector>

namespace iris::device::test
{
namespace
{

using standard = device_stack_test;

// ── GET_STATUS (§9.4.5, p.254-256) ──────────────────────────

TEST_F(standard, get_status_device_in_address_reports_bus_powered_wakeup_off)
{
    to_address();
    const std::vector<uint8_t> bytes = read(k_in_device, k_get_status, 0U, 0U, 2U);
    ASSERT_EQ(bytes.size(), 2U);
    EXPECT_EQ(le16(bytes), 0x0000U);
}

TEST_F(standard, get_status_device_reports_self_powered_d0)
{
    // Figure 9-4 (p.255): D0 Self Powered.
    descriptors.is_self_powered = true;
    to_configured();
    EXPECT_EQ(le16(read(k_in_device, k_get_status, 0U, 0U, 2U)), 0x0001U);
}

TEST_F(standard, get_status_device_reports_remote_wakeup_d1)
{
    // Figure 9-4: D1 Remote Wakeup, modified by SET/CLEAR_FEATURE(DEVICE_REMOTE_WAKEUP).
    to_configured();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    EXPECT_EQ(le16(read(k_in_device, k_get_status, 0U, 0U, 2U)), 0x0002U);
    no_data(k_out_device, k_clear_feature, k_device_remote_wakeup, 0U);
    EXPECT_EQ(le16(read(k_in_device, k_get_status, 0U, 0U, 2U)), 0x0000U);
}

TEST_F(standard, get_status_device_in_default_answers_policy)
{
    // Default state behaviour is not specified; iris answers as in the Address state.
    to_default();
    EXPECT_EQ(le16(read(k_in_device, k_get_status, 0U, 0U, 2U)), 0x0000U);
}

TEST_F(standard, get_status_interface_in_address_is_request_error)
{
    // §9.4.5 Address state: an interface -> Request Error.
    to_address();
    expect_stall(k_in_interface, k_get_status, 0U, 0U, 2U);
}

TEST_F(standard, get_status_interface_in_configured_is_zero)
{
    // Figure 9-5 (p.255): all bits reserved.
    to_configured();
    EXPECT_EQ(le16(read(k_in_interface, k_get_status, 0U, 1U, 2U)), 0x0000U);
}

TEST_F(standard, get_status_missing_interface_is_request_error)
{
    to_configured();
    expect_stall(k_in_interface, k_get_status, 0U, 2U, 2U);
    expect_stall(k_in_interface, k_get_status, 0U, 0x0100U, 2U); // Figure 9-3 reserved bits
}

TEST_F(standard, get_status_endpoint_zero_in_address_is_zero)
{
    // §9.4.5 Address state: endpoint zero is allowed; §9.4.5 Halt on EP0 not implemented.
    to_address();
    EXPECT_EQ(le16(read(k_in_endpoint, k_get_status, 0U, 0x00U, 2U)), 0x0000U);
    // §9.3.4 (p.249): the device may accept either direction bit for the control pipe.
    EXPECT_EQ(le16(read(k_in_endpoint, k_get_status, 0U, 0x80U, 2U)), 0x0000U);
}

TEST_F(standard, get_status_other_endpoint_in_address_is_request_error)
{
    to_address();
    expect_stall(k_in_endpoint, k_get_status, 0U, k_ep1_in.raw(), 2U);
}

TEST_F(standard, get_status_endpoint_reports_halt_d0)
{
    // Figure 9-6 (p.256): D0 Halt.
    to_configured();
    EXPECT_EQ(le16(read(k_in_endpoint, k_get_status, 0U, k_ep1_in.raw(), 2U)), 0x0000U);
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw());
    EXPECT_EQ(le16(read(k_in_endpoint, k_get_status, 0U, k_ep1_in.raw(), 2U)), 0x0001U);
}

TEST_F(standard, get_status_missing_endpoint_is_request_error)
{
    to_configured();
    expect_stall(k_in_endpoint, k_get_status, 0U, k_ep2_out.raw(), 2U);
    expect_stall(k_in_endpoint, k_get_status, 0U, 0x01U, 2U); // EP1 OUT is not in config 1
}

TEST_F(standard, get_status_endpoint_with_reserved_index_bits_is_request_error)
{
    // Figure 9-2 (p.249): D6..4 and D15..8 are reserved.
    to_configured();
    expect_stall(k_in_endpoint, k_get_status, 0U, 0x0091U, 2U);
    expect_stall(k_in_endpoint, k_get_status, 0U, 0x0181U, 2U);
}

TEST_F(standard, get_status_with_invalid_shape_stalls)
{
    // Policy: wValue, wLength, or device wIndex other than Table 9-3 are not specified.
    to_configured();
    expect_stall(k_in_device, k_get_status, 1U, 0U, 2U);
    expect_stall(k_in_device, k_get_status, 0U, 1U, 2U);
    expect_stall(k_in_device, k_get_status, 0U, 0U, 1U);
    expect_stall(k_in_device, k_get_status, 0U, 0U, 4U);
    expect_stall(k_in_device, k_get_status, 0U, 0U, 0U);
    expect_stall(k_out_device, k_get_status, 0U, 0U, 2U);
    expect_stall(k_in_device | 0x03U, k_get_status, 0U, 0U, 2U); // recipient Other
    expect_stall(k_in_device | 0x1FU, k_get_status, 0U, 0U, 2U); // reserved recipient
}

// ── CLEAR_FEATURE / SET_FEATURE: device (§9.4.1, §9.4.9) ────

TEST_F(standard, remote_wakeup_set_and_clear_in_address)
{
    to_address();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    EXPECT_TRUE(stack.remote_wakeup_enabled());
    no_data(k_out_device, k_clear_feature, k_device_remote_wakeup, 0U);
    EXPECT_FALSE(stack.remote_wakeup_enabled());
}

TEST_F(standard, remote_wakeup_set_in_configured)
{
    to_configured();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    EXPECT_TRUE(stack.remote_wakeup_enabled());
}

TEST_F(standard, remote_wakeup_in_default_answers_policy)
{
    to_default();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    EXPECT_TRUE(stack.remote_wakeup_enabled());
}

TEST_F(standard, remote_wakeup_unsupported_by_configuration_is_request_error)
{
    // §9.4.9 (p.258): a feature that cannot be set -> STALL; §9.2.5.2 bmAttributes D5.
    descriptors.supports_remote_wakeup = false;
    to_configured();
    expect_stall(k_out_device, k_set_feature, k_device_remote_wakeup, 0U, 0U);
    expect_stall(k_out_device, k_clear_feature, k_device_remote_wakeup, 0U, 0U);
    EXPECT_FALSE(stack.remote_wakeup_enabled());
}

TEST_F(standard, remote_wakeup_unsupported_by_controller_is_request_error)
{
    test_dcd plain{pal::dcd_capabilities{speed::high, 16U, false, false}};
    test_stack other{plain, descriptors};
    ASSERT_EQ(other.start(), error::ok);
    ASSERT_EQ(plain.inject_bus_reset(speed::high), error::ok);
    ASSERT_EQ(other.poll(), error::ok);
    ASSERT_EQ(plain.inject_setup(
                  setup_packet{k_out_device, k_set_feature, k_device_remote_wakeup, 0U, 0U}),
              error::ok);
    ASSERT_EQ(other.poll(), error::ok);
    EXPECT_TRUE(plain.is_stalled(k_ep0_in));
    EXPECT_FALSE(other.remote_wakeup_enabled());
}

TEST_F(standard, device_feature_with_invalid_shape_stalls)
{
    to_address();
    expect_stall(k_out_device, k_set_feature, k_device_remote_wakeup, 1U, 0U);
    expect_stall(k_out_device, k_set_feature, k_device_remote_wakeup, 0U, 2U);
    expect_stall(k_out_device, k_clear_feature, k_device_remote_wakeup, 0x0100U, 0U);
}

TEST_F(standard, unknown_device_feature_is_request_error)
{
    // §9.4.1 / §9.4.9: a feature that does not exist -> Request Error.
    to_address();
    expect_stall(k_out_device, k_set_feature, 7U, 0U, 0U);
    expect_stall(k_out_device, k_clear_feature, 7U, 0U, 0U);
    expect_stall(k_out_device, k_set_feature, k_endpoint_halt, 0U, 0U); // endpoint selector
}

// ── TEST_MODE (§9.4.9, Table 9-7, p.258-259) ────────────────

TEST_F(standard, test_mode_in_default_enters_after_status_stage)
{
    // §9.4.9: transition must not happen until after the status stage; must be accepted in
    // the Default state.
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default(speed::high);
    send_setup(k_out_device, k_set_feature, k_test_mode, 0x0100U, 0U);
    ASSERT_FALSE(ep0_stalled());
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(listener.test_modes.empty());
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    EXPECT_EQ(stack.poll(), error::unsupported);
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, test_mode_accepted_in_address_and_configured)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_address();
    no_data(k_out_device, k_set_feature, k_test_mode, 0x0200U, error::unsupported);
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    no_data(k_out_device, k_set_feature, k_test_mode, 0x0500U, error::unsupported);
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, test_mode_vendor_selector_is_offered_to_listener)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    no_data(k_out_device, k_set_feature, k_test_mode, 0xC000U, error::unsupported);
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, test_mode_otg_eh_selectors_are_offered_to_listener)
{
    // USB-CH9-006 / TEST_MODE ECN: selectors 06h and 07h are allocated for OTG/EH.
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    no_data(k_out_device, k_set_feature, k_test_mode, 0x0600U, error::unsupported);
    no_data(k_out_device, k_set_feature, k_test_mode, 0x0700U, error::unsupported);
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, test_mode_reserved_selectors_are_request_error)
{
    // §9.4.9: an invalid test selector -> Request Error (unallocated Table 9-7 values).
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0000U, 0U);
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0xBF00U, 0U);
    EXPECT_EQ(listener.test_mode_queries, 0U);
}

TEST_F(standard, test_mode_refused_by_listener_is_request_error)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0400U, 0U);
    listener.supports_test_mode = false;
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0100U, 0U);
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, test_mode_without_listener_is_request_error)
{
    to_default();
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0100U, 0U);
}

TEST_F(standard, test_mode_at_full_speed_is_request_error)
{
    // §9.4.9: TEST_MODE is required in the high-speed device states only.
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default(speed::full);
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0100U, 0U);
}

TEST_F(standard, test_mode_with_nonzero_low_index_byte_is_request_error)
{
    // §9.4.9 (p.259): the lower byte of wIndex must be zero.
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    expect_stall(k_out_device, k_set_feature, k_test_mode, 0x0101U, 0U);
    expect_stall(k_out_interface, k_set_feature, k_test_mode, 0x0100U, 0U);
}

TEST_F(standard, test_mode_cannot_be_cleared)
{
    // §9.4.1 (p.252): Test_Mode cannot be cleared by ClearFeature().
    recording_listener listener{};
    stack.set_listener(&listener);
    to_address();
    expect_stall(k_out_device, k_clear_feature, k_test_mode, 0x0100U, 0U);
}

TEST_F(standard, test_mode_not_entered_when_status_is_aborted)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_default();
    send_setup(k_out_device, k_set_feature, k_test_mode, 0x0300U, 0U);
    bus_reset();
    EXPECT_TRUE(listener.test_modes.empty());
}

TEST_F(standard, endpoint_zero_halt_in_default_answers_policy)
{
    // Policy: Default answers endpoint-zero halt like the Address state.
    to_default();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, 0U);
}

// ── CLEAR_FEATURE / SET_FEATURE: interface ───────────────────

TEST_F(standard, interface_features_do_not_exist)
{
    // Table 9-6 (p.252) defines no interface feature selector -> Request Error.
    to_configured();
    expect_stall(k_out_interface, k_set_feature, 0U, 0U, 0U);
    expect_stall(k_out_interface, k_clear_feature, 0U, 0U, 0U);
}

TEST_F(standard, interface_feature_in_address_is_request_error)
{
    to_address();
    expect_stall(k_out_interface, k_set_feature, 0U, 0U, 0U);
}

// ── CLEAR_FEATURE / SET_FEATURE: ENDPOINT_HALT ──────────────

TEST_F(standard, set_endpoint_halt_stalls_endpoint)
{
    to_configured();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw());
    EXPECT_TRUE(dcd.is_stalled(k_ep1_in));
    EXPECT_TRUE(stack.endpoint_halted(k_ep1_in).value());
}

TEST_F(standard, clear_endpoint_halt_resets_halt_and_toggle)
{
    // §9.4.5 (p.256): ClearFeature(ENDPOINT_HALT) always reinitialises the toggle.
    recording_listener listener{};
    stack.set_listener(&listener);
    to_configured();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw());
    no_data(k_out_endpoint, k_clear_feature, k_endpoint_halt, k_ep1_in.raw());
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
    ASSERT_EQ(listener.halts_cleared.size(), 1U);
    EXPECT_EQ(listener.halts_cleared[0], k_ep1_in);
}

TEST_F(standard, clear_endpoint_halt_when_not_halted_still_resets_toggle)
{
    to_configured();
    const size_t before = dcd.count_of(dcd_method::clear_stall);
    no_data(k_out_endpoint, k_clear_feature, k_endpoint_halt, k_ep1_in.raw());
    EXPECT_EQ(dcd.count_of(dcd_method::clear_stall), before + 1U);
}

TEST_F(standard, endpoint_halt_on_endpoint_zero_is_accepted_without_halting)
{
    // §9.4.5 (p.256): Halt on the Default Control Pipe is neither required nor recommended.
    to_address();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, 0x00U);
    no_data(k_out_endpoint, k_clear_feature, k_endpoint_halt, 0x80U);
    EXPECT_EQ(dcd.count_of(dcd_method::clear_stall), 0U);
    EXPECT_EQ(le16(read(k_in_endpoint, k_get_status, 0U, 0U, 2U)), 0x0000U);
}

TEST_F(standard, endpoint_halt_other_than_zero_in_address_is_request_error)
{
    // §9.4.1 / §9.4.9 Address state.
    to_address();
    expect_stall(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw(), 0U);
    expect_stall(k_out_endpoint, k_clear_feature, k_endpoint_halt, k_ep1_in.raw(), 0U);
}

TEST_F(standard, endpoint_halt_on_missing_endpoint_is_request_error)
{
    to_configured();
    expect_stall(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep2_out.raw(), 0U);
    expect_stall(k_out_endpoint, k_clear_feature, k_endpoint_halt, k_ep3_in.raw(), 0U);
    expect_stall(k_out_endpoint, k_set_feature, k_endpoint_halt, 0x00F1U, 0U);
}

TEST_F(standard, non_endpoint_feature_on_endpoint_is_request_error)
{
    to_configured();
    expect_stall(k_out_endpoint, k_set_feature, k_device_remote_wakeup, k_ep1_in.raw(), 0U);
    expect_stall(k_out_endpoint, k_clear_feature, k_test_mode, k_ep1_in.raw(), 0U);
}

TEST_F(standard, endpoint_halt_with_data_stage_stalls)
{
    to_configured();
    expect_stall(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw(), 2U);
}

TEST_F(standard, endpoint_halt_controller_failure_stalls_and_reports)
{
    to_configured();
    dcd.fail_next(dcd_method::stall_endpoint, error::io_error);
    ASSERT_EQ(dcd.inject_setup(
                  setup_packet{k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw(), 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
    dcd.fail_next(dcd_method::clear_stall, error::io_error);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_endpoint, k_clear_feature, k_endpoint_halt,
                                            k_ep1_in.raw(), 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
}

// ── SET_ADDRESS (§9.4.6, p.256-257; §9.2.6.3; DD-003) ──────

TEST_F(standard, set_address_programs_controller_before_status_stage)
{
    // DD-003: set_address() precedes the status-stage submission.
    to_default();
    dcd.clear_calls();
    send_setup(k_out_device, k_set_address, 0x2AU, 0U, 0U);
    ASSERT_EQ(dcd.call_count(), 2U);
    EXPECT_EQ(dcd.call(0U).value().method, dcd_method::set_address);
    EXPECT_EQ(dcd.call(0U).value().address, 0x2AU);
    EXPECT_EQ(dcd.call(1U).value().method, dcd_method::submit_transfer);
    EXPECT_EQ(dcd.call(1U).value().endpoint, k_ep0_in);
    EXPECT_TRUE(dcd.call(1U).value().buffer.empty());
}

TEST_F(standard, set_address_takes_effect_only_after_status_stage)
{
    // §9.4.6: the device does not change its address until the Status stage completes.
    to_default();
    send_setup(k_out_device, k_set_address, 0x2AU, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(dcd.address(), 0U);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(stack.address(), 0x2AU);
    EXPECT_EQ(dcd.address(), 0x2AU);
}

TEST_F(standard, set_address_zero_in_default_stays_default)
{
    // §9.4.6 Default state: address zero keeps the Default state; not an error.
    to_default();
    no_data(k_out_device, k_set_address, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::default_);
}

TEST_F(standard, set_address_zero_in_address_returns_to_default)
{
    to_address();
    no_data(k_out_device, k_set_address, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.address(), 0U);
}

TEST_F(standard, set_address_in_address_uses_new_address)
{
    to_address();
    no_data(k_out_device, k_set_address, 99U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(stack.address(), 99U);
    EXPECT_EQ(dcd.address(), 99U);
}

TEST_F(standard, set_address_127_is_valid)
{
    to_default();
    no_data(k_out_device, k_set_address, 127U, 0U);
    EXPECT_EQ(stack.address(), 127U);
}

TEST_F(standard, set_address_in_configured_stalls_policy)
{
    // §9.4.6 Configured state: not specified; iris refuses.
    to_configured();
    expect_stall(k_out_device, k_set_address, 9U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::configured);
    EXPECT_EQ(stack.address(), 7U);
}

TEST_F(standard, set_address_with_invalid_shape_stalls)
{
    to_default();
    expect_stall(k_out_device, k_set_address, 128U, 0U, 0U);
    expect_stall(k_out_device, k_set_address, 0x0105U, 0U, 0U);
    expect_stall(k_out_device, k_set_address, 5U, 1U, 0U);
    expect_stall(k_out_device, k_set_address, 5U, 0U, 1U);
    expect_stall(k_out_interface, k_set_address, 5U, 0U, 0U);
    EXPECT_EQ(dcd.count_of(dcd_method::set_address), 0U);
}

TEST_F(standard, set_address_ignores_direction_bit_without_data_stage)
{
    // §9.3.1 (p.248): the direction bit is ignored when wLength is zero.
    to_default();
    no_data(k_in_device, k_set_address, 5U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
}

TEST_F(standard, set_address_controller_failure_stalls)
{
    to_default();
    dcd.fail_next(dcd_method::set_address, error::invalid_argument);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_device, k_set_address, 5U, 0U, 0U}), error::ok);
    EXPECT_EQ(stack.poll(), error::invalid_argument);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(stack.state(), device_state::default_);
}

// ── GET_DESCRIPTOR (§9.4.3, p.253-254) ──────────────────────

TEST_F(standard, get_device_descriptor_in_every_addressable_state)
{
    to_default();
    EXPECT_EQ(
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U).size(),
        18U);
    no_data(k_out_device, k_set_address, 3U, 0U);
    EXPECT_EQ(
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U).size(),
        18U);
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    ASSERT_EQ(bytes.size(), 18U);
    EXPECT_EQ(bytes, std::vector<uint8_t>(k_device_descriptor.begin(), k_device_descriptor.end()));
}

TEST_F(standard, get_configuration_descriptor_by_index)
{
    to_address();
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 0U), 0U, 9U);
    ASSERT_EQ(bytes.size(), 9U);
    EXPECT_EQ(bytes[1], k_desc_configuration);
    EXPECT_EQ(descriptors.last_index, 0U);
    EXPECT_EQ(descriptors.last_speed, speed::high);
}

TEST_F(standard, get_descriptor_passes_operating_speed)
{
    // §9.2.6.6 (p.247): answers are for the current operating speed.
    to_address(speed::full);
    static_cast<void>(
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 0U), 0U, 9U));
    EXPECT_EQ(descriptors.last_speed, speed::full);
}

TEST_F(standard, get_missing_descriptor_is_request_error)
{
    // §9.4.3 (p.254): an unsupported descriptor -> Request Error.
    to_address();
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 9U), 0U, 9U);
}

TEST_F(standard, get_string_descriptor_passes_language_id)
{
    // §9.4.3: wIndex is the language ID for string descriptors.
    to_address();
    const std::vector<uint8_t> lang =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_string, 0U), 0U, 255U);
    ASSERT_EQ(lang.size(), 4U);
    const std::vector<uint8_t> name =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_string, 1U), 0x0409U, 255U);
    ASSERT_EQ(name.size(), 10U);
    EXPECT_EQ(descriptors.last_language_id, 0x0409U);
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_string, 1U), 0U, 255U);
}

TEST_F(standard, get_non_string_descriptor_passes_zero_language)
{
    to_address();
    static_cast<void>(
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0x0409U, 18U));
    EXPECT_EQ(descriptors.last_language_id, 0U);
}

TEST_F(standard, get_device_qualifier_on_high_speed_capable_device)
{
    // §9.6.2 (p.264), Table 9-9.
    to_address(speed::full);
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device_qualifier, 0U), 0U, 10U);
    ASSERT_EQ(bytes.size(), 10U);
    EXPECT_EQ(bytes[1], k_desc_device_qualifier);
}

TEST_F(standard, get_other_speed_configuration_on_high_speed_capable_device)
{
    // §9.6.4 (p.266).
    to_address();
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_other_speed, 0U), 0U, 9U);
    ASSERT_EQ(bytes.size(), 9U);
    EXPECT_EQ(bytes[1], k_desc_other_speed);
}

TEST_F(standard, other_speed_requests_on_full_speed_only_device_are_request_error)
{
    // §9.6.2 (p.264): a full-speed only device must answer device_qualifier with Request Error.
    test_dcd full_only{pal::dcd_capabilities{speed::full, 16U, true, false}};
    test_stack other{full_only, descriptors};
    ASSERT_EQ(other.start(), error::ok);
    ASSERT_EQ(full_only.inject_bus_reset(speed::full), error::ok);
    ASSERT_EQ(other.poll(), error::ok);
    for (const uint8_t type : {k_desc_device_qualifier, k_desc_other_speed})
    {
        ASSERT_EQ(full_only.inject_setup(setup_packet{k_in_device, k_get_descriptor,
                                                      descriptor_value(type, 0U), 0U, 10U}),
                  error::ok);
        ASSERT_EQ(other.poll(), error::ok);
        EXPECT_TRUE(full_only.is_stalled(k_ep0_in));
    }
}

TEST_F(standard, other_speed_requests_on_usb_1x_device_are_request_error)
{
    // §9.2.6.6 (p.247): bcdUSB below 0200H -> Request Error for other_speed requests.
    descriptors.device = k_device_descriptor_usb11;
    to_address();
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_device_qualifier, 0U), 0U,
                 10U);
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_other_speed, 0U), 0U, 9U);
}

TEST_F(standard, other_speed_requests_with_unreadable_device_descriptor_are_request_error)
{
    descriptors.device = k_device_descriptor_truncated;
    to_address();
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_device_qualifier, 0U), 0U,
                 10U);
}

TEST_F(standard, single_instance_descriptors_require_index_zero)
{
    // §9.4.3: descriptor index zero must be used for device and device_qualifier.
    to_address();
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 1U), 0U, 18U);
    expect_stall(k_in_device, k_get_descriptor, descriptor_value(k_desc_device_qualifier, 1U), 0U,
                 10U);
}

TEST_F(standard, non_retrievable_descriptor_types_are_request_error)
{
    // §9.4.3: only device, configuration, string (plus qualifier and other-speed).
    to_configured();
    for (const uint8_t type :
         {uint8_t{0U}, k_desc_interface, k_desc_endpoint, k_desc_interface_power, uint8_t{0x0FU},
          uint8_t{0x21U}, uint8_t{0xFFU}})
    {
        expect_stall(k_in_device, k_get_descriptor, descriptor_value(type, 0U), 0U, 9U);
    }
}

TEST_F(standard, get_descriptor_with_wrong_direction_or_recipient_stalls)
{
    to_configured();
    expect_stall(k_out_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
    expect_stall(k_in_endpoint, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
}

TEST_F(standard, set_descriptor_is_not_supported)
{
    // §9.4.8 (p.257-258): optional; unsupported -> Request Error.
    to_configured();
    expect_stall(k_out_device, k_set_descriptor, descriptor_value(k_desc_string, 1U), 0x0409U, 10U);
    expect_stall(k_out_device, k_set_descriptor, descriptor_value(k_desc_device, 0U), 0U, 0U);
    no_data(k_out_device, k_set_configuration, 0U, 0U);
    expect_stall(k_out_device, k_set_descriptor, descriptor_value(k_desc_device, 0U), 0U, 18U);
}

// ── GET_CONFIGURATION (§9.4.2, p.253) ───────────────────────

TEST_F(standard, get_configuration_in_address_returns_zero)
{
    to_address();
    const std::vector<uint8_t> bytes = read(k_in_device, k_get_configuration, 0U, 0U, 1U);
    ASSERT_EQ(bytes.size(), 1U);
    EXPECT_EQ(bytes[0], 0U);
}

TEST_F(standard, get_configuration_in_configured_returns_value)
{
    to_configured(2U);
    const std::vector<uint8_t> bytes = read(k_in_device, k_get_configuration, 0U, 0U, 1U);
    ASSERT_EQ(bytes.size(), 1U);
    EXPECT_EQ(bytes[0], 2U);
}

TEST_F(standard, get_configuration_in_default_answers_policy)
{
    to_default();
    const std::vector<uint8_t> bytes = read(k_in_device, k_get_configuration, 0U, 0U, 1U);
    ASSERT_EQ(bytes.size(), 1U);
    EXPECT_EQ(bytes[0], 0U);
}

TEST_F(standard, get_configuration_with_invalid_shape_stalls)
{
    to_configured();
    expect_stall(k_in_device, k_get_configuration, 1U, 0U, 1U);
    expect_stall(k_in_device, k_get_configuration, 0U, 1U, 1U);
    expect_stall(k_in_device, k_get_configuration, 0U, 0U, 2U);
    expect_stall(k_in_device, k_get_configuration, 0U, 0U, 0U);
    expect_stall(k_in_interface, k_get_configuration, 0U, 0U, 1U);
}

// ── SET_CONFIGURATION (§9.4.7, p.257) ───────────────────────

TEST_F(standard, set_configuration_opens_alternate_zero_endpoints)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    EXPECT_EQ(stack.configuration(), 1U);
    EXPECT_EQ(dcd.open_endpoint_count(), 1U);
    const core::result<dcd_endpoint_config> config = dcd.endpoint_config(k_ep1_in);
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config.value().type, transfer_type::interrupt);
    EXPECT_EQ(config.value().max_packet_size, 8U);
    EXPECT_EQ(stack.alternate_setting(0U).value(), 0U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
    ASSERT_EQ(handler.configurations.size(), 1U);
    EXPECT_EQ(handler.configurations[0], 1U);
}

TEST_F(standard, set_configuration_zero_in_address_stays_address)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_address();
    no_data(k_out_device, k_set_configuration, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_TRUE(handler.configurations.empty());
}

TEST_F(standard, set_configuration_unknown_value_in_address_is_request_error)
{
    to_address();
    expect_stall(k_out_device, k_set_configuration, 7U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
}

TEST_F(standard, set_configuration_zero_in_configured_enters_address)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    no_data(k_out_device, k_set_configuration, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
    ASSERT_EQ(handler.configurations.size(), 2U);
    EXPECT_EQ(handler.configurations[1], 0U);
}

TEST_F(standard, set_configuration_switches_configuration)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured(1U);
    no_data(k_out_device, k_set_configuration, 2U, 0U);
    EXPECT_EQ(stack.state(), device_state::configured);
    EXPECT_EQ(stack.configuration(), 2U);
    EXPECT_EQ(dcd.endpoint_config(k_ep1_in).value().type, transfer_type::bulk);
    ASSERT_EQ(handler.configurations.size(), 2U);
    EXPECT_EQ(handler.configurations[1], 2U);
    EXPECT_EQ(stack.alternate_setting(1U).err(), error::not_found);
}

TEST_F(standard, set_configuration_same_value_resets_halt)
{
    // §9.4.5 (p.256): Halt is reset after SetConfiguration() even for the same configuration.
    to_configured();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw());
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
}

TEST_F(standard, set_configuration_resets_alternate_settings)
{
    // §9.2.3 (p.245): alternate setting zero is the default when configured.
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
    EXPECT_EQ(dcd.open_endpoint_count(), 1U);
}

TEST_F(standard, set_configuration_unknown_value_in_configured_keeps_configuration)
{
    to_configured();
    expect_stall(k_out_device, k_set_configuration, 7U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::configured);
    EXPECT_EQ(stack.configuration(), 1U);
    EXPECT_EQ(dcd.open_endpoint_count(), 1U);
}

TEST_F(standard, set_configuration_in_default_stalls_policy)
{
    to_default();
    expect_stall(k_out_device, k_set_configuration, 1U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::default_);
}

TEST_F(standard, set_configuration_with_invalid_shape_stalls)
{
    // §9.4.7: upper byte of wValue reserved; wIndex and wLength zero.
    to_address();
    expect_stall(k_out_device, k_set_configuration, 0x0101U, 0U, 0U);
    expect_stall(k_out_device, k_set_configuration, 1U, 1U, 0U);
    expect_stall(k_out_device, k_set_configuration, 1U, 0U, 1U);
    expect_stall(k_out_interface, k_set_configuration, 1U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
}

TEST_F(standard, set_configuration_with_too_many_interfaces_stalls_and_reports)
{
    to_address();
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_device, k_set_configuration, 3U, 0U, 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::table_full);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(stack.state(), device_state::address);
}

TEST_F(standard, set_configuration_with_missing_interface_rolls_back)
{
    to_address();
    expect_stall(k_out_device, k_set_configuration, 4U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
}

TEST_F(standard, set_configuration_failure_from_configured_deconfigures)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_out_device, k_set_configuration, 4U, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
    EXPECT_EQ(handler.configurations.back(), 0U);
}

TEST_F(standard, set_configuration_with_duplicate_endpoint_rolls_back_and_reports)
{
    to_address();
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_device, k_set_configuration, 5U, 0U, 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::already_exists);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
}

TEST_F(standard, set_configuration_open_failure_rolls_back_and_reports)
{
    to_address();
    dcd.fail_next(dcd_method::open_endpoint, error::table_full);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_device, k_set_configuration, 1U, 0U, 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::table_full);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(stack.state(), device_state::address);
}

// ── GET_INTERFACE (§9.4.4, p.254) ───────────────────────────

TEST_F(standard, get_interface_in_address_is_request_error)
{
    to_address();
    expect_stall(k_in_interface, k_get_interface, 0U, 0U, 1U);
}

TEST_F(standard, get_interface_returns_selected_alternate)
{
    to_configured();
    EXPECT_EQ(read(k_in_interface, k_get_interface, 0U, 1U, 1U), std::vector<uint8_t>{0U});
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    EXPECT_EQ(read(k_in_interface, k_get_interface, 0U, 1U, 1U), std::vector<uint8_t>{1U});
}

TEST_F(standard, get_interface_missing_interface_is_request_error)
{
    to_configured();
    expect_stall(k_in_interface, k_get_interface, 0U, 2U, 1U);
}

TEST_F(standard, get_interface_in_default_stalls_policy)
{
    to_default();
    expect_stall(k_in_interface, k_get_interface, 0U, 0U, 1U);
}

TEST_F(standard, get_interface_with_invalid_shape_stalls)
{
    to_configured();
    expect_stall(k_in_interface, k_get_interface, 1U, 0U, 1U);
    expect_stall(k_in_interface, k_get_interface, 0U, 0U, 2U);
    expect_stall(k_in_interface, k_get_interface, 0U, 0x0100U, 1U);
    expect_stall(k_in_device, k_get_interface, 0U, 0U, 1U);
}

// ── SET_INTERFACE (§9.4.10, p.259-260) ──────────────────────

TEST_F(standard, set_interface_in_address_is_request_error)
{
    to_address();
    expect_stall(k_out_interface, k_set_interface, 0U, 0U, 0U);
}

TEST_F(standard, set_interface_opens_new_alternate_and_notifies_owner)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured(1U, speed::full);
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    EXPECT_EQ(dcd.open_endpoint_count(), 3U);
    EXPECT_EQ(dcd.endpoint_config(k_ep2_out).value().max_packet_size, 64U);
    EXPECT_TRUE(dcd.is_open(k_ep3_in));
    ASSERT_EQ(handler.interface_changes.size(), 1U);
    EXPECT_EQ(handler.interface_changes[0].first, 1U);
    EXPECT_EQ(handler.interface_changes[0].second, 1U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 1U);
}

TEST_F(standard, set_interface_uses_speed_specific_layout)
{
    to_configured(1U, speed::high);
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    EXPECT_EQ(dcd.endpoint_config(k_ep2_out).value().max_packet_size, 512U);
}

TEST_F(standard, set_interface_closes_old_alternate)
{
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    no_data(k_out_interface, k_set_interface, 0U, 1U);
    EXPECT_FALSE(dcd.is_open(k_ep2_out));
    EXPECT_FALSE(dcd.is_open(k_ep3_in));
    EXPECT_TRUE(dcd.is_open(k_ep1_in));
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
}

TEST_F(standard, set_interface_without_handler_is_accepted)
{
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 1U);
}

TEST_F(standard, set_interface_same_alternate_resets_halt)
{
    // §9.4.5 (p.256): Halt is reset after SetInterface() even for the same setting.
    to_configured();
    no_data(k_out_endpoint, k_set_feature, k_endpoint_halt, k_ep1_in.raw());
    no_data(k_out_interface, k_set_interface, 0U, 0U);
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
}

TEST_F(standard, set_interface_missing_alternate_is_request_error)
{
    to_configured();
    expect_stall(k_out_interface, k_set_interface, 2U, 1U, 0U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
    expect_stall(k_out_interface, k_set_interface, 1U, 0U, 0U); // interface 0 has only alt 0
}

TEST_F(standard, set_interface_missing_interface_is_request_error)
{
    to_configured();
    expect_stall(k_out_interface, k_set_interface, 0U, 5U, 0U);
}

TEST_F(standard, set_interface_refused_by_handler_restores_old_alternate)
{
    recording_handler handler{};
    handler.interface_result = error::unsupported;
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    expect_stall(k_out_interface, k_set_interface, 1U, 1U, 0U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
    EXPECT_FALSE(dcd.is_open(k_ep2_out));
    EXPECT_FALSE(dcd.is_open(k_ep3_in));
}

TEST_F(standard, set_interface_refused_back_to_zero_reopens_old_endpoints)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    handler.interface_result = error::busy;
    expect_stall(k_out_interface, k_set_interface, 0U, 1U, 0U);
    EXPECT_EQ(stack.alternate_setting(1U).value(), 1U);
    EXPECT_TRUE(dcd.is_open(k_ep2_out));
    EXPECT_TRUE(dcd.is_open(k_ep3_in));
}

TEST_F(standard, set_interface_open_failure_restores_and_reports)
{
    to_configured();
    dcd.fail_next(dcd_method::open_endpoint, error::io_error);
    ASSERT_EQ(dcd.inject_setup(setup_packet{k_out_interface, k_set_interface, 1U, 1U, 0U}),
              error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_TRUE(ep0_stalled());
    EXPECT_EQ(stack.alternate_setting(1U).value(), 0U);
    EXPECT_FALSE(dcd.is_open(k_ep2_out));
}

TEST_F(standard, set_interface_in_default_stalls_policy)
{
    to_default();
    expect_stall(k_out_interface, k_set_interface, 0U, 0U, 0U);
}

TEST_F(standard, set_interface_with_invalid_shape_stalls)
{
    to_configured();
    expect_stall(k_out_interface, k_set_interface, 1U, 1U, 1U);
    expect_stall(k_out_interface, k_set_interface, 0x0101U, 1U, 0U);
    expect_stall(k_out_interface, k_set_interface, 1U, 0x0101U, 0U);
    expect_stall(k_out_device, k_set_interface, 1U, 1U, 0U);
}

// ── SYNCH_FRAME (§9.4.11, p.260) ────────────────────────────

TEST_F(standard, synch_frame_routes_to_endpoint_owner)
{
    recording_handler handler{};
    handler.reply = {0x34U, 0x12U};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    EXPECT_EQ(le16(read(k_in_endpoint, k_synch_frame, 0U, k_ep3_in.raw(), 2U)), 0x1234U);
    EXPECT_EQ(handler.last_setup.b_request, k_synch_frame);
    EXPECT_EQ(handler.data_size, 2U);
}

TEST_F(standard, synch_frame_without_owner_handler_is_request_error)
{
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    expect_stall(k_in_endpoint, k_synch_frame, 0U, k_ep3_in.raw(), 2U);
}

TEST_F(standard, synch_frame_refused_by_handler_is_request_error)
{
    recording_handler handler{};
    handler.reply_error = error::unsupported;
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_in_endpoint, k_synch_frame, 0U, k_ep1_in.raw(), 2U);
    EXPECT_EQ(handler.calls, 1U);
}

TEST_F(standard, synch_frame_on_missing_or_control_endpoint_is_request_error)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(1U, handler), error::ok);
    to_configured();
    expect_stall(k_in_endpoint, k_synch_frame, 0U, k_ep3_in.raw(), 2U);
    expect_stall(k_in_endpoint, k_synch_frame, 0U, 0x80U, 2U);
    EXPECT_EQ(handler.calls, 0U);
}

TEST_F(standard, synch_frame_in_address_is_request_error)
{
    to_address();
    expect_stall(k_in_endpoint, k_synch_frame, 0U, k_ep1_in.raw(), 2U);
}

TEST_F(standard, synch_frame_with_invalid_shape_stalls)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    expect_stall(k_in_endpoint, k_synch_frame, 1U, k_ep1_in.raw(), 2U);
    expect_stall(k_in_endpoint, k_synch_frame, 0U, k_ep1_in.raw(), 1U);
    expect_stall(k_in_endpoint, k_synch_frame, 0U, 0x0181U, 2U);
    expect_stall(k_out_endpoint, k_synch_frame, 0U, k_ep1_in.raw(), 2U);
    expect_stall(k_in_device, k_synch_frame, 0U, 0U, 2U);
    expect_stall(k_in_interface, k_synch_frame, 0U, 0U, 2U);
    EXPECT_EQ(handler.calls, 0U);
}

// ── undefined request codes (Table 9-4) ──────────────────────

TEST_F(standard, reserved_and_undefined_request_codes_are_request_error)
{
    // §9.2.7: a request not defined for the device -> Request Error.
    to_configured();
    for (const uint8_t code :
         {uint8_t{2U}, uint8_t{4U}, uint8_t{13U}, uint8_t{0x30U}, uint8_t{0xFFU}})
    {
        expect_stall(k_in_device, code, 0U, 0U, 2U);
        expect_stall(k_out_device, code, 0U, 0U, 0U);
        expect_stall(k_out_endpoint, code, 0U, k_ep1_in.raw(), 0U);
    }
}

// ── DD-011 controller result propagation ───────────────────────
class test_mode_controller final : public pal::device_controller
{
public:
    error init() noexcept override
    {
        return inner.init();
    }
    error connect() noexcept override
    {
        return inner.connect();
    }
    error disconnect() noexcept override
    {
        return inner.disconnect();
    }
    pal::dcd_capabilities capabilities() const noexcept override
    {
        return inner.capabilities();
    }
    error set_address(uint8_t value) noexcept override
    {
        return inner.set_address(value);
    }
    error open_endpoint(const pal::dcd_endpoint_config& config) noexcept override
    {
        return inner.open_endpoint(config);
    }
    error close_endpoint(endpoint_address endpoint) noexcept override
    {
        return inner.close_endpoint(endpoint);
    }
    error submit_transfer(endpoint_address endpoint, std::span<uint8_t> bytes) noexcept override
    {
        return inner.submit_transfer(endpoint, bytes);
    }
    error stall_endpoint(endpoint_address endpoint) noexcept override
    {
        return inner.stall_endpoint(endpoint);
    }
    error clear_stall(endpoint_address endpoint) noexcept override
    {
        return inner.clear_stall(endpoint);
    }
    error remote_wakeup() noexcept override
    {
        return inner.remote_wakeup();
    }
    error enter_test_mode(uint8_t) noexcept override
    {
        ++entries;
        return entry_result;
    }
    bool poll_event(pal::dcd_event& event) noexcept override
    {
        return inner.poll_event(event);
    }
    test_dcd inner{};
    error entry_result{error::ok};
    unsigned entries{0U};
};

TEST_F(standard, test_mode_notifies_only_after_successful_hardware_entry)
{
    test_mode_controller controller;
    test_stack local_stack{controller, descriptors};
    recording_listener listener;
    local_stack.set_listener(&listener);
    ASSERT_EQ(local_stack.start(), error::ok);
    ASSERT_EQ(controller.inner.inject_bus_reset(speed::high), error::ok);
    ASSERT_EQ(local_stack.poll(), error::ok);
    for (const error result : {error::unsupported, error::io_error, error::ok})
    {
        controller.entry_result = result;
        ASSERT_EQ(controller.inner.inject_setup(
                      setup_packet{k_out_device, k_set_feature, k_test_mode, 0x0100U, 0U}),
                  error::ok);
        ASSERT_EQ(local_stack.poll(), error::ok);
        EXPECT_TRUE(listener.test_modes.empty());
        ASSERT_EQ(controller.inner.complete_transfer(k_ep0_in, 0U), error::ok);
        EXPECT_EQ(local_stack.poll(), result);
        EXPECT_EQ(listener.test_modes.size(), result == error::ok ? 1U : 0U);
    }
    EXPECT_EQ(controller.entries, 3U);
}

} // namespace
} // namespace iris::device::test
