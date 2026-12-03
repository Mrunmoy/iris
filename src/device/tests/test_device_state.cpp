// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Device state machine: USB-2.0 §9.1.1 (p.239-243), Figure 9-1 (p.240), Table 9-1 (p.241),
// §9.1.1.6 remote wakeup, DD-004 bus reset ownership.

#include "device_test_fixture.hpp"
#include "iris/device/device_state.hpp"

#include <gtest/gtest.h>

namespace iris::device::test
{
namespace
{

using state_machine = device_stack_test;

// ── names ────────────────────────────────────────────────────

TEST(device_state_names, every_state_has_a_name)
{
    static_assert(to_string(device_state::default_) == "default");
    EXPECT_EQ(to_string(device_state::detached), "detached");
    EXPECT_EQ(to_string(device_state::attached), "attached");
    EXPECT_EQ(to_string(device_state::powered), "powered");
    EXPECT_EQ(to_string(device_state::address), "address");
    EXPECT_EQ(to_string(device_state::configured), "configured");
    EXPECT_EQ(to_string(device_state::suspended), "suspended");
    EXPECT_EQ(to_string(static_cast<device_state>(0xFFU)), "unknown");
}

// ── construction and lifecycle ───────────────────────────────

TEST_F(state_machine, constructed_stack_is_detached_and_idle)
{
    EXPECT_EQ(stack.state(), device_state::detached);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_FALSE(stack.remote_wakeup_enabled());
    EXPECT_EQ(stack.ep0_max_packet_size(), 64U);
    EXPECT_EQ(dcd.call_count(), 0U);
    static_assert(test_stack::k_ep0_buffer_size == 256U);
    static_assert(test_stack::k_max_interfaces == 8U);
    static_assert(test_stack::k_max_interface_handlers == 4U);
}

TEST_F(state_machine, start_initialises_connects_and_enters_attached)
{
    ASSERT_EQ(stack.start(), error::ok);
    EXPECT_EQ(stack.state(), device_state::attached);
    EXPECT_TRUE(dcd.is_initialised());
    EXPECT_TRUE(dcd.is_connected());
    ASSERT_EQ(dcd.call_count(), 2U);
    EXPECT_EQ(dcd.call(0U).value().method, dcd_method::init);
    EXPECT_EQ(dcd.call(1U).value().method, dcd_method::connect);
}

TEST_F(state_machine, start_twice_is_invalid_state)
{
    start();
    EXPECT_EQ(stack.start(), error::invalid_state);
}

TEST_F(state_machine, start_propagates_init_failure)
{
    dcd.fail_next(dcd_method::init, error::io_error);
    EXPECT_EQ(stack.start(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::detached);
    EXPECT_EQ(dcd.count_of(dcd_method::connect), 0U);
}

TEST_F(state_machine, start_propagates_connect_failure)
{
    dcd.fail_next(dcd_method::connect, error::io_error);
    EXPECT_EQ(stack.start(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::detached);
}

TEST_F(state_machine, stop_before_start_is_invalid_state)
{
    EXPECT_EQ(stack.stop(), error::invalid_state);
}

TEST_F(state_machine, stop_closes_endpoints_disconnects_and_detaches)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    ASSERT_EQ(dcd.open_endpoint_count(), 1U);
    ASSERT_EQ(stack.stop(), error::ok);
    EXPECT_EQ(stack.state(), device_state::detached);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
    EXPECT_FALSE(dcd.is_connected());
    EXPECT_EQ(stack.configuration(), 0U);
    ASSERT_FALSE(handler.configurations.empty());
    EXPECT_EQ(handler.configurations.back(), 0U);
    // The stack can be started again.
    EXPECT_EQ(stack.start(), error::ok);
}

TEST_F(state_machine, stop_propagates_disconnect_failure)
{
    start();
    dcd.fail_next(dcd_method::disconnect, error::io_error);
    EXPECT_EQ(stack.stop(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::detached);
}

TEST_F(state_machine, stop_reports_close_failure)
{
    to_configured();
    dcd.fail_next(dcd_method::close_endpoint, error::io_error);
    EXPECT_EQ(stack.stop(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::detached);
}

TEST_F(state_machine, events_before_start_are_ignored)
{
    ASSERT_EQ(dcd.inject_bus_reset(speed::full), error::ok);
    EXPECT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.state(), device_state::detached);
}

TEST_F(state_machine, poll_without_events_is_ok)
{
    start();
    EXPECT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.state(), device_state::attached);
}

TEST_F(state_machine, poll_drains_at_most_its_budget)
{
    start();
    for (uint16_t i = 0U; i < 30U; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(i), error::ok);
    }
    poll();
    EXPECT_EQ(dcd.pending_event_count(), 0U);
}

// ── Attached / Powered (§9.1.1.1, §9.1.1.2) ─────────────────

TEST_F(state_machine, vbus_on_moves_attached_to_powered)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::powered);
    ASSERT_EQ(listener.states.size(), 2U);
    EXPECT_EQ(listener.states[0], device_state::attached);
    EXPECT_EQ(listener.states[1], device_state::powered);
}

