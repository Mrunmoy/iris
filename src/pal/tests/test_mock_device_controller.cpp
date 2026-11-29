// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/error.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::pal::dcd_capabilities;
using iris::pal::dcd_endpoint_config;
using iris::pal::dcd_event;
using iris::pal::dcd_event_type;
using iris::pal::transfer_status;
using iris::pal::mock::dcd_method;
using iris::usb::direction;
using iris::usb::endpoint_address;
using iris::usb::speed;
using iris::usb::transfer_type;

using mock_dcd = iris::pal::mock::mock_device_controller<16, 8>;

constexpr endpoint_address k_ep0_out{0x00U};
constexpr endpoint_address k_ep0_in{0x80U};
constexpr endpoint_address k_ep1_in{0x81U};
constexpr endpoint_address k_ep1_out{0x01U};
constexpr endpoint_address k_ep2_out{0x02U};

constexpr dcd_endpoint_config bulk(const endpoint_address address, const uint16_t mps = 512U)
{
    return dcd_endpoint_config{address, transfer_type::bulk, mps, 1U, 0U};
}

/// Test fixture: a mock that has already been initialised.
class pal_mock_dcd : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_EQ(dcd.init(), error::ok);
        dcd.clear_calls();
    }

    mock_dcd dcd{};
};

// ── construction and contract ───────────────────────────────

TEST(pal_mock_dcd_basic, implements_the_contract)
{
    mock_dcd mock{};
    iris::pal::device_controller& contract = mock;
    EXPECT_EQ(contract.init(), error::ok);
    EXPECT_TRUE(mock.is_initialised());
}

TEST(pal_mock_dcd_basic, reports_configured_capabilities)
{
    constexpr dcd_capabilities caps{speed::full, 4U, false, true};
    const mock_dcd mock{caps};
    EXPECT_EQ(mock.capabilities().max_speed, speed::full);
    EXPECT_EQ(mock.capabilities().endpoint_count, 4U);
    EXPECT_FALSE(mock.capabilities().remote_wakeup);
    EXPECT_TRUE(mock.capabilities().lpm);
}

TEST(pal_mock_dcd_basic, default_capabilities)
{
    const mock_dcd mock{};
    EXPECT_EQ(mock.capabilities().max_speed, speed::high);
    EXPECT_EQ(mock.capabilities().endpoint_count, 16U);
    EXPECT_TRUE(mock.capabilities().remote_wakeup);
}

TEST(pal_mock_dcd_basic, endpoint_count_is_clamped_to_sixteen)
{
    constexpr dcd_capabilities caps{speed::high, 40U, true, false};
    const mock_dcd mock{caps};
    EXPECT_EQ(mock.capabilities().endpoint_count, 16U);
}

TEST(pal_mock_dcd_basic, fresh_mock_state)
{
    const mock_dcd mock{};
    EXPECT_FALSE(mock.is_initialised());
    EXPECT_FALSE(mock.is_connected());
    EXPECT_FALSE(mock.is_suspended());
    EXPECT_FALSE(mock.is_open(k_ep0_out));
    EXPECT_EQ(mock.address(), 0U);
    EXPECT_EQ(mock.call_count(), 0U);
    EXPECT_EQ(mock.pending_event_count(), 0U);
}

// ── operations before init → invalid_state ──────────────────

TEST(pal_mock_dcd_basic, every_operation_before_init_is_invalid_state)
{
    mock_dcd mock{};
    std::array<uint8_t, 8> buffer{};
    EXPECT_EQ(mock.connect(), error::invalid_state);
    EXPECT_EQ(mock.disconnect(), error::invalid_state);
    EXPECT_EQ(mock.set_address(1U), error::invalid_state);
    EXPECT_EQ(mock.open_endpoint(bulk(k_ep1_in)), error::invalid_state);
    EXPECT_EQ(mock.close_endpoint(k_ep1_in), error::invalid_state);
    EXPECT_EQ(mock.submit_transfer(k_ep0_in, buffer), error::invalid_state);
    EXPECT_EQ(mock.stall_endpoint(k_ep0_in), error::invalid_state);
    EXPECT_EQ(mock.clear_stall(k_ep0_in), error::invalid_state);
    EXPECT_EQ(mock.remote_wakeup(), error::invalid_state);
    EXPECT_EQ(mock.call_count(), 9U);
    EXPECT_EQ(mock.last_call().value().result, error::invalid_state);
}

// ── init ─────────────────────────────────────────────────────

TEST_F(pal_mock_dcd, ep0_is_open_in_both_directions_after_init)
{
    EXPECT_TRUE(dcd.is_open(k_ep0_out));
    EXPECT_TRUE(dcd.is_open(k_ep0_in));
    const auto config = dcd.endpoint_config(k_ep0_in);
    ASSERT_TRUE(config.has_value());
    EXPECT_EQ(config.value().type, transfer_type::control);
    EXPECT_EQ(config.value().max_packet_size, mock_dcd::k_ep0_max_packet_size);
    EXPECT_EQ(dcd.open_endpoint_count(), 0U);
}

