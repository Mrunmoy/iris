// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/error.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/mock/mock_host_controller.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::pal::hcd_capabilities;
using iris::pal::hcd_event;
using iris::pal::hcd_event_type;
using iris::pal::hcd_transfer_handle;
using iris::pal::hcd_transfer_request;
using iris::pal::hcd_transfer_status;
using iris::pal::mock::hcd_method;
using iris::usb::endpoint_address;
using iris::usb::setup_packet;
using iris::usb::speed;
using iris::usb::transfer_type;

using mock_hcd = iris::pal::mock::mock_host_controller<16, 8, 4, 2>;

constexpr endpoint_address k_ep0{0x00U};
constexpr endpoint_address k_ep1_in{0x81U};
constexpr endpoint_address k_ep2_out{0x02U};

hcd_transfer_request control_request(const setup_packet& setup, const std::span<uint8_t> buffer,
                                     const uint8_t device = 0U, const uint8_t port = 1U)
{
    hcd_transfer_request request{};
    request.device_address = device;
    request.root_port = port;
    request.endpoint = k_ep0;
    request.type = transfer_type::control;
    request.max_packet_size = 64U;
    request.setup = &setup;
    request.buffer = buffer;
    return request;
}

hcd_transfer_request bulk_request(const endpoint_address endpoint, const std::span<uint8_t> buffer,
                                  const uint8_t device = 1U, const uint8_t port = 1U)
{
    hcd_transfer_request request{};
    request.device_address = device;
    request.root_port = port;
    request.endpoint = endpoint;
    request.type = transfer_type::bulk;
    request.device_speed = speed::high;
    request.max_packet_size = 512U;
    request.buffer = buffer;
    return request;
}

hcd_transfer_request periodic_request(const transfer_type type, const speed device_speed,
                                      const uint16_t mps, const uint8_t transactions,
                                      const std::span<uint8_t> buffer)
{
    hcd_transfer_request request{};
    request.device_address = 1U;
    request.root_port = 1U;
    request.endpoint = k_ep1_in;
    request.type = type;
    request.device_speed = device_speed;
    request.max_packet_size = mps;
    request.transactions_per_microframe = transactions;
    request.interval = 1U;
    request.buffer = buffer;
    return request;
}

constexpr setup_packet k_get_device_descriptor{0x80U, 0x06U, 0x0100U, 0x0000U, 0x0040U};
constexpr setup_packet k_set_address{0x00U, 0x05U, 0x0003U, 0x0000U, 0x0000U};

/// Test fixture: a mock that has already been initialised.
class pal_mock_hcd : public ::testing::Test
{
protected:
    void SetUp() override
    {
        ASSERT_EQ(hcd.init(), error::ok);
        hcd.clear_calls();
    }

    hcd_transfer_handle submit_ok(const hcd_transfer_request& request)
    {
        const auto handle = hcd.submit_transfer(request);
        EXPECT_TRUE(handle.has_value());
        return handle.value_or(hcd_transfer_handle{});
    }

    mock_hcd hcd{};
    std::array<uint8_t, 64> buffer{};
};

// ── construction and contract ───────────────────────────────

TEST(pal_mock_hcd_basic, implements_the_contract)
{
    mock_hcd mock{};
    iris::pal::host_controller& contract = mock;
    EXPECT_EQ(contract.init(), error::ok);
    EXPECT_TRUE(mock.is_initialised());
}

TEST(pal_mock_hcd_basic, default_capabilities_follow_template_capacities)
{
    const mock_hcd mock{};
    EXPECT_EQ(mock.capabilities().max_speed, speed::high);
    EXPECT_EQ(mock.capabilities().root_port_count, 2U);
    EXPECT_EQ(mock.capabilities().max_pending_transfers, 4U);
    EXPECT_TRUE(mock.capabilities().split_transactions);
}

TEST(pal_mock_hcd_basic, capabilities_are_clamped_to_capacities)
{
    const mock_hcd mock{hcd_capabilities{speed::full, 9U, 100U, false}};
    EXPECT_EQ(mock.capabilities().max_speed, speed::full);
    EXPECT_EQ(mock.capabilities().root_port_count, 2U);
    EXPECT_EQ(mock.capabilities().max_pending_transfers, 4U);
    EXPECT_FALSE(mock.capabilities().split_transactions);
}

TEST(pal_mock_hcd_basic, operations_before_init_are_invalid_state)
{
    mock_hcd mock{};
    std::array<uint8_t, 8> data{};
    EXPECT_EQ(mock.set_port_power(1U, true), error::invalid_state);
    EXPECT_EQ(mock.reset_port(1U), error::invalid_state);
    EXPECT_EQ(mock.submit_transfer(bulk_request(k_ep1_in, data)).err(), error::invalid_state);
    EXPECT_EQ(mock.cancel_transfer(hcd_transfer_handle{1U}), error::not_found);
    EXPECT_EQ(mock.call_count(), 4U);
}

TEST_F(pal_mock_hcd, init_can_be_forced_to_fail)
{
    mock_hcd mock{};
    mock.fail_next(hcd_method::init, error::io_error);
    EXPECT_EQ(mock.init(), error::io_error);
    EXPECT_FALSE(mock.is_initialised());
    EXPECT_EQ(mock.init(), error::ok);
}

