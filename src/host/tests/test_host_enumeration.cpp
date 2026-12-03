// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_host_enumeration.cpp
/// @brief Host stack enumerates device_stack over sim_bus (USB-HOST-001).
/// @note Spec: USB-2.0 §7.1.7.3 debounce, §7.1.7.5 reset/recovery, §9.1.2 / §9.4.6.

#include "iris/core/error.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_listener.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace
{

using iris::core::error;
using iris::core::result;
using iris::device::descriptor_provider;
using iris::device::device_stack;
using iris::device::device_state;
using iris::host::class_driver;
using iris::host::device_attach_state;
using iris::host::host_listener;
using iris::host::host_stack;
using iris::host::interface_binding;
using iris::pal::dcd_endpoint_config;
using iris::pal::mock::manual_clock;
using iris::pal::sim::sim_bus;
using iris::usb::configuration_descriptor;
using iris::usb::device_descriptor;
using iris::usb::endpoint_address;
using iris::usb::endpoint_descriptor;
using iris::usb::interface_descriptor;
using iris::usb::speed;
using iris::usb::transfer_type;
using iris::usb::validate_endpoint;
using iris::usb::ch9::k_configuration_required;
using iris::usb::ch9::k_descriptor_configuration;
using iris::usb::ch9::k_descriptor_device;

using bus_type = sim_bus<8U, 8U, 32U>;
using device_stack_type = device_stack<4U, 4U, 256U>;
using host_stack_type = host_stack<4U>;

constexpr endpoint_address k_ep1_out{0x01U};
constexpr endpoint_address k_ep1_in{0x81U};
constexpr uint8_t k_configuration_value = 1U;
constexpr uint16_t k_ep0_mps = 64U;
constexpr uint16_t k_bulk_mps = 64U;

[[nodiscard]] std::array<uint8_t, device_descriptor::k_size> make_device_bytes()
{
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

class recording_listener final : public host_listener
{
public:
    void on_device_state(const uint8_t root_port, const uint8_t address,
                         const device_attach_state state, const speed /*speed*/) noexcept override
    {
        ports.push_back(root_port);
        addresses.push_back(address);
        states.push_back(state);
    }

    void on_enumeration_failed(const uint8_t root_port, const error reason) noexcept override
    {
        failed_port = root_port;
        fail_reason = reason;
    }

    std::vector<uint8_t> ports{};
    std::vector<uint8_t> addresses{};
    std::vector<device_attach_state> states{};
    uint8_t failed_port{0U};
    error fail_reason{error::ok};
};

class recording_class_driver final : public class_driver
{
public:
    [[nodiscard]] error on_bound(const interface_binding& binding) noexcept override
    {
        bindings.push_back(binding);
        return error::ok;
    }

    void on_unbound(const interface_binding& /*binding*/) noexcept override
    {
        ++unbinds;
    }

    std::vector<interface_binding> bindings{};
    int unbinds{0};
};

class host_enumeration_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        host.set_listener(&listener);
        ASSERT_EQ(host.register_class_driver(0xFFU, 0xFFU, 0xFFU, driver), error::ok);
        ASSERT_EQ(device.start(), error::ok);
        ASSERT_EQ(host.start(), error::ok);
    }

    /// Cooperative pump: host poll, device poll, bus step, with clock advances for timers.
    [[nodiscard]] error pump_until_configured(const std::size_t max_iters = 256U) noexcept
    {
        for (std::size_t i = 0U; i < max_iters; ++i)
        {
            if (host.state_on_port(1U) == device_attach_state::configured &&
                device.state() == device_state::configured)
            {
                return error::ok;
            }
            // Advance past debounce / reset-recovery windows when those phases are pending.
            if (host.state_on_port(1U) == device_attach_state::attached)
            {
                clock.advance_us(iris::host::host_stack_core::k_attach_debounce_us);
            }
            else if (host.state_on_port(1U) == device_attach_state::defaulted &&
                     host.address_on_port(1U) == 0U)
            {
                clock.advance_us(iris::host::host_stack_core::k_reset_recovery_us);
            }

            const error host_err = host.poll();
            if (host_err != error::ok)
            {
                return host_err;
            }
            const error step_err = bus.step();
            if (step_err != error::ok && step_err != error::queue_full)
            {
                return step_err;
            }
            const error device_err = device.poll();
            if (device_err != error::ok)
            {
                return device_err;
            }
            const error idle_err = bus.run_until_idle(8U);
            if (idle_err != error::ok)
            {
                return idle_err;
            }
            const error poll_err = device.poll();
            if (poll_err != error::ok)
            {
                return poll_err;
            }
            const error host_poll_err = host.poll();
            if (host_poll_err != error::ok)
            {
                return host_poll_err;
            }
            clock.advance_us(2000U);
        }
        return error::timeout;
    }

    bus_type bus{speed::full, speed::full};
    encoded_descriptors descriptors{make_device_bytes(), make_configuration_bytes()};
    device_stack_type device{bus.device(), descriptors};
    manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    recording_listener listener{};
    recording_class_driver driver{};
};

} // namespace