TEST_F(pal_mock_dcd, init_resets_state_but_keeps_scripted_events)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep0_in), error::ok);
    ASSERT_EQ(dcd.inject_sof(3U), error::ok);

    ASSERT_EQ(dcd.init(), error::ok);
    EXPECT_FALSE(dcd.is_connected());
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
    EXPECT_FALSE(dcd.is_open(k_ep1_in));
    EXPECT_FALSE(dcd.is_stalled(k_ep0_in));
    EXPECT_FALSE(dcd.has_pending(k_ep1_in));

    // The scripted SOF survives; the pending transfer still gets its completion (DD-009).
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::sof);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep1_in);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    EXPECT_FALSE(dcd.poll_event(event));
}

TEST_F(pal_mock_dcd, init_can_be_forced_to_fail)
{
    mock_dcd mock{};
    mock.fail_next(dcd_method::init, error::io_error);
    EXPECT_EQ(mock.init(), error::io_error);
    EXPECT_FALSE(mock.is_initialised());
    EXPECT_EQ(mock.init(), error::ok);
    EXPECT_TRUE(mock.is_initialised());
}

// ── connect / disconnect ────────────────────────────────────

TEST_F(pal_mock_dcd, connect_then_disconnect)
{
    EXPECT_EQ(dcd.connect(), error::ok);
    EXPECT_TRUE(dcd.is_connected());
    EXPECT_EQ(dcd.connect(), error::invalid_state);
    EXPECT_EQ(dcd.disconnect(), error::ok);
    EXPECT_FALSE(dcd.is_connected());
    EXPECT_EQ(dcd.disconnect(), error::invalid_state);
}

TEST_F(pal_mock_dcd, disconnect_cancels_pending_transfers)
{
    std::array<uint8_t, 4> in_buffer{};
    std::array<uint8_t, 8> out_buffer{};
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, out_buffer), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, in_buffer), error::ok);
    ASSERT_EQ(dcd.disconnect(), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_out));
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));

    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_out);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    EXPECT_EQ(event.actual_length, 0U);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.endpoint, k_ep0_in);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    EXPECT_FALSE(dcd.poll_event(event));
}

// ── set_address ─────────────────────────────────────────────

TEST_F(pal_mock_dcd, set_address_records_value_as_pending)
{
    // USB-2.0 §9.4.6 (p. 256) / DD-003: the old address stays until the status stage completes.
    EXPECT_EQ(dcd.set_address(127U), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().value(), 127U);
    EXPECT_EQ(dcd.last_call().value().method, dcd_method::set_address);
    EXPECT_EQ(dcd.last_call().value().address, 127U);
}

TEST_F(pal_mock_dcd, set_address_rejects_above_127)
{
    ASSERT_EQ(dcd.set_address(5U), error::ok);
    EXPECT_EQ(dcd.set_address(128U), error::invalid_argument);
    EXPECT_EQ(dcd.pending_address().value(), 5U);
    EXPECT_EQ(dcd.address(), 0U);
}

TEST_F(pal_mock_dcd, no_pending_address_after_init)
{
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, address_commits_when_zero_length_status_in_completes)
{
    ASSERT_EQ(dcd.set_address(7U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    // Status stage submitted but not yet on the bus: still the old address.
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().value(), 7U);

    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    EXPECT_EQ(dcd.address(), 7U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, failed_status_stage_discards_pending_address)
{
    constexpr std::array<transfer_status, 3> failures{
        transfer_status::failed, transfer_status::stalled, transfer_status::cancelled};
    for (const transfer_status status : failures)
    {
        ASSERT_EQ(dcd.set_address(9U), error::ok);
        ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
        ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U, status), error::ok);
        EXPECT_EQ(dcd.address(), 0U);
        EXPECT_EQ(dcd.pending_address().err(), error::not_found);
        dcd.clear_events();
    }
}

TEST_F(pal_mock_dcd, non_zero_length_in_completion_discards_pending_address)
{
    // SET_ADDRESS has no data stage, so a data-carrying IN is not its status stage.
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 4U), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, out_completion_leaves_pending_address)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, std::span<uint8_t>{}), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_out, 0U), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().value(), 9U);
}

TEST_F(pal_mock_dcd, bus_reset_discards_pending_address)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, bus_reset_after_commit_clears_address)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    ASSERT_EQ(dcd.address(), 9U);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
}

TEST_F(pal_mock_dcd, superseding_setup_discards_pending_address)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x80U, 0x06U, 0x0100U, 0x0000U, 0x0012U}), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, superseding_setup_with_status_pending_discards_address)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x80U, 0x06U, 0x0100U, 0x0000U, 0x0012U}), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

TEST_F(pal_mock_dcd, committed_address_survives_the_next_setup)
{
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x80U, 0x06U, 0x0100U, 0x0000U, 0x0012U}), error::ok);
    EXPECT_EQ(dcd.address(), 9U);
}

TEST_F(pal_mock_dcd, disconnect_discards_pending_address)
{
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(dcd.set_address(9U), error::ok);
    ASSERT_EQ(dcd.disconnect(), error::ok);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
}

// ── open / close ────────────────────────────────────────────

TEST_F(pal_mock_dcd, open_endpoint_success)
{
    constexpr dcd_endpoint_config config{k_ep1_in, transfer_type::interrupt, 64U, 1U, 4U};
    EXPECT_EQ(dcd.open_endpoint(config), error::ok);
    EXPECT_TRUE(dcd.is_open(k_ep1_in));
    EXPECT_FALSE(dcd.is_open(k_ep1_out));
    EXPECT_EQ(dcd.open_endpoint_count(), 1U);
    const auto stored = dcd.endpoint_config(k_ep1_in);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored.value().type, transfer_type::interrupt);
    EXPECT_EQ(stored.value().interval, 4U);
    EXPECT_EQ(dcd.last_call().value().config.address, k_ep1_in);
}