TEST_F(state_machine, vbus_on_twice_stays_powered)
{
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::powered);
}

TEST_F(state_machine, vbus_on_in_default_changes_nothing)
{
    to_default();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::default_);
}

TEST_F(state_machine, vbus_loss_from_powered_returns_to_attached)
{
    // Figure 9-1: Power Interruption.
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    ASSERT_EQ(dcd.inject_vbus(false), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::attached);
}

TEST_F(state_machine, vbus_loss_while_attached_stays_attached)
{
    start();
    ASSERT_EQ(dcd.inject_vbus(false), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::attached);
}

TEST_F(state_machine, vbus_loss_when_configured_deconfigures_and_closes_endpoints)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_configured();
    ASSERT_EQ(dcd.inject_vbus(false), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::attached);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
    ASSERT_EQ(handler.configurations.size(), 2U);
    EXPECT_EQ(handler.configurations[1], 0U);
}

TEST_F(state_machine, vbus_loss_while_suspended_clears_suspend)
{
    to_address();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_vbus(false), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::attached);
}

TEST_F(state_machine, setup_before_reset_is_not_answered)
{
    // §9.1.1.3 (p.242): after power the device must not respond until it is reset.
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 64U);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    EXPECT_FALSE(ep0_stalled());
    EXPECT_EQ(stack.state(), device_state::powered);
}

// ── Default (§9.1.1.3) and bus reset ─────────────────────────

TEST_F(state_machine, reset_from_powered_enters_default)
{
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    bus_reset(speed::full);
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.bus_speed(), speed::full);
}

TEST_F(state_machine, reset_from_attached_implies_power_and_enters_default)
{
    // Controllers without VBUS sensing report reset first; reset requires bus power.
    to_default(speed::high);
    EXPECT_EQ(stack.bus_speed(), speed::high);
    EXPECT_EQ(stack.address(), 0U);
}

TEST_F(state_machine, reset_reads_ep0_max_packet_size_from_device_descriptor)
{
    // Table 9-8 (p.263): bMaxPacketSize0 at offset 7.
    descriptors.device = k_device_descriptor_mps8;
    to_default(speed::full);
    EXPECT_EQ(stack.ep0_max_packet_size(), 8U);
    EXPECT_EQ(descriptors.last_type, k_desc_device);
    EXPECT_EQ(descriptors.last_speed, speed::full);
}

TEST_F(state_machine, invalid_ep0_max_packet_size_falls_back_to_64)
{
    descriptors.device = k_device_descriptor_bad_mps;
    to_default();
    EXPECT_EQ(stack.ep0_max_packet_size(), 64U);
}

TEST_F(state_machine, truncated_device_descriptor_falls_back_to_64)
{
    descriptors.device = k_device_descriptor_truncated;
    to_default();
    EXPECT_EQ(stack.ep0_max_packet_size(), 64U);
}

TEST_F(state_machine, reset_from_address_returns_to_default_at_address_zero)
{
    to_address();
    EXPECT_EQ(stack.address(), 7U);
    bus_reset();
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.address(), 0U);
}

TEST_F(state_machine, reset_from_configured_closes_endpoints_and_notifies_dd004)
{
    // §9.1.1.3 / DD-004: the stack, not the driver, closes non-zero endpoints on reset.
    recording_handler first{};
    recording_handler device_handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, first), error::ok);
    ASSERT_EQ(stack.register_interface_handler(1U, first), error::ok);
    ASSERT_EQ(stack.register_device_handler(device_handler), error::ok);
    to_configured();
    no_data(k_out_interface, k_set_interface, 1U, 1U);
    ASSERT_EQ(dcd.open_endpoint_count(), 3U);
    bus_reset();
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
    EXPECT_EQ(stack.alternate_setting(1U).err(), error::not_configured);
    // One notification per handler even though it owns two interfaces.
    ASSERT_EQ(first.configurations.size(), 2U);
    EXPECT_EQ(first.configurations[0], 1U);
    EXPECT_EQ(first.configurations[1], 0U);
    ASSERT_EQ(device_handler.configurations.size(), 2U);
    EXPECT_EQ(device_handler.configurations[1], 0U);
}