TEST_F(pal_mock_hcd, init_resets_ports_and_transfers)
{
    ASSERT_EQ(hcd.set_port_power(1U, true), error::ok);
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    ASSERT_EQ(hcd.init(), error::ok);
    EXPECT_FALSE(hcd.is_port_powered(1U));
    EXPECT_FALSE(hcd.is_port_connected(1U));
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    EXPECT_EQ(hcd.pending_request(handle).err(), error::not_found);
    // Scripted events survive re-initialisation and the transfer still completes (DD-009).
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_connected);
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::transfer_complete);
    EXPECT_EQ(event.handle, handle);
    EXPECT_EQ(event.status, hcd_transfer_status::cancelled);
    EXPECT_FALSE(hcd.poll_event(event));
}

// ── root ports ──────────────────────────────────────────────

TEST_F(pal_mock_hcd, set_port_power)
{
    EXPECT_EQ(hcd.set_port_power(2U, true), error::ok);
    EXPECT_TRUE(hcd.is_port_powered(2U));
    EXPECT_FALSE(hcd.is_port_powered(1U));
    EXPECT_EQ(hcd.set_port_power(2U, false), error::ok);
    EXPECT_FALSE(hcd.is_port_powered(2U));
    const auto call = hcd.last_call().value();
    EXPECT_EQ(call.method, hcd_method::set_port_power);
    EXPECT_EQ(call.port, 2U);
    EXPECT_FALSE(call.power_on);
}

TEST_F(pal_mock_hcd, ports_are_one_based)
{
    EXPECT_EQ(hcd.set_port_power(0U, true), error::not_found);
    EXPECT_EQ(hcd.set_port_power(3U, true), error::not_found);
    EXPECT_EQ(hcd.reset_port(0U), error::not_found);
    EXPECT_EQ(hcd.reset_port(3U), error::not_found);
    EXPECT_FALSE(hcd.is_port_powered(0U));
    EXPECT_FALSE(hcd.is_port_connected(3U));
    EXPECT_FALSE(hcd.is_port_resetting(3U));
}

TEST_F(pal_mock_hcd, reset_requires_a_connected_device)
{
    EXPECT_EQ(hcd.reset_port(1U), error::disconnected);
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    EXPECT_TRUE(hcd.is_port_connected(1U));
    EXPECT_EQ(hcd.reset_port(1U), error::ok);
    EXPECT_TRUE(hcd.is_port_resetting(1U));
}

TEST_F(pal_mock_hcd, port_reset_completion_reports_speed)
{
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    ASSERT_EQ(hcd.reset_port(1U), error::ok);
    ASSERT_EQ(hcd.complete_port_reset(1U, speed::low), error::ok);
    EXPECT_FALSE(hcd.is_port_resetting(1U));
    EXPECT_EQ(hcd.port_speed(1U).value(), speed::low);

    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_connected);
    EXPECT_EQ(event.port, 1U);
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_reset_complete);
    EXPECT_EQ(event.port, 1U);
    EXPECT_EQ(event.device_speed, speed::low);
    EXPECT_FALSE(hcd.poll_event(event));
}

TEST_F(pal_mock_hcd, port_speed_is_unknown_until_reset_completes)
{
    EXPECT_EQ(hcd.port_speed(1U).err(), error::not_found);
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    EXPECT_EQ(hcd.port_speed(1U).err(), error::not_found);
    EXPECT_EQ(hcd.port_speed(9U).err(), error::not_found);
}

TEST_F(pal_mock_hcd, complete_port_reset_rejects_misuse)
{
    EXPECT_EQ(hcd.complete_port_reset(5U, speed::full), error::not_found);
    EXPECT_EQ(hcd.complete_port_reset(1U, speed::full), error::invalid_state);
}

TEST_F(pal_mock_hcd, disconnect_clears_port_state)
{
    ASSERT_EQ(hcd.inject_connect(2U), error::ok);
    ASSERT_EQ(hcd.reset_port(2U), error::ok);
    ASSERT_EQ(hcd.complete_port_reset(2U, speed::high), error::ok);
    ASSERT_EQ(hcd.inject_disconnect(2U), error::ok);
    EXPECT_FALSE(hcd.is_port_connected(2U));
    EXPECT_FALSE(hcd.is_port_resetting(2U));
    EXPECT_EQ(hcd.port_speed(2U).err(), error::not_found);
    EXPECT_EQ(hcd.reset_port(2U), error::disconnected);

    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    ASSERT_TRUE(hcd.poll_event(event));
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_disconnected);
    EXPECT_EQ(event.port, 2U);
}

TEST_F(pal_mock_hcd, overcurrent_event)
{
    ASSERT_EQ(hcd.inject_overcurrent(1U), error::ok);
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_overcurrent);
    EXPECT_EQ(event.port, 1U);
}

TEST_F(pal_mock_hcd, port_injection_validates_port_numbers)
{
    EXPECT_EQ(hcd.inject_connect(0U), error::not_found);
    EXPECT_EQ(hcd.inject_disconnect(3U), error::not_found);
    EXPECT_EQ(hcd.inject_overcurrent(3U), error::not_found);
    EXPECT_EQ(hcd.pending_event_count(), 0U);
}