TEST_F(pal_mock_dcd, open_endpoint_in_and_out_of_same_number_are_independent)
{
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_out)), error::ok);
    EXPECT_EQ(dcd.open_endpoint_count(), 2U);
}

TEST_F(pal_mock_dcd, open_endpoint_twice_is_already_exists)
{
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::already_exists);
}

TEST_F(pal_mock_dcd, open_ep0_is_already_exists)
{
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep0_in)), error::already_exists);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep0_out)), error::already_exists);
}

TEST_F(pal_mock_dcd, open_endpoint_rejects_invalid_configs)
{
    // Reserved bits 6..4 of bEndpointAddress set (USB-2.0 Table 9-13).
    EXPECT_EQ(dcd.open_endpoint(bulk(endpoint_address{0x91U})), error::invalid_argument);
    // Contract: open_endpoint is for non-control endpoints.
    EXPECT_EQ(dcd.open_endpoint({k_ep1_in, transfer_type::control, 64U, 1U, 0U}),
              error::invalid_argument);
    // wMaxPacketSize bits 10..0: zero and values above 2047 are not encodable/usable.
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in, 0U)), error::invalid_argument);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in, 0x800U)), error::invalid_argument);
    // Table 9-13 bits 12..11: 1..3 transactions per microframe.
    EXPECT_EQ(dcd.open_endpoint({k_ep1_in, transfer_type::isochronous, 1024U, 0U, 1U}),
              error::invalid_argument);
    EXPECT_EQ(dcd.open_endpoint({k_ep1_in, transfer_type::isochronous, 1024U, 4U, 1U}),
              error::invalid_argument);
    EXPECT_EQ(dcd.open_endpoint({k_ep1_in, transfer_type::isochronous, 1024U, 3U, 1U}), error::ok);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep2_out, 0x7FFU)), error::ok);
}

TEST(pal_mock_dcd_basic, open_endpoint_beyond_endpoint_count_is_invalid_argument)
{
    mock_dcd mock{dcd_capabilities{speed::full, 4U, false, false}};
    ASSERT_EQ(mock.init(), error::ok);
    EXPECT_EQ(mock.open_endpoint(bulk(endpoint_address{3U, direction::in}, 64U)), error::ok);
    EXPECT_EQ(mock.open_endpoint(bulk(endpoint_address{4U, direction::in}, 64U)),
              error::invalid_argument);
}

TEST_F(pal_mock_dcd, close_endpoint)
{
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    EXPECT_EQ(dcd.close_endpoint(k_ep1_in), error::ok);
    EXPECT_FALSE(dcd.is_open(k_ep1_in));
    EXPECT_EQ(dcd.close_endpoint(k_ep1_in), error::not_found);
    EXPECT_EQ(dcd.close_endpoint(endpoint_address{0x71U}), error::not_found);
    EXPECT_EQ(dcd.last_call().value().endpoint.raw(), 0x71U);
}

TEST_F(pal_mock_dcd, close_ep0_is_invalid_argument)
{
    EXPECT_EQ(dcd.close_endpoint(k_ep0_in), error::invalid_argument);
    EXPECT_TRUE(dcd.is_open(k_ep0_in));
}

TEST_F(pal_mock_dcd, close_endpoint_cancels_pending_transfer)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_out)), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep1_out, buffer), error::ok);
    ASSERT_EQ(dcd.close_endpoint(k_ep1_out), error::ok);
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep1_out);
    EXPECT_EQ(event.status, transfer_status::cancelled);
}

TEST_F(pal_mock_dcd, reopen_after_close_works)
{
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep1_in), error::ok);
    ASSERT_EQ(dcd.close_endpoint(k_ep1_in), error::ok);
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in, 64U)), error::ok);
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
    EXPECT_EQ(dcd.endpoint_config(k_ep1_in).value().max_packet_size, 64U);
}

TEST_F(pal_mock_dcd, endpoint_config_of_closed_endpoint_is_not_found)
{
    EXPECT_EQ(dcd.endpoint_config(k_ep1_in).err(), error::not_found);
    EXPECT_EQ(dcd.endpoint_config(endpoint_address{0x70U}).err(), error::not_found);
}

// ── submit_transfer ─────────────────────────────────────────

TEST_F(pal_mock_dcd, submit_records_buffer_and_marks_pending)
{
    std::array<uint8_t, 3> buffer{1U, 2U, 3U};
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    EXPECT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_FALSE(dcd.has_pending(k_ep0_out));
    const std::span<uint8_t> pending = dcd.pending_buffer(k_ep0_in);
    EXPECT_EQ(pending.data(), buffer.data());
    EXPECT_EQ(pending.size(), 3U);
    const auto call = dcd.last_call().value();
    EXPECT_EQ(call.method, dcd_method::submit_transfer);
    EXPECT_EQ(call.endpoint, k_ep0_in);
    EXPECT_EQ(call.buffer.data(), buffer.data());
    EXPECT_EQ(call.result, error::ok);
}