TEST_F(host_enumeration_test, enumerates_device_stack_over_sim_bus)
{
    // USB-HOST-001: debounce → reset → partial device descriptor → SET_ADDRESS →
    // GET descriptors → SET_CONFIGURATION.
    ASSERT_EQ(pump_until_configured(), error::ok);
    EXPECT_EQ(device.state(), device_state::configured);
    EXPECT_EQ(host.state_on_port(1U), device_attach_state::configured);
    EXPECT_NE(host.address_on_port(1U), 0U);
    EXPECT_EQ(device.address(), host.address_on_port(1U));
    EXPECT_EQ(device.configuration(), k_configuration_value);
    ASSERT_FALSE(listener.states.empty());
    EXPECT_EQ(listener.states.back(), device_attach_state::configured);
    ASSERT_EQ(driver.bindings.size(), 1U);
    EXPECT_EQ(driver.bindings[0].interface_class, 0xFFU);
    EXPECT_EQ(driver.bindings[0].device_address, host.address_on_port(1U));
}

// ── USB-HOST-001 scripted controller regressions ───────────────
#include "iris/pal/mock/mock_host_controller.hpp"

namespace
{
class scripted_host : public ::testing::Test
{
protected:
    using controller_type = iris::pal::mock::mock_host_controller<128U, 16U, 4U>;
    void SetUp() override
    {
        host.set_listener(&listener);
        ASSERT_EQ(host.start(), error::ok);
    }
    void begin(speed bus_speed = speed::full)
    {
        ASSERT_EQ(controller.inject_connect(1U), error::ok);
        ASSERT_EQ(host.poll(), error::ok);
        clock.advance_us(100000U);
        ASSERT_EQ(host.poll(), error::ok);
        ASSERT_EQ(controller.complete_port_reset(1U, bus_speed), error::ok);
        ASSERT_EQ(host.poll(), error::ok);
        clock.advance_us(10000U);
        ASSERT_EQ(host.poll(), error::ok);
    }
    iris::pal::hcd_transfer_handle pending(uint8_t address)
    {
        const auto handle = controller.find_pending(address, {});
        EXPECT_TRUE(handle.has_value());
        return handle.value_or({});
    }
    void partial(uint8_t mps = 64U)
    {
        std::array<uint8_t, 8U> bytes{18U, 1U, 0U, 2U, 0U, 0U, 0U, mps};
        ASSERT_EQ(controller.complete_in_transfer(pending(0U), bytes), error::ok);
        ASSERT_EQ(host.poll(), error::ok);
    }
    void address()
    {
        ASSERT_EQ(controller.complete_transfer(pending(0U),
                                               iris::pal::hcd_transfer_status::completed, 0U),
                  error::ok);
        ASSERT_EQ(host.poll(), error::ok);
        clock.advance_us(2000U);
        ASSERT_EQ(host.poll(), error::ok);
    }
    void full()
    {
        const auto bytes = make_device_bytes();
        ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)), bytes),
                  error::ok);
        ASSERT_EQ(host.poll(), error::ok);
    }
    controller_type controller{};
    manual_clock clock{};
    host_stack_type host{controller, clock};
    recording_listener listener{};
};