// ── submit_transfer ─────────────────────────────────────────

TEST_F(pal_mock_hcd, submit_returns_distinct_nonzero_handles)
{
    std::array<uint8_t, 8> other{};
    const hcd_transfer_handle a = submit_ok(bulk_request(k_ep1_in, buffer));
    const hcd_transfer_handle b = submit_ok(bulk_request(k_ep2_out, other));
    EXPECT_NE(a.value, 0U);
    EXPECT_NE(b.value, 0U);
    EXPECT_FALSE(a == b);
    EXPECT_EQ(hcd.pending_transfer_count(), 2U);
}

TEST_F(pal_mock_hcd, submit_stores_the_request)
{
    const hcd_transfer_handle handle = submit_ok(control_request(k_get_device_descriptor, buffer));
    const auto stored = hcd.pending_request(handle);
    ASSERT_TRUE(stored.has_value());
    EXPECT_EQ(stored.value().setup, &k_get_device_descriptor);
    EXPECT_EQ(stored.value().buffer.data(), buffer.data());
    EXPECT_EQ(stored.value().type, transfer_type::control);

    const auto call = hcd.last_call().value();
    EXPECT_EQ(call.method, hcd_method::submit_transfer);
    EXPECT_EQ(call.result, error::ok);
    EXPECT_EQ(call.handle, handle);
    EXPECT_EQ(call.request.setup, &k_get_device_descriptor);
}

TEST_F(pal_mock_hcd, submit_rejects_invalid_requests)
{
    hcd_transfer_request request = bulk_request(k_ep1_in, buffer);
    request.device_address = 128U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);

    request = bulk_request(endpoint_address{0x91U}, buffer);
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);

    request = bulk_request(k_ep1_in, buffer);
    request.max_packet_size = 0U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
    request.max_packet_size = 0x800U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);

    // Control transfers need SETUP data; other types must not carry one.
    request = control_request(k_get_device_descriptor, buffer);
    request.setup = nullptr;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
    request = bulk_request(k_ep1_in, buffer);
    request.setup = &k_get_device_descriptor;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);

    // root_port is 1-based and bounded by the reported root port count (DD-008).
    request = bulk_request(k_ep1_in, buffer, 1U, 0U);
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
    request = bulk_request(k_ep1_in, buffer, 1U, 3U);
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);

    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    EXPECT_EQ(hcd.last_call().value().result, error::invalid_argument);
}

TEST_F(pal_mock_hcd, one_pending_transfer_per_endpoint)
{
    std::array<uint8_t, 8> other{};
    submit_ok(bulk_request(k_ep1_in, buffer, 1U));
    EXPECT_EQ(hcd.submit_transfer(bulk_request(k_ep1_in, other, 1U)).err(), error::busy);
    // Same endpoint on another device, or the other direction, is independent.
    submit_ok(bulk_request(k_ep1_in, other, 2U));
    submit_ok(bulk_request(endpoint_address{0x01U}, other, 1U));
}

TEST_F(pal_mock_hcd, control_endpoint_is_busy_regardless_of_direction_bit)
{
    std::array<uint8_t, 8> other{};
    submit_ok(control_request(k_get_device_descriptor, buffer, 0U));
    hcd_transfer_request request = control_request(k_set_address, other, 0U);
    request.endpoint = endpoint_address{0x80U};
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::busy);
}

TEST_F(pal_mock_hcd, slots_are_bounded)
{
    std::array<uint8_t, 8> other{};
    for (uint8_t device = 1U; device <= mock_hcd::k_slot_capacity; ++device)
    {
        submit_ok(bulk_request(k_ep1_in, other, device));
    }
    EXPECT_EQ(hcd.submit_transfer(bulk_request(k_ep1_in, other, 100U)).err(), error::no_buffer);
}

TEST(pal_mock_hcd_basic, slot_limit_follows_capabilities)
{
    mock_hcd mock{hcd_capabilities{speed::high, 1U, 1U, true}};
    ASSERT_EQ(mock.init(), error::ok);
    std::array<uint8_t, 8> data{};
    ASSERT_TRUE(mock.submit_transfer(bulk_request(k_ep1_in, data, 1U)).has_value());
    EXPECT_EQ(mock.submit_transfer(bulk_request(k_ep1_in, data, 2U)).err(), error::no_buffer);
}

TEST_F(pal_mock_hcd, handles_are_not_reused_while_pending)
{
    std::array<uint8_t, 8> other{};
    const hcd_transfer_handle keep = submit_ok(bulk_request(k_ep1_in, buffer, 1U));
    for (int i = 0; i < 1000; ++i)
    {
        const hcd_transfer_handle transient = submit_ok(bulk_request(k_ep1_in, other, 2U));
        ASSERT_FALSE(transient == keep);
        ASSERT_EQ(hcd.cancel_transfer(transient), error::ok);
        hcd.clear_events();
    }
    EXPECT_TRUE(hcd.pending_request(keep).has_value());
}

TEST_F(pal_mock_hcd, find_pending_by_target)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep2_out, buffer, 9U));
    EXPECT_EQ(hcd.find_pending(9U, k_ep2_out).value(), handle);
    EXPECT_EQ(hcd.find_pending(9U, k_ep1_in).err(), error::not_found);
    EXPECT_EQ(hcd.find_pending(8U, k_ep2_out).err(), error::not_found);
}