TEST_F(pal_mock_dcd, submit_zero_length_packet)
{
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    EXPECT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
}

TEST_F(pal_mock_dcd, second_submit_on_same_endpoint_is_busy)
{
    std::array<uint8_t, 4> first{};
    std::array<uint8_t, 4> second{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, first), error::ok);
    EXPECT_EQ(dcd.submit_transfer(k_ep0_out, second), error::busy);
    EXPECT_EQ(dcd.pending_buffer(k_ep0_out).data(), first.data());
    // The opposite direction of the same number is a separate endpoint.
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, second), error::ok);
}

TEST_F(pal_mock_dcd, submit_on_closed_endpoint_is_not_found)
{
    std::array<uint8_t, 4> buffer{};
    EXPECT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::not_found);
}

TEST_F(pal_mock_dcd, submit_with_reserved_address_bits_is_invalid_argument)
{
    std::array<uint8_t, 4> buffer{};
    EXPECT_EQ(dcd.submit_transfer(endpoint_address{0x10U}, buffer), error::invalid_argument);
}

TEST_F(pal_mock_dcd, submit_on_stalled_endpoint_is_stall)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep1_in), error::ok);
    EXPECT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::stall);
    ASSERT_EQ(dcd.clear_stall(k_ep1_in), error::ok);
    EXPECT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
}

// ── stall ───────────────────────────────────────────────────

TEST_F(pal_mock_dcd, stall_and_clear)
{
    EXPECT_EQ(dcd.stall_endpoint(k_ep0_in), error::ok);
    EXPECT_TRUE(dcd.is_stalled(k_ep0_in));
    EXPECT_FALSE(dcd.is_stalled(k_ep0_out));
    EXPECT_EQ(dcd.clear_stall(k_ep0_in), error::ok);
    EXPECT_FALSE(dcd.is_stalled(k_ep0_in));
}

TEST_F(pal_mock_dcd, stall_and_clear_on_closed_endpoint_are_not_found)
{
    EXPECT_EQ(dcd.stall_endpoint(k_ep1_in), error::not_found);
    EXPECT_EQ(dcd.clear_stall(k_ep1_in), error::not_found);
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
}

TEST_F(pal_mock_dcd, setup_clears_ep0_protocol_stall)
{
    // USB-2.0 §8.5.3.4: an EP0 protocol stall clears on the next SETUP.
    ASSERT_EQ(dcd.stall_endpoint(k_ep0_in), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep0_out), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x80U, 0x06U, 0x0100U, 0x0000U, 0x0040U}), error::ok);
    EXPECT_FALSE(dcd.is_stalled(k_ep0_in));
    EXPECT_FALSE(dcd.is_stalled(k_ep0_out));
}

TEST_F(pal_mock_dcd, setup_cancels_pending_ep0_in_stage_first)
{
    // USB-2.0 §5.5.5 (p. 43): a new SETUP aborts the previous control transfer's stages.
    std::array<uint8_t, 18> descriptor{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, descriptor), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x80U, 0x06U, 0x0200U, 0x0000U, 0x0009U}), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));

    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_in);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    EXPECT_EQ(event.actual_length, 0U);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::setup_received);
    EXPECT_EQ(event.setup.w_value, 0x0200U);
    EXPECT_FALSE(dcd.poll_event(event));
}

TEST_F(pal_mock_dcd, setup_cancels_pending_ep0_out_stage_first)
{
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, buffer), error::ok);
    ASSERT_EQ(dcd.inject_setup({}), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_out));

    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_out);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::setup_received);
    EXPECT_FALSE(dcd.poll_event(event));
}

TEST_F(pal_mock_dcd, setup_cancels_both_pending_ep0_stages_first)
{
    std::array<uint8_t, 8> out_buffer{};
    std::array<uint8_t, 8> in_buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, out_buffer), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, in_buffer), error::ok);
    ASSERT_EQ(dcd.inject_setup({}), error::ok);

    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_out);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_in);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::setup_received);
    EXPECT_FALSE(dcd.poll_event(event));
    // EP0 is free for the new control transfer.
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, in_buffer), error::ok);
}

TEST_F(pal_mock_dcd, setup_leaves_other_endpoints_pending)
{
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    ASSERT_EQ(dcd.inject_setup({}), error::ok);
    EXPECT_TRUE(dcd.has_pending(k_ep1_in));
    EXPECT_EQ(dcd.pending_event_count(), 1U);
}

TEST_F(pal_mock_dcd, setup_without_room_changes_nothing)
{
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    ASSERT_EQ(dcd.set_address(4U), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep0_out), error::ok);
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    EXPECT_EQ(dcd.inject_setup({}), error::queue_full);
    EXPECT_TRUE(dcd.has_pending(k_ep0_in));
    EXPECT_TRUE(dcd.is_stalled(k_ep0_out));
    EXPECT_EQ(dcd.pending_address().value(), 4U);
}

TEST_F(pal_mock_dcd, setup_does_not_clear_other_stalls)
{
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep1_in), error::ok);
    ASSERT_EQ(dcd.inject_setup({}), error::ok);
    EXPECT_TRUE(dcd.is_stalled(k_ep1_in));
}

// ── remote wakeup ───────────────────────────────────────────

