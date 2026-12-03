// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hub_host.cpp
/// @brief DD-014 dispatch and USB-HUB-002 downstream enumeration regressions.

#include "iris/core/ring_buffer.hpp"
#include "iris/host/hub_host.hpp"
#include "iris/pal/mock/manual_clock.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>

namespace
{
using namespace iris;

// ── emulated hub and downstream device ────────────────────────

class hub_controller final : public pal::host_controller
{
public:
    struct pending_transfer
    {
        pal::hcd_transfer_handle handle{};
        pal::hcd_transfer_request request{};
        bool active{false};
    };
    core::error init() noexcept override
    {
        return core::error::ok;
    }
    pal::hcd_capabilities capabilities() const noexcept override
    {
        return {usb::speed::high, 1U, 64U, true};
    }
    core::error set_port_power(uint8_t, bool) noexcept override
    {
        return core::error::ok;
    }
    core::error reset_port(uint8_t port) noexcept override
    {
        emit({pal::hcd_event_type::port_reset_complete, port, usb::speed::high});
        return core::error::ok;
    }
    core::result<pal::hcd_transfer_handle>
    submit_transfer(const pal::hcd_transfer_request& request) noexcept override
    {
        for (pending_transfer& pending : transfers)
        {
            if (!pending.active)
            {
                pending = {{++next_handle}, request, true};
                ++submissions;
                if (emulate && request.type == usb::transfer_type::control)
                {
                    control(pending);
                }
                return pending.handle;
            }
        }
        return core::error::no_buffer;
    }
    core::error cancel_transfer(pal::hcd_transfer_handle handle) noexcept override
    {
        for (pending_transfer& pending : transfers)
        {
            if (pending.active && pending.handle == handle)
            {
                complete(pending, 0U, pal::hcd_transfer_status::cancelled);
                ++cancellations;
                return core::error::ok;
            }
        }
        return core::error::not_found;
    }
    uint16_t frame_number() const noexcept override
    {
        return 0U;
    }
    bool poll_event(pal::hcd_event& event) noexcept override
    {
        if (events.empty())
        {
            return false;
        }
        return events.pop(event);
    }
    void emit(pal::hcd_event event)
    {
        EXPECT_EQ(events.push(event), core::error::ok);
    }
    void complete(pending_transfer& pending, uint32_t length,
                  pal::hcd_transfer_status status = pal::hcd_transfer_status::completed)
    {
        emit({pal::hcd_event_type::transfer_complete, 1U, usb::speed::high, pending.handle, status,
              length});
        pending.active = false;
    }
    void change(uint8_t bitmap)
    {
        for (pending_transfer& pending : transfers)
        {
            if (pending.active && pending.request.type == usb::transfer_type::interrupt)
            {
                pending.request.buffer[0] = bitmap;
                complete(pending, 1U);
                return;
            }
        }
        FAIL() << "No hub status poll submitted";
    }
    void control(pending_transfer& pending)
    {
        const pal::hcd_transfer_request& request = pending.request;
        const usb::setup_packet setup = *request.setup;
        EXPECT_EQ(request.root_port, 1U);
        const bool downstream = request.split.hub_address != 0U;
        if (downstream)
        {
            EXPECT_EQ(request.split.hub_address, 1U);
            EXPECT_EQ(request.split.hub_port, 1U);
            EXPECT_EQ(request.device_speed, usb::speed::full);
            ++downstream_requests;
        }
        uint32_t length = 0U;
        if (setup.b_request == 6U && setup.w_value == 0x0100U)
        {
            std::array<uint8_t, 18U> descriptor{18U, 1U, 0U, 2U, 0U, 0U, 0U, 64U};
            descriptor[17] = 1U;
            length = std::min<uint32_t>(setup.w_length, descriptor.size());
            std::copy_n(descriptor.begin(), length, request.buffer.begin());
        }
        else if (setup.b_request == 6U && setup.w_value == 0x0200U)
        {
            std::array<uint8_t, 25U> config{9U, 2U, 25U, 0U, 1U, 1U, 0U, 0x80U, 1U, 9U, 4U, 0U, 0U,
                                            1U, 9U, 0U,  0U, 0U, 7U, 5U, 0x81U, 3U, 1U, 0U, 12U};
            if (downstream)
            {
                config[14] = 0xFFU;
            }
            length = std::min<uint32_t>(setup.w_length, config.size());
            std::copy_n(config.begin(), length, request.buffer.begin());
        }
        else if (setup.b_request == 6U && setup.w_value == 0x2900U)
        {
            constexpr std::array<uint8_t, 9U> descriptor{9U, 0x29U, 2U, 1U, 0U, 0U, 0U, 0U, 0xFFU};
            std::copy(descriptor.begin(), descriptor.end(), request.buffer.begin());
            length = descriptor.size();
            ++hub_descriptors;
        }
        else if (setup.bm_request_type == 0x23U && setup.b_request == 3U)
        {
            if (setup.w_value == host::k_port_power)
            {
                ++power_requests;
            }
            if (setup.w_value == host::k_port_reset)
            {
                ++reset_requests;
                port_change = 0x10U;
                port_bits = 3U;
            }
        }
        else if (setup.bm_request_type == 0xA3U)
        {
            request.buffer[0] = port_bits;
            request.buffer[1] = 1U;
            request.buffer[2] = port_change;
            request.buffer[3] = 0U;
            length = 4U;
            ++status_requests;
        }
        else if (setup.bm_request_type == 0x23U && setup.b_request == 1U)
        {
            if (setup.w_value == host::k_c_port_connection)
            {
                ++clear_connections;
                port_change &= 0xFEU;
            }
            if (setup.w_value == host::k_c_port_reset)
            {
                ++clear_resets;
                port_change &= 0xEFU;
            }
        }
        complete(pending, length);
    }
    std::array<pending_transfer, 64U> transfers{};
    core::ring_buffer<pal::hcd_event, 128U> events{};
    uint16_t next_handle{0U};
    bool emulate{false};
    uint8_t port_bits{1U};
    uint8_t port_change{1U};
    size_t submissions{0U};
    size_t cancellations{0U};
    size_t hub_descriptors{0U};
    size_t power_requests{0U};
    size_t reset_requests{0U};
    size_t status_requests{0U};
    size_t clear_connections{0U};
    size_t clear_resets{0U};
    size_t downstream_requests{0U};
};

class recording_driver final : public host::class_driver
{
public:
    explicit recording_driver(host::host_stack_core& stack)
        : host(stack)
    {
    }
    core::error on_bound(const host::interface_binding& binding) noexcept override
    {
        last_binding = binding;
        descriptor_size = binding.config_descriptor.size();
        last_binding.config_descriptor = {};
        ++bound;
        return core::error::ok;
    }
    void on_unbound(const host::interface_binding&) noexcept override
    {
        ++unbound;
    }
    void on_transfer_complete(pal::hcd_transfer_handle, pal::hcd_transfer_status status,
                              uint32_t length) noexcept override
    {
        ++completed;
        last_status = status;
        actual = length;
        if (resubmit)
        {
            resubmit = false;
            const core::result<pal::hcd_transfer_handle> result =
                host.submit_class_transfer(*this, request);
            EXPECT_TRUE(result.has_value());
        }
    }
    host::host_stack_core& host;
    host::interface_binding last_binding{};
    pal::hcd_transfer_request request{};
    pal::hcd_transfer_status last_status{};
    size_t descriptor_size{0U};
    size_t bound{0U};
    size_t unbound{0U};
    size_t completed{0U};
    uint32_t actual{0U};
    bool resubmit{false};
};

// ── ownership dispatch ───────────────────────────────────────

TEST(hub_host_dispatch, bounded_table_releases_before_callback_and_routes_cancellation)
{
    hub_controller controller;
    pal::mock::manual_clock clock;
    host::host_stack<> stack{controller, clock};
    recording_driver driver{stack};
    EXPECT_EQ(stack.submit_class_transfer(driver, driver.request).err(),
              core::error::invalid_state);
    ASSERT_EQ(stack.start(), core::error::ok);
    std::array<pal::hcd_transfer_handle, 32U> handles{};
    for (pal::hcd_transfer_handle& handle : handles)
    {
        const core::result<pal::hcd_transfer_handle> result =
            stack.submit_class_transfer(driver, driver.request);
        ASSERT_TRUE(result.has_value());
        handle = result.value();
    }
    EXPECT_EQ(stack.submit_class_transfer(driver, driver.request).err(), core::error::no_buffer);
    EXPECT_EQ(controller.submissions, 32U);
    driver.resubmit = true;
    controller.complete(controller.transfers[0], 7U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(driver.completed, 1U);
    EXPECT_EQ(driver.actual, 7U);
    EXPECT_EQ(controller.submissions, 33U);
    ASSERT_EQ(stack.cancel_class_transfer(handles[1]), core::error::ok);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(driver.completed, 2U);
    EXPECT_EQ(driver.last_status, pal::hcd_transfer_status::cancelled);
    EXPECT_EQ(stack.cancel_class_transfer(handles[1]), core::error::not_found);
}

// USB-HOST-001 / USB-HUB-002: actual enumerator, hub requests and TT route.
TEST(hub_host_integration, enumerates_downstream_and_detaches_cleanly)
{
    hub_controller controller;
    controller.emulate = true;
    pal::mock::manual_clock clock;
    host::host_stack<> stack{controller, clock};
    host::hub_host hub{stack};
    recording_driver downstream{stack};
    ASSERT_EQ(stack.register_class_driver(9U, 0xFFU, 0xFFU, hub), core::error::ok);
    ASSERT_EQ(stack.register_class_driver(0xFFU, 0xFFU, 0xFFU, downstream), core::error::ok);
    ASSERT_EQ(stack.start(), core::error::ok);
    controller.emit({pal::hcd_event_type::port_connected, 1U});
    for (size_t i = 0U; i < 30U; ++i)
    {
        clock.advance_ms(10U);
        ASSERT_EQ(stack.poll(), core::error::ok);
    }
    EXPECT_EQ(stack.address_on_port(1U), 1U);
    EXPECT_EQ(controller.hub_descriptors, 1U);
    EXPECT_EQ(controller.power_requests, 2U);
    controller.change(2U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(controller.clear_connections, 1U);
    EXPECT_EQ(controller.reset_requests, 1U);
    controller.change(2U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(controller.clear_resets, 1U);
    for (size_t i = 0U; i < 10U; ++i)
    {
        clock.advance_ms(10U);
        ASSERT_EQ(stack.poll(), core::error::ok);
    }
    EXPECT_EQ(hub.last_error(), core::error::ok);
    EXPECT_EQ(stack.address_on_hub_port(1U, 1U), 2U);
    EXPECT_EQ(downstream.bound, 1U);
    EXPECT_EQ(downstream.last_binding.root_port, 1U);
    EXPECT_EQ(downstream.last_binding.ep0_mps, 64U);
    EXPECT_EQ(downstream.last_binding.split.hub_address, 1U);
    EXPECT_EQ(downstream.last_binding.split.hub_port, 1U);
    EXPECT_EQ(downstream.descriptor_size, 25U);
    EXPECT_GE(controller.downstream_requests, 6U);
    downstream.request.device_address = 2U;
    downstream.request.type = usb::transfer_type::bulk;
    ASSERT_TRUE(stack.submit_class_transfer(downstream, downstream.request).has_value());
    controller.port_bits = 0U;
    controller.port_change = 1U;
    controller.change(2U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(stack.address_on_hub_port(1U, 1U), 0U);
    EXPECT_EQ(downstream.unbound, 1U);
    EXPECT_EQ(downstream.completed, 1U);
    EXPECT_EQ(downstream.last_status, pal::hcd_transfer_status::cancelled);
    EXPECT_EQ(controller.clear_connections, 2U);
    controller.emit({pal::hcd_event_type::port_disconnected, 1U});
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(stack.address_on_port(1U), 0U);
    EXPECT_EQ(hub.last_error(), core::error::ok);
    EXPECT_GE(controller.cancellations, 2U);
    ASSERT_EQ(stack.stop(), core::error::ok);
}

// ── downstream slot bounds and address-zero serialization ─────

TEST(hub_host_slots, bounded_slots_serialize_address_zero_and_drain_on_root_disconnect)
{
    hub_controller controller;
    controller.emulate = true;
    pal::mock::manual_clock clock;
    host::host_stack<> stack{controller, clock};
    recording_driver driver{stack};
    ASSERT_EQ(stack.start(), core::error::ok);
    controller.emit({pal::hcd_event_type::port_connected, 1U});
    for (size_t i = 0U; i < 30U; ++i)
    {
        clock.advance_ms(10U);
        ASSERT_EQ(stack.poll(), core::error::ok);
    }
    ASSERT_EQ(stack.address_on_port(1U), 1U);
    EXPECT_EQ(stack.attach_hub_device(0U, 1U, 1U, usb::speed::full), core::error::invalid_argument);
    EXPECT_EQ(stack.attach_hub_device(1U, 0U, 1U, usb::speed::full), core::error::invalid_argument);
    EXPECT_EQ(stack.attach_hub_device(1U, 1U, 0U, usb::speed::full), core::error::invalid_argument);
    EXPECT_EQ(stack.attach_hub_device(1U, 2U, 1U, usb::speed::full), core::error::not_found);
    controller.emulate = false;
    for (uint8_t port = 1U; port <= 8U; ++port)
    {
        ASSERT_EQ(stack.attach_hub_device(1U, 1U, port, usb::speed::full), core::error::ok);
    }
    EXPECT_EQ(stack.attach_hub_device(1U, 1U, 1U, usb::speed::full), core::error::already_exists);
    EXPECT_EQ(stack.attach_hub_device(1U, 1U, 9U, usb::speed::full), core::error::table_full);
    const size_t before = controller.submissions;
    clock.advance_ms(10U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(controller.submissions, before + 1U);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(controller.submissions, before + 1U);
    EXPECT_EQ(controller.transfers[0].request.device_address, 0U);
    EXPECT_EQ(controller.transfers[0].request.root_port, 1U);
    EXPECT_EQ(controller.transfers[0].request.split.hub_address, 1U);
    ASSERT_EQ(stack.detach_hub_device(1U, 1U), core::error::ok);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(controller.submissions, before + 2U);
    EXPECT_EQ(controller.transfers[0].request.split.hub_port, 2U);
    // Reuse only after the cancelled enumeration buffer has been returned.
    EXPECT_EQ(stack.attach_hub_device(1U, 1U, 9U, usb::speed::high), core::error::ok);
    controller.emit({pal::hcd_event_type::port_disconnected, 1U});
    ASSERT_EQ(stack.poll(), core::error::ok);
    for (uint8_t port = 1U; port <= 9U; ++port)
    {
        EXPECT_EQ(stack.address_on_hub_port(1U, port), 0U);
    }
    EXPECT_EQ(stack.detach_hub_device(1U, 2U), core::error::not_found);
    ASSERT_EQ(stack.stop(), core::error::ok);
}

TEST(hub_host_dispatch, stop_cancels_requests_even_without_a_bound_device)
{
    hub_controller controller;
    pal::mock::manual_clock clock;
    host::host_stack<> stack{controller, clock};
    recording_driver driver{stack};
    ASSERT_EQ(stack.start(), core::error::ok);
    driver.request.device_address = 42U;
    ASSERT_TRUE(stack.submit_class_transfer(driver, driver.request).has_value());
    ASSERT_EQ(stack.stop(), core::error::ok);
    EXPECT_EQ(driver.completed, 1U);
    EXPECT_EQ(driver.last_status, pal::hcd_transfer_status::cancelled);
}

TEST(hub_host_descriptors, rejects_missing_truncated_and_wrong_interface_endpoints)
{
    hub_controller controller;
    pal::mock::manual_clock clock;
    host::host_stack<> stack{controller, clock};
    host::hub_host hub{stack};
    ASSERT_EQ(stack.start(), core::error::ok);
    host::interface_binding binding{};
    binding.interface_class = 9U;
    EXPECT_EQ(hub.on_bound(binding), core::error::malformed);
    std::array<uint8_t, 16U> descriptor{9U, 4U, 1U, 0U,    1U, 9U, 0U, 0U,
                                        0U, 7U, 5U, 0x81U, 3U, 1U, 0U, 12U};
    binding.config_descriptor = descriptor;
    EXPECT_EQ(hub.on_bound(binding), core::error::malformed);
    binding.interface_number = 1U;
    binding.config_descriptor = std::span<const uint8_t>{descriptor}.first(15U);
    EXPECT_EQ(hub.on_bound(binding), core::error::malformed);
    binding.config_descriptor = descriptor;
    binding.interface_class = 0xFFU;
    EXPECT_EQ(hub.on_bound(binding), core::error::unsupported);
    binding.interface_class = 9U;
    ASSERT_EQ(hub.on_bound(binding), core::error::ok);
    EXPECT_EQ(hub.on_bound(binding), core::error::busy);
    hub.on_unbound(binding);
    EXPECT_EQ(hub.on_bound(binding), core::error::busy);
    ASSERT_EQ(stack.poll(), core::error::ok);
    EXPECT_EQ(hub.on_bound(binding), core::error::ok);
    hub.on_unbound(binding);
    ASSERT_EQ(stack.poll(), core::error::ok);
}
} // namespace