TEST_F(state_machine, reset_when_not_configured_does_not_notify)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_interface_handler(0U, handler), error::ok);
    to_address();
    bus_reset();
    EXPECT_TRUE(handler.configurations.empty());
}

TEST_F(state_machine, reset_disables_remote_wakeup)
{
    // §9.1.1.6 (p.243): remote wakeup must be disabled when the device is reset.
    to_address();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    ASSERT_TRUE(stack.remote_wakeup_enabled());
    bus_reset();
    EXPECT_FALSE(stack.remote_wakeup_enabled());
}

TEST_F(state_machine, reset_reports_close_failure_but_still_enters_default)
{
    to_configured();
    dcd.fail_next(dcd_method::close_endpoint, error::io_error);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    EXPECT_EQ(stack.poll(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.endpoint_halted(k_ep1_in).err(), error::not_found);
}

TEST_F(state_machine, reset_tolerates_endpoint_already_closed_by_driver)
{
    to_configured();
    dcd.fail_next(dcd_method::close_endpoint, error::not_found);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    EXPECT_EQ(stack.poll(), error::ok);
}

TEST_F(state_machine, reset_mid_control_read_aborts_transfer)
{
    to_address();
    send_setup(k_in_device, k_get_descriptor, descriptor_value(k_desc_configuration, 2U), 0U, 255U);
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    bus_reset();
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
    EXPECT_FALSE(stack.pipe().in_pending());
    EXPECT_FALSE(stack.pipe().out_pending());
    // The next enumeration works normally.
    const std::vector<uint8_t> bytes =
        read(k_in_device, k_get_descriptor, descriptor_value(k_desc_device, 0U), 0U, 64U);
    EXPECT_EQ(bytes.size(), 18U);
}

TEST_F(state_machine, reset_mid_set_address_status_keeps_default)
{
    to_default();
    send_setup(k_out_device, k_set_address, 9U, 0U, 0U);
    ASSERT_TRUE(dcd.has_pending(k_ep0_in));
    bus_reset();
    EXPECT_EQ(stack.state(), device_state::default_);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(dcd.address(), 0U);
}

TEST_F(state_machine, reset_mid_control_write_drops_data)
{
    recording_handler handler{};
    ASSERT_EQ(stack.register_device_handler(handler), error::ok);
    to_address();
    send_setup(k_out_device | k_type_vendor, 0x10U, 0U, 0U, 4U);
    ASSERT_TRUE(dcd.has_pending(k_ep0_out));
    bus_reset();
    EXPECT_EQ(handler.calls, 0U);
    EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
}

// ── Address and Configured (§9.1.1.4, §9.1.1.5) ─────────────

TEST_F(state_machine, set_address_moves_default_to_address)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_address();
    EXPECT_EQ(stack.address(), 7U);
    EXPECT_EQ(dcd.address(), 7U);
    ASSERT_GE(listener.states.size(), 3U);
    EXPECT_EQ(listener.states.back(), device_state::address);
}

TEST_F(state_machine, set_configuration_moves_address_to_configured_and_back)
{
    to_configured();
    EXPECT_EQ(stack.configuration(), 1U);
    no_data(k_out_device, k_set_configuration, 0U, 0U);
    EXPECT_EQ(stack.state(), device_state::address);
}

// ── Suspended (§9.1.1.6) ────────────────────────────────────

TEST_F(state_machine, suspend_from_each_powered_state_and_resume_returns)
{
    // Figure 9-1: Powered, Default, Address, and Configured each have a Suspended twin.
    start();
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    poll();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::suspended);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::powered);

    bus_reset();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::suspended);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::default_);
}

TEST_F(state_machine, suspend_keeps_address_and_configuration)
{
    // §9.1.1.6 (p.243): internal status, address, and configuration are maintained.
    to_configured();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::suspended);
    EXPECT_EQ(stack.address(), 7U);
    EXPECT_EQ(stack.configuration(), 1U);
    EXPECT_EQ(dcd.open_endpoint_count(), 1U);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::configured);
}

TEST_F(state_machine, suspend_while_attached_is_ignored)
{
    start();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::attached);
}