TEST_F(pal_mock_dcd, remote_wakeup_requires_suspend)
{
    EXPECT_EQ(dcd.remote_wakeup(), error::invalid_state);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    EXPECT_TRUE(dcd.is_suspended());
    EXPECT_EQ(dcd.remote_wakeup(), error::ok);
    EXPECT_FALSE(dcd.is_suspended());
}

TEST(pal_mock_dcd_basic, remote_wakeup_unsupported_by_capabilities)
{
    mock_dcd mock{dcd_capabilities{speed::full, 4U, false, false}};
    ASSERT_EQ(mock.init(), error::ok);
    ASSERT_EQ(mock.inject_suspend(), error::ok);
    EXPECT_EQ(mock.remote_wakeup(), error::unsupported);
}

TEST_F(pal_mock_dcd, resume_and_bus_reset_leave_suspend)
{
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    EXPECT_FALSE(dcd.is_suspended());
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    EXPECT_FALSE(dcd.is_suspended());
}

// ── events ──────────────────────────────────────────────────

TEST_F(pal_mock_dcd, poll_with_no_events_returns_false)
{
    dcd_event event{};
    event.frame_number = 77U;
    EXPECT_FALSE(dcd.poll_event(event));
    EXPECT_EQ(event.frame_number, 77U);
}

TEST_F(pal_mock_dcd, injected_events_are_delivered_in_order)
{
    ASSERT_EQ(dcd.inject_vbus(true), error::ok);
    ASSERT_EQ(dcd.inject_bus_reset(speed::high), error::ok);
    ASSERT_EQ(dcd.inject_setup({0x00U, 0x05U, 0x0007U, 0x0000U, 0x0000U}), error::ok);
    ASSERT_EQ(dcd.inject_sof(0x7FFU), error::ok);
    ASSERT_EQ(dcd.inject_suspend(), error::ok);
    ASSERT_EQ(dcd.inject_resume(), error::ok);
    EXPECT_EQ(dcd.pending_event_count(), 6U);

    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::vbus_changed);
    EXPECT_TRUE(event.vbus_present);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::bus_reset);
    EXPECT_EQ(event.bus_speed, speed::high);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::setup_received);
    EXPECT_EQ(event.setup.b_request, 0x05U);
    EXPECT_EQ(event.setup.w_value, 7U);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::sof);
    EXPECT_EQ(event.frame_number, 0x7FFU);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::suspend);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::resume);
    EXPECT_FALSE(dcd.poll_event(event));
    EXPECT_EQ(dcd.pending_event_count(), 0U);
}

TEST_F(pal_mock_dcd, generic_inject_event)
{
    dcd_event scripted{};
    scripted.type = dcd_event_type::transfer_complete;
    scripted.endpoint = k_ep2_out;
    scripted.status = transfer_status::failed;
    scripted.actual_length = 12U;
    ASSERT_EQ(dcd.inject_event(scripted), error::ok);
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.endpoint, k_ep2_out);
    EXPECT_EQ(event.status, transfer_status::failed);
    EXPECT_EQ(event.actual_length, 12U);
}

TEST_F(pal_mock_dcd, event_queue_is_bounded)
{
    for (size_t i = 0U; i < mock_dcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(static_cast<uint16_t>(i)), error::ok);
    }
    EXPECT_EQ(dcd.inject_sof(99U), error::queue_full);
    EXPECT_EQ(dcd.inject_setup({}), error::queue_full);
    EXPECT_EQ(dcd.pending_event_count(), mock_dcd::k_event_capacity);
    dcd.clear_events();
    EXPECT_EQ(dcd.pending_event_count(), 0U);
}

TEST_F(pal_mock_dcd, failed_suspend_injection_does_not_change_state)
{
    for (size_t i = 0U; i < mock_dcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(0U), error::ok);
    }
    ASSERT_EQ(dcd.stall_endpoint(k_ep0_in), error::ok);
    EXPECT_EQ(dcd.inject_suspend(), error::queue_full);
    EXPECT_FALSE(dcd.is_suspended());
    EXPECT_EQ(dcd.inject_setup({}), error::queue_full);
    EXPECT_TRUE(dcd.is_stalled(k_ep0_in));
}

// ── completion reservation (DD-009) ─────────────────────────

/// Drain the queue, returning how many transfer_complete events arrived for @p endpoint.
size_t drain_completions(mock_dcd& dcd, const endpoint_address endpoint,
                         const transfer_status status)
{
    size_t count = 0U;
    dcd_event event{};
    for (size_t i = 0U; i < mock_dcd::k_event_capacity + 1U && dcd.poll_event(event); ++i)
    {
        const bool match = event.type == dcd_event_type::transfer_complete &&
                           event.endpoint == endpoint && event.status == status;
        count += match ? 1U : 0U;
    }
    return count;
}

TEST_F(pal_mock_dcd, scripted_events_cannot_use_a_reserved_completion_slot)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    for (size_t i = 0U; i + 1U < mock_dcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(0U), error::ok);
    }
    dcd_event scripted{};
    scripted.type = dcd_event_type::sof;
    EXPECT_EQ(dcd.inject_sof(0U), error::queue_full);
    EXPECT_EQ(dcd.inject_event(scripted), error::queue_full);
    EXPECT_EQ(dcd.inject_vbus(true), error::queue_full);
    EXPECT_EQ(dcd.pending_event_count(), mock_dcd::k_event_capacity - 1U);
}

