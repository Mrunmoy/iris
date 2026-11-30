// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_sim_integration.cpp
/// @brief End-to-end device_stack + descriptor codecs + sim_bus enumeration and bulk transfer.
/// @note Spec: USB-2.0 (`usb_20.pdf`) §9.1.1 / §9.4 (printed pp.239–260); control termination
///       §5.5.3 (p.39); bulk packetization §5.8.3 (p.53). Requirements: USB-CH9-001..004,
///       USB-XFER-002, USB-HOST-001.

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::device::descriptor_provider;
using iris::device::device_listener;
using iris::device::device_stack;
using iris::device::device_state;
using iris::pal::dcd_endpoint_config;
using iris::pal::dcd_event;
using iris::pal::hcd_event;
using iris::pal::hcd_event_type;
using iris::pal::hcd_transfer_request;
using iris::pal::hcd_transfer_status;
using iris::pal::sim::sim_bus;
using iris::usb::configuration_descriptor;
using iris::usb::device_descriptor;
using iris::usb::endpoint_address;
using iris::usb::endpoint_descriptor;
using iris::usb::interface_descriptor;
using iris::usb::setup_packet;
using iris::usb::speed;
using iris::usb::transfer_type;
using iris::usb::validate_endpoint;
using iris::usb::ch9::k_configuration_required;
using iris::usb::ch9::k_descriptor_configuration;
using iris::usb::ch9::k_descriptor_device;
using iris::usb::ch9::k_request_get_descriptor;
using iris::usb::ch9::k_request_set_address;
using iris::usb::ch9::k_request_set_configuration;

using bus_type = sim_bus<8U, 8U, 32U>;
using stack_type = device_stack<4U, 4U, 256U>;

constexpr endpoint_address k_ep0_out{0x00U};
constexpr endpoint_address k_ep1_out{0x01U};
constexpr endpoint_address k_ep1_in{0x81U};
constexpr uint8_t k_configuration_value = 1U;
constexpr uint16_t k_ep0_mps = 64U;
constexpr uint16_t k_bulk_mps = 64U;
constexpr uint8_t k_device_address = 7U;

// ── encoded descriptor tables ────────────────────────────────

[[nodiscard]] std::array<uint8_t, device_descriptor::k_size> make_device_bytes()
{
    // USB-2.0 Table 9-8 (printed p.262–263).
    device_descriptor desc{};
    desc.bcd_usb = 0x0200U;
    desc.b_max_packet_size0 = static_cast<uint8_t>(k_ep0_mps);
    desc.id_vendor = 0x1209U;
    desc.id_product = 0x0001U;
    desc.bcd_device = 0x0100U;
    desc.b_num_configurations = 1U;
    std::array<uint8_t, device_descriptor::k_size> bytes{};
    EXPECT_EQ(desc.encode(bytes), error::ok);
    return bytes;
}

[[nodiscard]] std::array<uint8_t, 32U> make_configuration_bytes()
{
    // Config (9) + interface (9) + EP OUT (7) + EP IN (7) = 32. USB-2.0 Tables 9-10..9-13.
    std::array<uint8_t, 32U> bytes{};
    configuration_descriptor config{};
    config.w_total_length = 32U;
    config.b_num_interfaces = 1U;
    config.b_configuration_value = k_configuration_value;
    config.bm_attributes = k_configuration_required;
    config.b_max_power = 50U;
    EXPECT_EQ(config.encode(bytes), error::ok);

    interface_descriptor iface{};
    iface.b_interface_number = 0U;
    iface.b_alternate_setting = 0U;
    iface.b_num_endpoints = 2U;
    iface.b_interface_class = 0xFFU;
    EXPECT_EQ(iface.encode(std::span<uint8_t>{bytes}.subspan(9U)), error::ok);

    endpoint_descriptor ep_out{};
    ep_out.b_endpoint_address = k_ep1_out.raw();
    ep_out.bm_attributes = static_cast<uint8_t>(transfer_type::bulk);
    ep_out.w_max_packet_size = k_bulk_mps;
    EXPECT_EQ(ep_out.encode(std::span<uint8_t>{bytes}.subspan(18U)), error::ok);
    EXPECT_EQ(validate_endpoint(ep_out, speed::full), error::ok);

    endpoint_descriptor ep_in{};
    ep_in.b_endpoint_address = k_ep1_in.raw();
    ep_in.bm_attributes = static_cast<uint8_t>(transfer_type::bulk);
    ep_in.w_max_packet_size = k_bulk_mps;
    EXPECT_EQ(ep_in.encode(std::span<uint8_t>{bytes}.subspan(25U)), error::ok);
    EXPECT_EQ(validate_endpoint(ep_in, speed::full), error::ok);
    return bytes;
}