TEST_F(scripted_host, address_recovery_is_at_least_two_ms)
{
    begin();
    partial();
    ASSERT_EQ(
        controller.complete_transfer(pending(0U), iris::pal::hcd_transfer_status::completed, 0U),
        error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(controller.pending_transfer_count(), 0U);
    clock.advance_us(1999U);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(controller.pending_transfer_count(), 0U);
    clock.advance_us(1U);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(controller.pending_transfer_count(), 1U);
}

TEST_F(scripted_host, address_zero_serializes_reset)
{
    ASSERT_EQ(controller.inject_connect(1U), error::ok);
    ASSERT_EQ(controller.inject_connect(2U), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    clock.advance_us(100000U);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_TRUE(controller.is_port_resetting(1U));
    EXPECT_FALSE(controller.is_port_resetting(2U));
    ASSERT_EQ(controller.complete_port_reset(1U, speed::full), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    clock.advance_us(10000U);
    ASSERT_EQ(host.poll(), error::ok);
    partial();
    address();
    EXPECT_TRUE(controller.is_port_resetting(2U));
}

TEST_F(scripted_host, high_speed_starts_at_64_and_rejects_8)
{
    begin(speed::high);
    EXPECT_EQ(controller.pending_request(pending(0U)).value().max_packet_size, 64U);
    partial(8U);
    EXPECT_EQ(listener.fail_reason, error::malformed);
}

TEST_F(scripted_host, low_speed_starts_at_8_and_rejects_64)
{
    begin(speed::low);
    EXPECT_EQ(controller.pending_request(pending(0U)).value().max_packet_size, 8U);
    partial(64U);
    EXPECT_EQ(listener.fail_reason, error::malformed);
}

TEST_F(scripted_host, oversized_configuration_fails_explicitly)
{
    begin();
    partial();
    address();
    full();
    std::array<uint8_t, 9U> bytes{9U, 2U, 1U, 2U, 1U, 1U, 0U, 0x80U, 50U};
    ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)), bytes), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(listener.fail_reason, error::no_buffer);
}

TEST_F(scripted_host, malformed_full_device_is_rejected)
{
    begin();
    partial();
    address();
    auto bytes = make_device_bytes();
    bytes[17] = 0U;
    ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)), bytes), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(listener.fail_reason, error::malformed);
}

TEST_F(scripted_host, submission_failure_fails_port)
{
    begin();
    controller.fail_next(iris::pal::mock::hcd_method::submit_transfer, error::busy);
    partial();
    EXPECT_EQ(listener.fail_reason, error::busy);
    EXPECT_EQ(host.state_on_port(1U), device_attach_state::detached);
}