TEST_F(pal_mock_dcd, submit_is_busy_when_no_completion_slot_can_be_reserved)
{
    std::array<uint8_t, 4> buffer{};
    for (size_t i = 0U; i < mock_dcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(0U), error::ok);
    }
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::busy);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
}

TEST_F(pal_mock_dcd, disconnect_with_full_queue_still_delivers_one_cancellation)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    ASSERT_EQ(dcd.disconnect(), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    EXPECT_EQ(dcd.pending_event_count(), mock_dcd::k_event_capacity);
    EXPECT_EQ(drain_completions(dcd, k_ep0_in, transfer_status::cancelled), 1U);
}

TEST_F(pal_mock_dcd, close_with_full_queue_still_delivers_one_cancellation)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep1_in, buffer), error::ok);
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    ASSERT_EQ(dcd.close_endpoint(k_ep1_in), error::ok);
    EXPECT_EQ(drain_completions(dcd, k_ep1_in, transfer_status::cancelled), 1U);
}

TEST_F(pal_mock_dcd, every_accepted_transfer_yields_exactly_one_completion)
{
    std::array<uint8_t, 4> buffer{};
    constexpr std::array<endpoint_address, 4> endpoints{k_ep0_out, k_ep0_in, k_ep1_in, k_ep2_out};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep2_out)), error::ok);
    for (const endpoint_address ep : endpoints)
    {
        ASSERT_EQ(dcd.submit_transfer(ep, buffer), error::ok);
    }
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    // One completes normally, a SETUP cannot fit, then a close and init cancel the rest.
    ASSERT_EQ(dcd.complete_transfer(k_ep1_in, 4U), error::ok);
    EXPECT_EQ(dcd.inject_setup({}), error::queue_full);
    ASSERT_EQ(dcd.close_endpoint(k_ep2_out), error::ok);
    ASSERT_EQ(dcd.init(), error::ok);

    std::array<size_t, 4> seen{};
    dcd_event event{};
    for (size_t i = 0U; i < mock_dcd::k_event_capacity && dcd.poll_event(event); ++i)
    {
        for (size_t e = 0U; e < endpoints.size(); ++e)
        {
            const bool match =
                event.type == dcd_event_type::transfer_complete && event.endpoint == endpoints[e];
            seen[e] += match ? 1U : 0U;
        }
    }
    for (const size_t count : seen)
    {
        EXPECT_EQ(count, 1U);
    }
}

// ── bus reset ───────────────────────────────────────────────

TEST_F(pal_mock_dcd, bus_reset_cancels_transfers_resets_address_and_stalls)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.set_address(12U), error::ok);
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    ASSERT_EQ(dcd.stall_endpoint(k_ep1_in), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, buffer), error::ok);

    ASSERT_EQ(dcd.inject_bus_reset(speed::full), error::ok);
    EXPECT_EQ(dcd.address(), 0U);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
    EXPECT_FALSE(dcd.is_stalled(k_ep1_in));
    EXPECT_FALSE(dcd.has_pending(k_ep0_out));
    EXPECT_TRUE(dcd.is_open(k_ep1_in));

    // Cancellations of in-flight work come first, then the reset itself.
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_out);
    EXPECT_EQ(event.status, transfer_status::cancelled);
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::bus_reset);
    EXPECT_EQ(event.bus_speed, speed::full);
    EXPECT_FALSE(dcd.poll_event(event));
}

TEST_F(pal_mock_dcd, bus_reset_without_room_changes_nothing)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.set_address(12U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, buffer), error::ok);
    for (size_t i = 0U; i + 1U < mock_dcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(dcd.inject_sof(0U), error::ok);
    }
    // The last slot is reserved for the cancellation, leaving no room for bus_reset itself.
    EXPECT_EQ(dcd.inject_bus_reset(speed::high), error::queue_full);
    EXPECT_EQ(dcd.pending_address().value(), 12U);
    EXPECT_TRUE(dcd.has_pending(k_ep0_out));
}

// ── transfer completion scripting ───────────────────────────

TEST_F(pal_mock_dcd, complete_in_transfer)
{
    std::array<uint8_t, 18> descriptor{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, descriptor), error::ok);
    EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 18U), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::transfer_complete);
    EXPECT_EQ(event.endpoint, k_ep0_in);
    EXPECT_EQ(event.status, transfer_status::completed);
    EXPECT_EQ(event.actual_length, 18U);
}

TEST_F(pal_mock_dcd, complete_with_explicit_status)
{
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 0U, transfer_status::stalled), error::ok);
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.status, transfer_status::stalled);
    EXPECT_EQ(event.actual_length, 0U);
}

TEST_F(pal_mock_dcd, complete_without_pending_is_not_found)
{
    EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::not_found);
    EXPECT_EQ(dcd.complete_transfer(k_ep1_in, 0U), error::not_found);
    EXPECT_EQ(dcd.complete_transfer(endpoint_address{0x7FU}, 0U), error::not_found);
}

TEST_F(pal_mock_dcd, complete_longer_than_buffer_is_invalid_argument)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 5U), error::invalid_argument);
    EXPECT_TRUE(dcd.has_pending(k_ep0_in));
}