// ── cancel_transfer ─────────────────────────────────────────

TEST_F(pal_mock_hcd, cancel_completes_as_cancelled)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    EXPECT_EQ(hcd.cancel_transfer(handle), error::ok);
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::transfer_complete);
    EXPECT_EQ(event.handle, handle);
    EXPECT_EQ(event.status, hcd_transfer_status::cancelled);
    EXPECT_EQ(event.actual_length, 0U);
    EXPECT_EQ(hcd.last_call().value().handle, handle);
}

TEST_F(pal_mock_hcd, cancel_unknown_handle_is_not_found)
{
    EXPECT_EQ(hcd.cancel_transfer(hcd_transfer_handle{0U}), error::not_found);
    EXPECT_EQ(hcd.cancel_transfer(hcd_transfer_handle{1234U}), error::not_found);
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    ASSERT_EQ(hcd.cancel_transfer(handle), error::ok);
    EXPECT_EQ(hcd.cancel_transfer(handle), error::not_found);
}

/// Drain the queue, returning how many transfer_complete events carried @p handle and @p status.
size_t drain_completions(mock_hcd& hcd, const hcd_transfer_handle handle,
                         const hcd_transfer_status status)
{
    size_t count = 0U;
    hcd_event event{};
    for (size_t i = 0U; i < mock_hcd::k_event_capacity + 1U && hcd.poll_event(event); ++i)
    {
        const bool match = event.type == hcd_event_type::transfer_complete &&
                           event.handle == handle && event.status == status;
        count += match ? 1U : 0U;
    }
    return count;
}

/// Fill every unreserved event slot with scripted over-current events.
void fill_scripted_events(mock_hcd& hcd)
{
    for (size_t i = 0U; i < mock_hcd::k_event_capacity; ++i)
    {
        if (hcd.inject_overcurrent(2U) != error::ok)
        {
            return;
        }
    }
}

TEST_F(pal_mock_hcd, cancel_with_full_queue_still_delivers_one_completion)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    fill_scripted_events(hcd);
    EXPECT_EQ(hcd.pending_event_count(), mock_hcd::k_event_capacity - 1U);
    EXPECT_EQ(hcd.cancel_transfer(handle), error::ok);
    EXPECT_EQ(hcd.pending_event_count(), mock_hcd::k_event_capacity);
    EXPECT_EQ(drain_completions(hcd, handle, hcd_transfer_status::cancelled), 1U);
}

TEST_F(pal_mock_hcd, scripted_events_cannot_use_a_reserved_completion_slot)
{
    std::array<uint8_t, 8> other{};
    submit_ok(bulk_request(k_ep1_in, buffer));
    submit_ok(bulk_request(k_ep2_out, other));
    fill_scripted_events(hcd);
    EXPECT_EQ(hcd.pending_event_count(), mock_hcd::k_event_capacity - 2U);
    EXPECT_EQ(hcd.inject_event(hcd_event{}), error::queue_full);
    EXPECT_EQ(hcd.inject_connect(1U), error::queue_full);
}

TEST_F(pal_mock_hcd, submit_is_no_buffer_when_no_completion_slot_can_be_reserved)
{
    for (size_t i = 0U; i < mock_hcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(hcd.inject_overcurrent(1U), error::ok);
    }
    EXPECT_EQ(hcd.submit_transfer(bulk_request(k_ep1_in, buffer)).err(), error::no_buffer);
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    submit_ok(bulk_request(k_ep1_in, buffer));
}

TEST_F(pal_mock_hcd, every_accepted_transfer_yields_exactly_one_completion)
{
    std::array<uint8_t, 8> b{};
    std::array<uint8_t, 8> c{};
    std::array<uint8_t, 8> d{};
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    const std::array<hcd_transfer_handle, 4> handles{
        submit_ok(bulk_request(k_ep1_in, buffer, 1U, 1U)),
        submit_ok(bulk_request(k_ep2_out, b, 1U, 1U)),
        submit_ok(bulk_request(k_ep1_in, c, 2U, 2U)),
        submit_ok(bulk_request(k_ep2_out, d, 2U, 2U)),
    };
    fill_scripted_events(hcd);
    ASSERT_EQ(hcd.complete_transfer(handles[0], hcd_transfer_status::completed, 8U), error::ok);
    ASSERT_EQ(hcd.cancel_transfer(handles[1]), error::ok);
    ASSERT_EQ(hcd.init(), error::ok);

    std::array<size_t, 4> seen{};
    hcd_event event{};
    for (size_t i = 0U; i < mock_hcd::k_event_capacity && hcd.poll_event(event); ++i)
    {
        for (size_t h = 0U; h < handles.size(); ++h)
        {
            const bool match =
                event.type == hcd_event_type::transfer_complete && event.handle == handles[h];
            seen[h] += match ? 1U : 0U;
        }
    }
    for (const size_t count : seen)
    {
        EXPECT_EQ(count, 1U);
    }
}

// ── disconnect cancels by root port (DD-008) ────────────────