TEST_F(state_machine, repeated_suspend_and_spurious_resume_are_harmless)
{
    recording_listener listener{};
    to_address();
    stack.set_listener(&listener);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    poll();
    ASSERT_EQ(listener.states.size(), 2U);
    EXPECT_EQ(listener.states[0], device_state::suspended);
    EXPECT_EQ(listener.states[1], device_state::address);
}

TEST_F(state_machine, reset_while_suspended_enters_default)
{
    to_configured();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    bus_reset();
    EXPECT_EQ(stack.state(), device_state::default_);
}

TEST_F(state_machine, setup_while_suspended_is_bus_activity)
{
    // §9.1.1.6: the device exits suspend when there is bus activity.
    to_address();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    const std::vector<uint8_t> bytes = read(k_in_device, k_get_configuration, 0U, 0U, 1U);
    EXPECT_EQ(stack.state(), device_state::address);
    ASSERT_EQ(bytes.size(), 1U);
}

TEST_F(state_machine, sof_while_suspended_is_bus_activity)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_address();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_sof(42U), error::ok);
    poll();
    EXPECT_EQ(stack.state(), device_state::address);
    ASSERT_EQ(listener.frames.size(), 1U);
    EXPECT_EQ(listener.frames[0], 42U);
}

// ── remote wakeup (§9.1.1.6, §9.2.5.2) ──────────────────────

TEST_F(state_machine, remote_wakeup_requires_suspend)
{
    to_address();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    EXPECT_EQ(stack.request_remote_wakeup(), error::invalid_state);
    EXPECT_EQ(dcd.count_of(dcd_method::remote_wakeup), 0U);
}

TEST_F(state_machine, remote_wakeup_requires_host_enable)
{
    to_address();
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.request_remote_wakeup(), error::unsupported);
    EXPECT_EQ(dcd.count_of(dcd_method::remote_wakeup), 0U);
}

TEST_F(state_machine, remote_wakeup_signals_and_resumes)
{
    to_configured();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    EXPECT_EQ(stack.request_remote_wakeup(), error::ok);
    EXPECT_EQ(dcd.count_of(dcd_method::remote_wakeup), 1U);
    EXPECT_EQ(stack.state(), device_state::configured);
}

TEST_F(state_machine, remote_wakeup_propagates_controller_failure)
{
    to_configured();
    no_data(k_out_device, k_set_feature, k_device_remote_wakeup, 0U);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    poll();
    dcd.fail_next(dcd_method::remote_wakeup, error::io_error);
    EXPECT_EQ(stack.request_remote_wakeup(), error::io_error);
    EXPECT_EQ(stack.state(), device_state::suspended);
}

// ── non-zero endpoint events ─────────────────────────────────

TEST_F(state_machine, non_zero_completions_go_to_the_listener)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    to_configured();
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 8U), error::ok);
    poll();
    ASSERT_EQ(listener.transfers.size(), 1U);
    EXPECT_EQ(listener.transfers[0].endpoint, k_ep1_in);
    EXPECT_EQ(listener.transfers[0].actual_length, 8U);
}

TEST_F(state_machine, stalled_completion_marks_endpoint_halted)
{
    to_configured();
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 0U, transfer_status::stalled), error::ok);
    poll();
    ASSERT_TRUE(stack.endpoint_halted(k_ep1_in).has_value());
    EXPECT_TRUE(stack.endpoint_halted(k_ep1_in).value());
}

TEST_F(state_machine, events_without_listener_are_consumed)
{
    to_configured();
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 8U), error::ok);
    ASSERT_EQ(dcd.inject_sof(1U), error::ok);
    poll();
    EXPECT_EQ(dcd.pending_event_count(), 0U);
}

TEST_F(state_machine, removing_the_listener_stops_notifications)
{
    recording_listener listener{};
    stack.set_listener(&listener);
    start();
    stack.set_listener(nullptr);
    bus_reset();
    EXPECT_EQ(listener.states.size(), 1U);
}

// ── class driver halt API ────────────────────────────────────

TEST_F(state_machine, halt_api_sets_and_clears_halt)
{
    to_configured();
    ASSERT_EQ(stack.halt_endpoint(k_ep1_in), error::ok);
    EXPECT_TRUE(dcd.is_stalled(k_ep1_in));
    EXPECT_TRUE(stack.endpoint_halted(k_ep1_in).value());
    ASSERT_EQ(stack.clear_endpoint_halt(k_ep1_in), error::ok);
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
}