TEST_F(pal_mock_dcd, complete_succeeds_with_scripted_queue_full)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 4U), error::ok);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    EXPECT_EQ(drain_completions(dcd, k_ep0_in, transfer_status::completed), 1U);
}

TEST_F(pal_mock_dcd, complete_out_succeeds_with_scripted_queue_full)
{
    std::array<uint8_t, 4> buffer{};
    constexpr std::array<uint8_t, 2> host_data{1U, 2U};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, buffer), error::ok);
    while (dcd.inject_sof(0U) == error::ok)
    {
    }
    EXPECT_EQ(dcd.complete_out_transfer(k_ep0_out, host_data), error::ok);
    EXPECT_EQ(buffer[1], 2U);
    EXPECT_EQ(drain_completions(dcd, k_ep0_out, transfer_status::completed), 1U);
}

TEST_F(pal_mock_dcd, complete_out_transfer_copies_host_data)
{
    std::array<uint8_t, 8> buffer{};
    ASSERT_EQ(dcd.open_endpoint(bulk(k_ep1_out)), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep1_out, buffer), error::ok);
    constexpr std::array<uint8_t, 3> host_data{0xAAU, 0xBBU, 0xCCU};
    EXPECT_EQ(dcd.complete_out_transfer(k_ep1_out, host_data), error::ok);
    EXPECT_EQ(buffer[0], 0xAAU);
    EXPECT_EQ(buffer[2], 0xCCU);
    EXPECT_EQ(buffer[3], 0x00U);
    dcd_event event{};
    ASSERT_TRUE(dcd.poll_event(event));
    EXPECT_EQ(event.endpoint, k_ep1_out);
    EXPECT_EQ(event.actual_length, 3U);
    EXPECT_EQ(event.status, transfer_status::completed);
}

TEST_F(pal_mock_dcd, complete_out_transfer_rejects_misuse)
{
    std::array<uint8_t, 2> buffer{};
    constexpr std::array<uint8_t, 3> too_much{1U, 2U, 3U};
    EXPECT_EQ(dcd.complete_out_transfer(k_ep0_out, too_much), error::not_found);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_out, buffer), error::ok);
    EXPECT_EQ(dcd.complete_out_transfer(k_ep0_out, too_much), error::invalid_length);
    EXPECT_EQ(buffer[0], 0U);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    EXPECT_EQ(dcd.complete_out_transfer(k_ep0_in, std::span<const uint8_t>{}),
              error::invalid_argument);
}

TEST_F(pal_mock_dcd, resubmit_after_completion)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 4U), error::ok);
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
}

TEST_F(pal_mock_dcd, pending_buffer_of_idle_endpoint_is_empty)
{
    EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
    EXPECT_TRUE(dcd.pending_buffer(endpoint_address{0x70U}).empty());
    EXPECT_FALSE(dcd.has_pending(endpoint_address{0x70U}));
    EXPECT_FALSE(dcd.is_open(endpoint_address{0x70U}));
    EXPECT_FALSE(dcd.is_stalled(endpoint_address{0x70U}));
}

// ── forced results ──────────────────────────────────────────

TEST_F(pal_mock_dcd, fail_next_is_one_shot_and_has_no_side_effects)
{
    std::array<uint8_t, 4> buffer{};
    dcd.fail_next(dcd_method::submit_transfer, error::io_error);
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::io_error);
    EXPECT_FALSE(dcd.has_pending(k_ep0_in));
    EXPECT_EQ(dcd.last_call().value().result, error::io_error);
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
}

TEST_F(pal_mock_dcd, set_result_is_sticky_until_cleared)
{
    dcd.set_result(dcd_method::set_address, error::invalid_argument);
    EXPECT_EQ(dcd.set_address(1U), error::invalid_argument);
    EXPECT_EQ(dcd.set_address(2U), error::invalid_argument);
    EXPECT_EQ(dcd.pending_address().err(), error::not_found);
    dcd.set_result(dcd_method::set_address, error::ok);
    EXPECT_EQ(dcd.set_address(3U), error::ok);
    EXPECT_EQ(dcd.pending_address().value(), 3U);
}

TEST_F(pal_mock_dcd, fail_next_takes_precedence_over_set_result)
{
    dcd.set_result(dcd_method::connect, error::io_error);
    dcd.fail_next(dcd_method::connect, error::busy);
    EXPECT_EQ(dcd.connect(), error::busy);
    EXPECT_EQ(dcd.connect(), error::io_error);
}

TEST_F(pal_mock_dcd, clear_results_restores_normal_behaviour)
{
    dcd.set_result(dcd_method::open_endpoint, error::table_full);
    dcd.fail_next(dcd_method::stall_endpoint, error::not_found);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::table_full);
    dcd.clear_results();
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::ok);
    EXPECT_EQ(dcd.stall_endpoint(k_ep0_in), error::ok);
}