constexpr std::array<dcd_endpoint_config, 2U> k_endpoints{
    dcd_endpoint_config{k_ep1_out, transfer_type::bulk, k_bulk_mps, 1U, 0U},
    dcd_endpoint_config{k_ep1_in, transfer_type::bulk, k_bulk_mps, 1U, 0U}};

class encoded_descriptors final : public descriptor_provider
{
public:
    explicit encoded_descriptors(std::array<uint8_t, device_descriptor::k_size> device,
                                 std::array<uint8_t, 32U> configuration) noexcept
        : m_device(device)
        , m_configuration(configuration)
    {
    }

    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(const uint8_t type, const uint8_t index, const uint16_t /*language_id*/,
               const speed /*bus_speed*/) const noexcept override
    {
        if (type == k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_device};
        }
        if (type == k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{m_configuration};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t>
    interface_count(const uint8_t configuration_value) const noexcept override
    {
        return configuration_value == k_configuration_value ? result<uint8_t>{uint8_t{1U}}
                                                            : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const dcd_endpoint_config>>
    endpoints(const uint8_t configuration_value, const uint8_t interface_number,
              const uint8_t alternate_setting, const speed /*bus_speed*/) const noexcept override
    {
        if (configuration_value == k_configuration_value && interface_number == 0U &&
            alternate_setting == 0U)
        {
            return std::span<const dcd_endpoint_config>{k_endpoints};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(const uint8_t /*configuration_value*/) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool
    remote_wakeup_supported(const uint8_t /*configuration_value*/) const noexcept override
    {
        return false;
    }

private:
    std::array<uint8_t, device_descriptor::k_size> m_device{};
    std::array<uint8_t, 32U> m_configuration{};
};

class bulk_listener final : public device_listener
{
public:
    void on_transfer_complete(const dcd_event& event) noexcept override
    {
        completions.push_back(event);
    }

    std::vector<dcd_event> completions{};
};

class sim_integration_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        stack.set_listener(&listener);
        ASSERT_EQ(stack.start(), error::ok);
        ASSERT_EQ(stack.state(), device_state::attached);
        ASSERT_EQ(bus.host().init(), error::ok);
        ASSERT_EQ(bus.host().set_port_power(1U, true), error::ok);
        ASSERT_EQ(bus.step(), error::ok);
        ASSERT_TRUE(bus.host().poll_event(host_event));
        ASSERT_EQ(host_event.type, hcd_event_type::port_connected);
        ASSERT_EQ(bus.host().reset_port(1U), error::ok);
        ASSERT_EQ(pump_device(8U), error::ok);
        ASSERT_EQ(stack.state(), device_state::default_);
        ASSERT_TRUE(bus.host().poll_event(host_event));
        ASSERT_EQ(host_event.type, hcd_event_type::port_reset_complete);
        ASSERT_EQ(host_event.device_speed, speed::full);
    }

    /// Advance the bus and drain device_stack reactions until idle or @p max_steps.
    [[nodiscard]] error pump_device(const size_t max_steps) noexcept
    {
        for (size_t i = 0U; i < max_steps; ++i)
        {
            const error step_err = bus.step();
            if (step_err != error::ok && step_err != error::queue_full)
            {
                return step_err;
            }
            const error poll_err = stack.poll();
            if (poll_err != error::ok)
            {
                return poll_err;
            }
            if (step_err == error::ok && bus.run_until_idle(0U) == error::ok)
            {
                // One more poll in case the last step only moved host-side state.
                return stack.poll();
            }
        }
        return error::timeout;
    }

    /// Submit a host control transfer and run until the host completion arrives.
    [[nodiscard]] error control_transfer(setup_packet& setup, const std::span<uint8_t> data,
                                         const uint8_t address = 0U,
                                         const size_t max_steps = 32U) noexcept
    {
        hcd_transfer_request request{};
        request.device_address = address;
        // Control tokens address EP0 OUT; the sim keys off the SETUP pointer (USB-2.0 §8.5.3).
        request.endpoint = k_ep0_out;
        request.type = transfer_type::control;
        request.device_speed = speed::full;
        request.max_packet_size = k_ep0_mps;
        request.root_port = 1U;
        request.setup = &setup;
        request.buffer = data;
        const result<iris::pal::hcd_transfer_handle> handle = bus.host().submit_transfer(request);
        if (!handle.has_value())
        {
            return handle.err();
        }
        for (size_t i = 0U; i < max_steps; ++i)
        {
            const error step_err = bus.step();
            if (step_err != error::ok && step_err != error::queue_full)
            {
                return step_err;
            }
            const error poll_err = stack.poll();
            if (poll_err != error::ok)
            {
                return poll_err;
            }
            if (bus.host().poll_event(host_event))
            {
                return host_event.type == hcd_event_type::transfer_complete
                           ? (host_event.status == hcd_transfer_status::completed ? error::ok
                                                                                  : error::io_error)
                           : error::io_error;
            }
        }
        return error::timeout;
    }

    bus_type bus{speed::full, speed::full};
    encoded_descriptors descriptors{make_device_bytes(), make_configuration_bytes()};
    stack_type stack{bus.device(), descriptors};
    bulk_listener listener{};
    hcd_event host_event{};
};

TEST_F(sim_integration_test, enumerates_and_moves_bulk)
{
    // USB-CH9-001 / USB-CH9-004: GET_DESCRIPTOR(DEVICE) at the default address.
    setup_packet setup{0x80U, k_request_get_descriptor,
                       static_cast<uint16_t>((k_descriptor_device << 8U) | 0U), 0U, 18U};
    std::array<uint8_t, 18U> device_rx{};
    ASSERT_EQ(control_transfer(setup, device_rx), error::ok);
    EXPECT_EQ(host_event.actual_length, 18U);
    const result<device_descriptor> decoded_device = device_descriptor::decode(device_rx);
    ASSERT_TRUE(decoded_device.has_value());
    EXPECT_EQ(decoded_device.value().bcd_usb, 0x0200U);
    EXPECT_EQ(decoded_device.value().b_max_packet_size0, static_cast<uint8_t>(k_ep0_mps));
    EXPECT_EQ(decoded_device.value().id_vendor, 0x1209U);

    // USB-CH9-002: SET_ADDRESS commits after Status (DD-003 / sim deferred apply).
    setup = {0x00U, k_request_set_address, k_device_address, 0U, 0U};
    ASSERT_EQ(control_transfer(setup, {}), error::ok);
    EXPECT_EQ(stack.state(), device_state::address);
    EXPECT_EQ(stack.address(), k_device_address);
    EXPECT_EQ(bus.device().address(), k_device_address);

    // USB-CH9-004: GET_DESCRIPTOR(CONFIGURATION) at the new address.
    setup = {0x80U, k_request_get_descriptor,
             static_cast<uint16_t>((k_descriptor_configuration << 8U) | 0U), 0U, 32U};
    std::array<uint8_t, 32U> config_rx{};
    ASSERT_EQ(control_transfer(setup, config_rx, k_device_address), error::ok);
    EXPECT_EQ(host_event.actual_length, 32U);
    const result<configuration_descriptor> decoded_config =
        configuration_descriptor::decode(config_rx);
    ASSERT_TRUE(decoded_config.has_value());
    EXPECT_EQ(decoded_config.value().w_total_length, 32U);
    EXPECT_EQ(decoded_config.value().b_configuration_value, k_configuration_value);
    const result<interface_descriptor> decoded_iface =
        interface_descriptor::decode(std::span<const uint8_t>{config_rx}.subspan(9U));
    ASSERT_TRUE(decoded_iface.has_value());
    EXPECT_EQ(decoded_iface.value().b_num_endpoints, 2U);

    // USB-CH9-001 / §9.1.1.5: SET_CONFIGURATION opens the bulk endpoints.
    setup = {0x00U, k_request_set_configuration, k_configuration_value, 0U, 0U};
    ASSERT_EQ(control_transfer(setup, {}, k_device_address), error::ok);
    EXPECT_EQ(stack.state(), device_state::configured);
    EXPECT_EQ(stack.configuration(), k_configuration_value);

    // USB-XFER / §5.8.3: host OUT then device IN on the configured bulk pair.
    std::array<uint8_t, 19U> host_out{};
    host_out.fill(0x5AU);
    std::array<uint8_t, 19U> device_out{};
    ASSERT_EQ(bus.device().submit_transfer(k_ep1_out, device_out), error::ok);
    hcd_transfer_request out_req{};
    out_req.device_address = k_device_address;
    out_req.endpoint = k_ep1_out;
    out_req.type = transfer_type::bulk;
    out_req.device_speed = speed::full;
    out_req.max_packet_size = k_bulk_mps;
    out_req.root_port = 1U;
    out_req.buffer = host_out;
    ASSERT_TRUE(bus.host().submit_transfer(out_req).has_value());
    ASSERT_EQ(pump_device(8U), error::ok);
    ASSERT_TRUE(bus.host().poll_event(host_event));
    EXPECT_EQ(host_event.status, hcd_transfer_status::completed);
    EXPECT_EQ(host_event.actual_length, 19U);
    ASSERT_FALSE(listener.completions.empty());
    EXPECT_EQ(listener.completions.back().actual_length, 19U);
    EXPECT_EQ(device_out, host_out);

    std::array<uint8_t, 11U> device_in{};
    device_in.fill(0xA5U);
    std::array<uint8_t, 11U> host_in{};
    ASSERT_EQ(bus.device().submit_transfer(k_ep1_in, device_in), error::ok);
    hcd_transfer_request in_req{};
    in_req.device_address = k_device_address;
    in_req.endpoint = k_ep1_in;
    in_req.type = transfer_type::bulk;
    in_req.device_speed = speed::full;
    in_req.max_packet_size = k_bulk_mps;
    in_req.root_port = 1U;
    in_req.buffer = host_in;
    ASSERT_TRUE(bus.host().submit_transfer(in_req).has_value());
    ASSERT_EQ(pump_device(8U), error::ok);
    ASSERT_TRUE(bus.host().poll_event(host_event));
    EXPECT_EQ(host_event.status, hcd_transfer_status::completed);
    EXPECT_EQ(host_event.actual_length, 11U);
    EXPECT_EQ(host_in, device_in);

    // Power interruption: sim_bus reports vbus_changed(false); stack returns to Attached.
    ASSERT_EQ(bus.host().set_port_power(1U, false), error::ok);
    ASSERT_EQ(pump_device(8U), error::ok);
    EXPECT_EQ(stack.state(), device_state::attached);
    EXPECT_EQ(stack.configuration(), 0U);
    EXPECT_EQ(stack.address(), 0U);
    ASSERT_TRUE(bus.host().poll_event(host_event));
    EXPECT_EQ(host_event.type, hcd_event_type::port_disconnected);
}

} // namespace