TEST_F(scripted_host, reset_timeout_and_overcurrent_power_off)
{
    ASSERT_EQ(controller.inject_connect(1U), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    clock.advance_us(100000U);
    ASSERT_EQ(host.poll(), error::ok);
    clock.advance_us(iris::host::host_stack_core::k_reset_timeout_us - 1U);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(listener.fail_reason, error::ok);
    clock.advance_us(1U);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(listener.fail_reason, error::timeout);
    ASSERT_EQ(controller.inject_overcurrent(2U), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_FALSE(controller.is_port_powered(2U));
}

TEST_F(scripted_host, stop_cancels_transfer_and_propagates_power_error)
{
    begin();
    controller.fail_next(iris::pal::mock::hcd_method::set_port_power, error::io_error);
    EXPECT_EQ(host.stop(), error::io_error);
    EXPECT_EQ(controller.pending_transfer_count(), 0U);
}

TEST_F(scripted_host, binds_only_alt_zero_and_unbinds_exact_association)
{
    class driver_type final : public class_driver
    {
    public:
        error on_bound(const interface_binding& value) noexcept override
        {
            bound = value;
            ++binds;
            return error::ok;
        }
        void on_unbound(const interface_binding& value) noexcept override
        {
            unbound = value;
            ++unbinds;
        }
        interface_binding bound{}, unbound{};
        unsigned binds{0U}, unbinds{0U};
    } driver;
    ASSERT_EQ(host.register_class_driver(0xFFU, 0xFFU, 0xFFU, driver), error::ok);
    begin();
    partial();
    address();
    full();
    std::array<uint8_t, 27U> config{9U, 2U, 27U, 0U, 1U, 1U,    0U, 0x80U, 50U,
                                    9U, 4U, 3U,  0U, 0U, 0xFFU, 0U, 0U,    0U,
                                    9U, 4U, 3U,  1U, 0U, 0xFFU, 0U, 0U,    0U};
    ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)),
                                              std::span<const uint8_t>{config}.first(9U)),
              error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)), config),
              error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    ASSERT_EQ(controller.complete_transfer(pending(host.address_on_port(1U)),
                                           iris::pal::hcd_transfer_status::completed, 0U),
              error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(driver.binds, 1U);
    EXPECT_EQ(driver.bound.interface_number, 3U);
    ASSERT_EQ(controller.inject_disconnect(1U), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(driver.unbinds, 1U);
    EXPECT_EQ(driver.unbound.interface_number, driver.bound.interface_number);
    EXPECT_EQ(driver.unbound.alternate_setting, 0U);
    EXPECT_EQ(driver.unbound.device_address, driver.bound.device_address);
}

TEST_F(scripted_host, malformed_configuration_headers_and_children)
{
    for (unsigned scenario = 0U; scenario < 5U; ++scenario)
    {
        ASSERT_EQ(host.stop(), error::ok);
        ASSERT_EQ(host.start(), error::ok);
        listener.fail_reason = error::ok;
        begin();
        partial();
        address();
        full();
        std::array<uint8_t, 18U> config{9U, 2U, 18U, 0U, 1U, 1U,    0U, 0x80U, 50U,
                                        9U, 4U, 0U,  0U, 0U, 0xFFU, 0U, 0U,    0U};
        if (scenario == 0U)
        {
            config[2] = 8U;
        }
        if (scenario == 1U)
        {
            config[5] = 0U;
        }
        if (scenario == 2U)
        {
            config[8] = 251U;
        }
        ASSERT_EQ(controller.complete_in_transfer(pending(host.address_on_port(1U)),
                                                  std::span<const uint8_t>{config}.first(9U)),
                  error::ok);
        ASSERT_EQ(host.poll(), error::ok);
        if (scenario >= 3U)
        {
            config[9] = 0U;
            const size_t length = scenario == 3U ? 18U : 17U;
            ASSERT_EQ(
                controller.complete_in_transfer(pending(host.address_on_port(1U)),
                                                std::span<const uint8_t>{config}.first(length)),
                error::ok);
            ASSERT_EQ(host.poll(), error::ok);
        }
        EXPECT_EQ(listener.fail_reason, error::malformed);
    }
}

TEST_F(scripted_host, disconnect_during_enumeration_drains_before_reconnect)
{
    begin();
    const auto old_handle = pending(0U);
    ASSERT_EQ(controller.inject_disconnect(1U), error::ok);
    ASSERT_EQ(controller.inject_connect(1U), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(host.state_on_port(1U), device_attach_state::attached);
    EXPECT_FALSE(controller.pending_request(old_handle).has_value());
    clock.advance_us(100000U);
    ASSERT_EQ(host.poll(), error::ok);
    ASSERT_EQ(controller.complete_port_reset(1U, speed::full), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    clock.advance_us(10000U);
    ASSERT_EQ(host.poll(), error::ok);
    iris::pal::hcd_event stale{};
    stale.type = iris::pal::hcd_event_type::transfer_complete;
    stale.handle = old_handle;
    stale.actual_length = 8U;
    ASSERT_EQ(controller.inject_event(stale), error::ok);
    ASSERT_EQ(host.poll(), error::ok);
    EXPECT_EQ(controller.pending_transfer_count(), 1U);
}
} // namespace

// ── startup rollback ──────────────────────────────────────────
TEST(host_startup, rolls_back_powered_ports_on_later_failure)
{
    class failing_power_controller final : public iris::pal::host_controller
    {
    public:
        error init() noexcept override
        {
            return error::ok;
        }
        iris::pal::hcd_capabilities capabilities() const noexcept override
        {
            return {speed::full, 3U, 1U, false};
        }
        error set_port_power(uint8_t port, bool on) noexcept override
        {
            if (port == 3U && on)
            {
                return error::io_error;
            }
            powered[port - 1U] = on;
            return error::ok;
        }
        error reset_port(uint8_t) noexcept override
        {
            return error::unsupported;
        }
        result<iris::pal::hcd_transfer_handle>
        submit_transfer(const iris::pal::hcd_transfer_request&) noexcept override
        {
            return error::unsupported;
        }
        error cancel_transfer(iris::pal::hcd_transfer_handle) noexcept override
        {
            return error::not_found;
        }
        uint16_t frame_number() const noexcept override
        {
            return 0U;
        }
        bool poll_event(iris::pal::hcd_event&) noexcept override
        {
            return false;
        }
        std::array<bool, 3U> powered{};
    } controller;
    manual_clock clock;
    host_stack_type host{controller, clock};
    EXPECT_EQ(host.start(), error::io_error);
    EXPECT_FALSE(controller.powered[0]);
    EXPECT_FALSE(controller.powered[1]);
    EXPECT_FALSE(controller.powered[2]);
}