TEST_F(pal_mock_dcd, every_method_can_be_forced)
{
    std::array<uint8_t, 4> buffer{};
    dcd.set_result(dcd_method::init, error::io_error);
    dcd.set_result(dcd_method::connect, error::io_error);
    dcd.set_result(dcd_method::disconnect, error::io_error);
    dcd.set_result(dcd_method::set_address, error::io_error);
    dcd.set_result(dcd_method::open_endpoint, error::io_error);
    dcd.set_result(dcd_method::close_endpoint, error::io_error);
    dcd.set_result(dcd_method::submit_transfer, error::io_error);
    dcd.set_result(dcd_method::stall_endpoint, error::io_error);
    dcd.set_result(dcd_method::clear_stall, error::io_error);
    dcd.set_result(dcd_method::remote_wakeup, error::io_error);
    EXPECT_EQ(dcd.init(), error::io_error);
    EXPECT_EQ(dcd.connect(), error::io_error);
    EXPECT_EQ(dcd.disconnect(), error::io_error);
    EXPECT_EQ(dcd.set_address(1U), error::io_error);
    EXPECT_EQ(dcd.open_endpoint(bulk(k_ep1_in)), error::io_error);
    EXPECT_EQ(dcd.close_endpoint(k_ep1_in), error::io_error);
    EXPECT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::io_error);
    EXPECT_EQ(dcd.stall_endpoint(k_ep0_in), error::io_error);
    EXPECT_EQ(dcd.clear_stall(k_ep0_in), error::io_error);
    EXPECT_EQ(dcd.remote_wakeup(), error::io_error);
    // A forced init failure leaves the previous initialised state alone.
    EXPECT_TRUE(dcd.is_initialised());
}

// ── call log ────────────────────────────────────────────────

TEST_F(pal_mock_dcd, call_log_records_every_mutating_call_in_order)
{
    std::array<uint8_t, 4> buffer{};
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(dcd.set_address(4U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, buffer), error::busy);
    ASSERT_EQ(dcd.call_count(), 4U);
    EXPECT_EQ(dcd.call(0U).value().method, dcd_method::connect);
    EXPECT_EQ(dcd.call(1U).value().method, dcd_method::set_address);
    EXPECT_EQ(dcd.call(2U).value().result, error::ok);
    EXPECT_EQ(dcd.call(3U).value().result, error::busy);
    EXPECT_EQ(dcd.call(4U).err(), error::not_found);
    EXPECT_EQ(dcd.count_of(dcd_method::submit_transfer), 2U);
    EXPECT_EQ(dcd.count_of(dcd_method::remote_wakeup), 0U);
}

TEST_F(pal_mock_dcd, set_address_is_logged_before_the_status_stage)
{
    // The pattern the device stack tests will assert for USB-2.0 §9.4.6.
    ASSERT_EQ(dcd.set_address(7U), error::ok);
    ASSERT_EQ(dcd.submit_transfer(k_ep0_in, std::span<uint8_t>{}), error::ok);
    EXPECT_EQ(dcd.call(0U).value().method, dcd_method::set_address);
    EXPECT_EQ(dcd.call(1U).value().method, dcd_method::submit_transfer);
    EXPECT_TRUE(dcd.call(1U).value().buffer.empty());
}

TEST_F(pal_mock_dcd, call_log_is_bounded)
{
    for (size_t i = 0U; i < mock_dcd::k_log_capacity + 3U; ++i)
    {
        ASSERT_EQ(dcd.set_address(1U), error::ok);
    }
    EXPECT_EQ(dcd.call_count(), mock_dcd::k_log_capacity);
    EXPECT_EQ(dcd.dropped_call_count(), 3U);
    dcd.clear_calls();
    EXPECT_EQ(dcd.call_count(), 0U);
    EXPECT_EQ(dcd.dropped_call_count(), 0U);
    EXPECT_FALSE(dcd.last_call().has_value());
}

// ── scripted enumeration walk-through ───────────────────────

TEST(pal_mock_dcd_basic, scripted_get_descriptor_exchange)
{
    mock_dcd mock{};
    ASSERT_EQ(mock.init(), error::ok);
    ASSERT_EQ(mock.connect(), error::ok);
    ASSERT_EQ(mock.inject_bus_reset(speed::high), error::ok);
    ASSERT_EQ(mock.inject_setup({0x80U, 0x06U, 0x0100U, 0x0000U, 0x0040U}), error::ok);

    // Stack side: drain events and answer the request.
    std::array<uint8_t, 18> descriptor{18U, 1U};
    dcd_event event{};
    ASSERT_TRUE(mock.poll_event(event));
    EXPECT_EQ(event.type, dcd_event_type::bus_reset);
    ASSERT_TRUE(mock.poll_event(event));
    ASSERT_EQ(event.type, dcd_event_type::setup_received);
    ASSERT_EQ(mock.submit_transfer(k_ep0_in, descriptor), error::ok);

    // Host side: the data stage was taken, then the status OUT is primed.
    EXPECT_EQ(mock.pending_buffer(k_ep0_in)[0], 18U);
    ASSERT_EQ(mock.complete_transfer(k_ep0_in, 18U), error::ok);
    ASSERT_TRUE(mock.poll_event(event));
    EXPECT_EQ(event.actual_length, 18U);
    ASSERT_EQ(mock.submit_transfer(k_ep0_out, std::span<uint8_t>{}), error::ok);
    ASSERT_EQ(mock.complete_out_transfer(k_ep0_out, std::span<const uint8_t>{}), error::ok);
    ASSERT_TRUE(mock.poll_event(event));
    EXPECT_EQ(event.endpoint, k_ep0_out);
    EXPECT_EQ(event.actual_length, 0U);
}

} // namespace