TEST_F(state_machine, halt_api_rejects_unknown_or_control_endpoints)
{
    to_configured();
    EXPECT_EQ(stack.halt_endpoint(k_ep2_out), error::not_found);
    EXPECT_EQ(stack.clear_endpoint_halt(k_ep2_out), error::not_found);
    EXPECT_EQ(stack.halt_endpoint(k_ep0_in), error::not_found);
    EXPECT_EQ(stack.halt_endpoint(endpoint_address{0x71U}), error::not_found);
    EXPECT_EQ(stack.endpoint_halted(k_ep0_out).err(), error::not_found);
}

TEST_F(state_machine, halt_api_propagates_controller_errors)
{
    to_configured();
    dcd.fail_next(dcd_method::stall_endpoint, error::io_error);
    EXPECT_EQ(stack.halt_endpoint(k_ep1_in), error::io_error);
    EXPECT_FALSE(stack.endpoint_halted(k_ep1_in).value());
    ASSERT_EQ(stack.halt_endpoint(k_ep1_in), error::ok);
    dcd.fail_next(dcd_method::clear_stall, error::io_error);
    EXPECT_EQ(stack.clear_endpoint_halt(k_ep1_in), error::io_error);
    EXPECT_TRUE(stack.endpoint_halted(k_ep1_in).value());
}

// ── registration ─────────────────────────────────────────────

TEST_F(state_machine, duplicate_interface_handler_is_already_exists)
{
    recording_handler a{};
    recording_handler b{};
    EXPECT_EQ(stack.register_interface_handler(0U, a), error::ok);
    EXPECT_EQ(stack.register_interface_handler(0U, b), error::already_exists);
    EXPECT_EQ(stack.register_interface_handler(1U, a), error::ok);
}

TEST_F(state_machine, interface_handler_table_is_bounded)
{
    recording_handler a{};
    for (uint8_t i = 0U; i < 4U; ++i)
    {
        ASSERT_EQ(stack.register_interface_handler(i, a), error::ok);
    }
    EXPECT_EQ(stack.register_interface_handler(4U, a), error::table_full);
    // A duplicate is reported as such even when the table is full.
    EXPECT_EQ(stack.register_interface_handler(3U, a), error::already_exists);
}

TEST_F(state_machine, second_device_handler_is_already_exists)
{
    recording_handler a{};
    recording_handler b{};
    EXPECT_EQ(stack.register_device_handler(a), error::ok);
    EXPECT_EQ(stack.register_device_handler(b), error::already_exists);
}

TEST_F(state_machine, alternate_setting_query)
{
    EXPECT_EQ(stack.alternate_setting(0U).err(), error::not_configured);
    to_configured();
    EXPECT_EQ(stack.alternate_setting(0U).value(), 0U);
    EXPECT_EQ(stack.alternate_setting(2U).err(), error::not_found);
}

// ── DD-012 exclusive completion routing ───────────────────────
TEST_F(state_machine, owner_receives_completion_exclusively)
{
    recording_handler owner;
    recording_listener listener;
    stack.set_listener(&listener);
    ASSERT_EQ(stack.register_interface_handler(0U, owner), error::ok);
    to_configured();
    std::array<uint8_t, 8U> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 8U), error::ok);
    poll();
    EXPECT_EQ(owner.completions.size(), 1U);
    EXPECT_TRUE(listener.transfers.empty());
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    EXPECT_EQ(owner.completions.size(), 2U);
    EXPECT_EQ(owner.completions.back().status, pal::transfer_status::cancelled);
    EXPECT_TRUE(listener.transfers.empty());
}

TEST_F(state_machine, stale_cancel_keeps_old_owner_across_endpoint_reuse)
{
    recording_handler old_owner;
    recording_handler new_owner;
    recording_listener listener;
    stack.set_listener(&listener);
    ASSERT_EQ(stack.register_interface_handler(0U, old_owner), error::ok);
    ASSERT_EQ(stack.register_interface_handler(1U, new_owner), error::ok);
    to_configured();
    std::array<uint8_t, 8U> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    descriptors.swap_endpoint_owner = true;
    no_data(k_out_device, k_set_configuration, 1U, 0U);
    ASSERT_EQ(old_owner.completions.size(), 1U);
    EXPECT_EQ(old_owner.completions[0].status, pal::transfer_status::cancelled);
    EXPECT_TRUE(new_owner.completions.empty());
    EXPECT_TRUE(listener.transfers.empty());
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 8U), error::ok);
    poll();
    EXPECT_EQ(new_owner.completions.size(), 1U);
    EXPECT_EQ(old_owner.completions.size(), 1U);
    EXPECT_TRUE(listener.transfers.empty());
}

} // namespace
} // namespace iris::device::test