TEST_F(pal_mock_hcd, disconnect_cancels_only_that_ports_transfers)
{
    std::array<uint8_t, 8> b{};
    std::array<uint8_t, 8> c{};
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    ASSERT_EQ(hcd.inject_connect(2U), error::ok);
    const hcd_transfer_handle p1_a = submit_ok(bulk_request(k_ep1_in, buffer, 3U, 1U));
    const hcd_transfer_handle p2 = submit_ok(bulk_request(k_ep1_in, b, 4U, 2U));
    const hcd_transfer_handle p1_b = submit_ok(control_request(k_get_device_descriptor, c, 0U, 1U));
    hcd.clear_events();

    ASSERT_EQ(hcd.inject_disconnect(1U), error::ok);
    EXPECT_EQ(hcd.pending_request(p1_a).err(), error::not_found);
    EXPECT_EQ(hcd.pending_request(p1_b).err(), error::not_found);
    EXPECT_TRUE(hcd.pending_request(p2).has_value());
    EXPECT_EQ(hcd.pending_transfer_count(), 1U);

    // Each port-1 transfer completes once as cancelled, then the port reports the detach.
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::transfer_complete);
    EXPECT_EQ(event.handle, p1_a);
    EXPECT_EQ(event.status, hcd_transfer_status::cancelled);
    EXPECT_EQ(event.actual_length, 0U);
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::transfer_complete);
    EXPECT_EQ(event.handle, p1_b);
    EXPECT_EQ(event.status, hcd_transfer_status::cancelled);
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::port_disconnected);
    EXPECT_EQ(event.port, 1U);
    EXPECT_FALSE(hcd.poll_event(event));
}

TEST_F(pal_mock_hcd, disconnect_with_no_transfers_on_port_only_reports_detach)
{
    ASSERT_EQ(hcd.inject_connect(2U), error::ok);
    const hcd_transfer_handle p1 = submit_ok(bulk_request(k_ep1_in, buffer, 3U, 1U));
    hcd.clear_events();
    ASSERT_EQ(hcd.inject_disconnect(2U), error::ok);
    EXPECT_TRUE(hcd.pending_request(p1).has_value());
    EXPECT_EQ(hcd.pending_event_count(), 1U);
}

TEST_F(pal_mock_hcd, disconnect_with_scripted_queue_full_is_queue_full_and_changes_nothing)
{
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer, 3U, 1U));
    fill_scripted_events(hcd);
    EXPECT_EQ(hcd.inject_disconnect(1U), error::queue_full);
    EXPECT_TRUE(hcd.is_port_connected(1U));
    EXPECT_TRUE(hcd.pending_request(handle).has_value());
}

TEST_F(pal_mock_hcd, disconnect_uses_reserved_slots_for_cancellations)
{
    std::array<uint8_t, 8> b{};
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    const hcd_transfer_handle a = submit_ok(bulk_request(k_ep1_in, buffer, 3U, 1U));
    const hcd_transfer_handle c = submit_ok(bulk_request(k_ep2_out, b, 3U, 1U));
    // Leave exactly one unreserved slot for port_disconnected.
    for (size_t i = 0U; i + 4U < mock_hcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(hcd.inject_overcurrent(2U), error::ok);
    }
    ASSERT_EQ(hcd.inject_disconnect(1U), error::ok);
    EXPECT_EQ(hcd.pending_event_count(), mock_hcd::k_event_capacity);
    hcd_event event{};
    size_t cancelled = 0U;
    for (size_t i = 0U; i < mock_hcd::k_event_capacity && hcd.poll_event(event); ++i)
    {
        const bool match = event.type == hcd_event_type::transfer_complete &&
                           (event.handle == a || event.handle == c) &&
                           event.status == hcd_transfer_status::cancelled;
        cancelled += match ? 1U : 0U;
    }
    EXPECT_EQ(cancelled, 2U);
    EXPECT_EQ(event.type, hcd_event_type::port_disconnected);
}

// ── transactions per microframe (USB-2.0 Table 9-14) ────────

// USB-2.0 §9.6.6, Table 9-14 (printed page 273): high-speed isochronous and interrupt endpoints
// may use 1..3 transactions per microframe. wMaxPacketSize bits 10..0 are limited to 1-1024 for
// one, 513-1024 for two, and 683-1024 for three; a fourth (bits 12..11 = 11) is reserved.

TEST_F(pal_mock_hcd, one_transaction_is_accepted_for_every_type_and_speed)
{
    submit_ok(periodic_request(transfer_type::interrupt, speed::high, 1024U, 1U, buffer));
    hcd_transfer_request request =
        periodic_request(transfer_type::isochronous, speed::full, 1023U, 1U, buffer);
    request.device_address = 2U;
    submit_ok(request);
    request = bulk_request(k_ep1_in, buffer, 3U);
    request.transactions_per_microframe = 1U;
    submit_ok(request);
    submit_ok(control_request(k_get_device_descriptor, buffer, 4U));
}

TEST_F(pal_mock_hcd, zero_transactions_is_invalid_argument)
{
    EXPECT_EQ(hcd.submit_transfer(
                     periodic_request(transfer_type::interrupt, speed::high, 64U, 0U, buffer))
                  .err(),
              error::invalid_argument);
    hcd_transfer_request request = bulk_request(k_ep1_in, buffer);
    request.transactions_per_microframe = 0U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
}

TEST_F(pal_mock_hcd, two_transactions_need_513_to_1024_byte_packets)
{
    for (const transfer_type type : {transfer_type::interrupt, transfer_type::isochronous})
    {
        EXPECT_EQ(hcd.submit_transfer(periodic_request(type, speed::high, 512U, 2U, buffer)).err(),
                  error::invalid_argument);
        EXPECT_EQ(hcd.submit_transfer(periodic_request(type, speed::high, 1025U, 2U, buffer)).err(),
                  error::invalid_argument);
        const hcd_transfer_handle low =
            submit_ok(periodic_request(type, speed::high, 513U, 2U, buffer));
        ASSERT_EQ(hcd.cancel_transfer(low), error::ok);
        const hcd_transfer_handle high =
            submit_ok(periodic_request(type, speed::high, 1024U, 2U, buffer));
        EXPECT_EQ(hcd.pending_request(high).value().transactions_per_microframe, 2U);
        ASSERT_EQ(hcd.cancel_transfer(high), error::ok);
        hcd.clear_events();
    }
}

TEST_F(pal_mock_hcd, three_transactions_need_683_to_1024_byte_packets)
{
    for (const transfer_type type : {transfer_type::interrupt, transfer_type::isochronous})
    {
        EXPECT_EQ(hcd.submit_transfer(periodic_request(type, speed::high, 682U, 3U, buffer)).err(),
                  error::invalid_argument);
        EXPECT_EQ(hcd.submit_transfer(periodic_request(type, speed::high, 1025U, 3U, buffer)).err(),
                  error::invalid_argument);
        const hcd_transfer_handle low =
            submit_ok(periodic_request(type, speed::high, 683U, 3U, buffer));
        ASSERT_EQ(hcd.cancel_transfer(low), error::ok);
        const hcd_transfer_handle high =
            submit_ok(periodic_request(type, speed::high, 1024U, 3U, buffer));
        EXPECT_EQ(hcd.pending_request(high).value().transactions_per_microframe, 3U);
        ASSERT_EQ(hcd.cancel_transfer(high), error::ok);
        hcd.clear_events();
    }
}

TEST_F(pal_mock_hcd, one_high_speed_periodic_transaction_is_limited_to_1024_bytes)
{
    EXPECT_EQ(hcd.submit_transfer(
                     periodic_request(transfer_type::isochronous, speed::high, 1025U, 1U, buffer))
                  .err(),
              error::invalid_argument);
}

TEST_F(pal_mock_hcd, four_transactions_are_reserved)
{
    EXPECT_EQ(hcd.submit_transfer(
                     periodic_request(transfer_type::isochronous, speed::high, 1024U, 4U, buffer))
                  .err(),
              error::invalid_argument);
}

TEST_F(pal_mock_hcd, high_bandwidth_needs_high_speed_periodic)
{
    // Full/low-speed periodic endpoints have no bits 12..11 multiplier.
    for (const speed s : {speed::full, speed::low})
    {
        EXPECT_EQ(
            hcd.submit_transfer(periodic_request(transfer_type::interrupt, s, 1024U, 2U, buffer))
                .err(),
            error::invalid_argument);
    }
    EXPECT_EQ(hcd.submit_transfer(
                     periodic_request(transfer_type::isochronous, speed::full, 1023U, 3U, buffer))
                  .err(),
              error::invalid_argument);
    // Bulk and control are never high-bandwidth.
    hcd_transfer_request request = bulk_request(k_ep1_in, buffer);
    request.transactions_per_microframe = 2U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
    request = control_request(k_get_device_descriptor, buffer);
    request.device_speed = speed::high;
    request.transactions_per_microframe = 3U;
    EXPECT_EQ(hcd.submit_transfer(request).err(), error::invalid_argument);
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
}

// ── transfer completion scripting ───────────────────────────

TEST_F(pal_mock_hcd, complete_transfer_frees_the_slot)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep2_out, buffer));
    EXPECT_EQ(hcd.complete_transfer(handle, hcd_transfer_status::completed, 64U), error::ok);
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.type, hcd_event_type::transfer_complete);
    EXPECT_EQ(event.handle, handle);
    EXPECT_EQ(event.status, hcd_transfer_status::completed);
    EXPECT_EQ(event.actual_length, 64U);
    // The endpoint can take a new transfer now.
    submit_ok(bulk_request(k_ep2_out, buffer));
}

TEST_F(pal_mock_hcd, complete_transfer_with_error_statuses)
{
    constexpr std::array<hcd_transfer_status, 6> statuses{
        hcd_transfer_status::stalled,           hcd_transfer_status::timeout,
        hcd_transfer_status::crc_error,         hcd_transfer_status::babble,
        hcd_transfer_status::data_toggle_error, hcd_transfer_status::failed,
    };
    for (const hcd_transfer_status status : statuses)
    {
        const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
        ASSERT_EQ(hcd.complete_transfer(handle, status, 0U), error::ok);
        hcd_event event{};
        ASSERT_TRUE(hcd.poll_event(event));
        EXPECT_EQ(event.status, status);
    }
}

TEST_F(pal_mock_hcd, complete_transfer_rejects_misuse)
{
    EXPECT_EQ(hcd.complete_transfer(hcd_transfer_handle{7U}, hcd_transfer_status::completed, 0U),
              error::not_found);
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    EXPECT_EQ(hcd.complete_transfer(handle, hcd_transfer_status::completed, 65U),
              error::invalid_argument);
    EXPECT_EQ(hcd.pending_transfer_count(), 1U);
}

TEST_F(pal_mock_hcd, complete_transfer_succeeds_with_scripted_queue_full)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    fill_scripted_events(hcd);
    EXPECT_EQ(hcd.complete_transfer(handle, hcd_transfer_status::completed, 0U), error::ok);
    EXPECT_EQ(drain_completions(hcd, handle, hcd_transfer_status::completed), 1U);
}

TEST_F(pal_mock_hcd, complete_in_transfer_succeeds_with_scripted_queue_full)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    fill_scripted_events(hcd);
    constexpr std::array<uint8_t, 1> device_data{0x42U};
    EXPECT_EQ(hcd.complete_in_transfer(handle, device_data), error::ok);
    EXPECT_EQ(buffer[0], 0x42U);
    EXPECT_EQ(drain_completions(hcd, handle, hcd_transfer_status::completed), 1U);
}

TEST_F(pal_mock_hcd, complete_in_transfer_copies_device_data)
{
    const hcd_transfer_handle handle = submit_ok(control_request(k_get_device_descriptor, buffer));
    constexpr std::array<uint8_t, 4> device_data{18U, 1U, 0x00U, 0x02U};
    ASSERT_EQ(hcd.complete_in_transfer(handle, device_data), error::ok);
    EXPECT_EQ(buffer[0], 18U);
    EXPECT_EQ(buffer[3], 0x02U);
    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.actual_length, 4U);
    EXPECT_EQ(event.status, hcd_transfer_status::completed);
}

TEST_F(pal_mock_hcd, complete_in_transfer_on_bulk_in)
{
    const hcd_transfer_handle handle = submit_ok(bulk_request(k_ep1_in, buffer));
    constexpr std::array<uint8_t, 2> device_data{0x55U, 0x66U};
    ASSERT_EQ(hcd.complete_in_transfer(handle, device_data), error::ok);
    EXPECT_EQ(buffer[1], 0x66U);
}

TEST_F(pal_mock_hcd, complete_in_transfer_rejects_misuse)
{
    constexpr std::array<uint8_t, 2> device_data{1U, 2U};
    EXPECT_EQ(hcd.complete_in_transfer(hcd_transfer_handle{3U}, device_data), error::not_found);

    // OUT data stage: control direction comes from bmRequestType D7 (USB-2.0 Table 9-2).
    const hcd_transfer_handle out_control = submit_ok(control_request(k_set_address, buffer, 0U));
    EXPECT_EQ(hcd.complete_in_transfer(out_control, device_data), error::invalid_argument);
    const hcd_transfer_handle bulk_out = submit_ok(bulk_request(k_ep2_out, buffer));
    EXPECT_EQ(hcd.complete_in_transfer(bulk_out, device_data), error::invalid_argument);

    std::array<uint8_t, 1> tiny{};
    const hcd_transfer_handle small = submit_ok(bulk_request(k_ep1_in, tiny));
    EXPECT_EQ(hcd.complete_in_transfer(small, device_data), error::invalid_length);
    EXPECT_EQ(tiny[0], 0U);
    EXPECT_EQ(hcd.pending_transfer_count(), 3U);
}

// ── frame number ────────────────────────────────────────────

TEST_F(pal_mock_hcd, frame_number_is_scriptable)
{
    EXPECT_EQ(hcd.frame_number(), 0U);
    hcd.set_frame_number(0x3FFU);
    EXPECT_EQ(hcd.frame_number(), 0x3FFU);
}

// ── events ──────────────────────────────────────────────────

TEST_F(pal_mock_hcd, generic_inject_event_and_bounded_queue)
{
    hcd_event scripted{};
    scripted.type = hcd_event_type::port_reset_complete;
    scripted.port = 2U;
    scripted.device_speed = speed::full;
    for (size_t i = 0U; i < mock_hcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(hcd.inject_event(scripted), error::ok);
    }
    EXPECT_EQ(hcd.inject_event(scripted), error::queue_full);
    EXPECT_EQ(hcd.inject_connect(1U), error::queue_full);
    EXPECT_FALSE(hcd.is_port_connected(1U));
    EXPECT_EQ(hcd.pending_event_count(), mock_hcd::k_event_capacity);

    hcd_event event{};
    ASSERT_TRUE(hcd.poll_event(event));
    EXPECT_EQ(event.port, 2U);
    EXPECT_EQ(event.device_speed, speed::full);
    hcd.clear_events();
    EXPECT_FALSE(hcd.poll_event(event));
}

TEST_F(pal_mock_hcd, failed_disconnect_injection_keeps_port_connected)
{
    ASSERT_EQ(hcd.inject_connect(1U), error::ok);
    for (size_t i = 1U; i < mock_hcd::k_event_capacity; ++i)
    {
        ASSERT_EQ(hcd.inject_overcurrent(2U), error::ok);
    }
    EXPECT_EQ(hcd.inject_disconnect(1U), error::queue_full);
    EXPECT_TRUE(hcd.is_port_connected(1U));
}

// ── forced results ──────────────────────────────────────────

TEST_F(pal_mock_hcd, forced_results)
{
    hcd.fail_next(hcd_method::submit_transfer, error::bandwidth_exceeded);
    EXPECT_EQ(hcd.submit_transfer(bulk_request(k_ep1_in, buffer)).err(), error::bandwidth_exceeded);
    EXPECT_EQ(hcd.pending_transfer_count(), 0U);
    submit_ok(bulk_request(k_ep1_in, buffer));

    hcd.set_result(hcd_method::set_port_power, error::io_error);
    EXPECT_EQ(hcd.set_port_power(1U, true), error::io_error);
    EXPECT_EQ(hcd.set_port_power(1U, true), error::io_error);
    EXPECT_FALSE(hcd.is_port_powered(1U));
    hcd.clear_results();
    EXPECT_EQ(hcd.set_port_power(1U, true), error::ok);
}

TEST_F(pal_mock_hcd, every_method_can_be_forced)
{
    hcd.set_result(hcd_method::init, error::io_error);
    hcd.set_result(hcd_method::set_port_power, error::io_error);
    hcd.set_result(hcd_method::reset_port, error::io_error);
    hcd.set_result(hcd_method::submit_transfer, error::io_error);
    hcd.set_result(hcd_method::cancel_transfer, error::io_error);
    EXPECT_EQ(hcd.init(), error::io_error);
    EXPECT_EQ(hcd.set_port_power(1U, true), error::io_error);
    EXPECT_EQ(hcd.reset_port(1U), error::io_error);
    EXPECT_EQ(hcd.submit_transfer(bulk_request(k_ep1_in, buffer)).err(), error::io_error);
    EXPECT_EQ(hcd.cancel_transfer(hcd_transfer_handle{1U}), error::io_error);
    EXPECT_EQ(hcd.count_of(hcd_method::submit_transfer), 1U);
}

TEST_F(pal_mock_hcd, fail_next_takes_precedence_over_set_result)
{
    hcd.set_result(hcd_method::reset_port, error::io_error);
    hcd.fail_next(hcd_method::reset_port, error::not_found);
    EXPECT_EQ(hcd.reset_port(1U), error::not_found);
    EXPECT_EQ(hcd.reset_port(1U), error::io_error);
    hcd.set_result(hcd_method::reset_port, error::ok);
    EXPECT_EQ(hcd.reset_port(1U), error::disconnected);
}

// ── call log ────────────────────────────────────────────────

TEST_F(pal_mock_hcd, call_log_order_and_bounds)
{
    ASSERT_EQ(hcd.set_port_power(1U, true), error::ok);
    ASSERT_EQ(hcd.reset_port(1U), error::disconnected);
    ASSERT_EQ(hcd.call_count(), 2U);
    EXPECT_EQ(hcd.call(0U).value().method, hcd_method::set_port_power);
    EXPECT_TRUE(hcd.call(0U).value().power_on);
    EXPECT_EQ(hcd.call(1U).value().method, hcd_method::reset_port);
    EXPECT_EQ(hcd.call(1U).value().result, error::disconnected);
    EXPECT_EQ(hcd.call(2U).err(), error::not_found);

    for (size_t i = 0U; i < mock_hcd::k_log_capacity; ++i)
    {
        ASSERT_EQ(hcd.set_port_power(1U, false), error::ok);
    }
    EXPECT_EQ(hcd.call_count(), mock_hcd::k_log_capacity);
    EXPECT_EQ(hcd.dropped_call_count(), 2U);
    hcd.clear_calls();
    EXPECT_EQ(hcd.call_count(), 0U);
    EXPECT_EQ(hcd.dropped_call_count(), 0U);
}

// ── scripted enumeration walk-through ───────────────────────

TEST(pal_mock_hcd_basic, scripted_attach_reset_and_first_request)
{
    mock_hcd mock{};
    ASSERT_EQ(mock.init(), error::ok);
    ASSERT_EQ(mock.set_port_power(1U, true), error::ok);
    ASSERT_EQ(mock.inject_connect(1U), error::ok);

    hcd_event event{};
    ASSERT_TRUE(mock.poll_event(event));
    ASSERT_EQ(event.type, hcd_event_type::port_connected);
    ASSERT_EQ(mock.reset_port(event.port), error::ok);
    ASSERT_EQ(mock.complete_port_reset(1U, speed::full), error::ok);
    ASSERT_TRUE(mock.poll_event(event));
    ASSERT_EQ(event.type, hcd_event_type::port_reset_complete);

    std::array<uint8_t, 8> data{};
    const auto handle = mock.submit_transfer(control_request(k_get_device_descriptor, data));
    ASSERT_TRUE(handle.has_value());
    constexpr std::array<uint8_t, 8> descriptor{18U, 1U, 0x00U, 0x02U, 0U, 0U, 0U, 64U};
    ASSERT_EQ(mock.complete_in_transfer(handle.value(), descriptor), error::ok);
    ASSERT_TRUE(mock.poll_event(event));
    EXPECT_EQ(event.handle, handle.value());
    EXPECT_EQ(event.actual_length, 8U);
    EXPECT_EQ(data[7], 64U);
}

} // namespace
