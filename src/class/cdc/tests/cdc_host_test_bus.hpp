// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file cdc_host_test_bus.hpp
/// @brief Host/device simulation fixture shared by CDC and RNDIS integration tests.
#pragma once
#include "cdc_test_net.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"

#include <gtest/gtest.h>

#include <algorithm>
namespace iris::cdc::test
{
// ── descriptors ──────────────────────────────────────────────
/// @brief Two-interface CDC configuration, with optional idle data alternate.
class host_descriptors final : public device::descriptor_provider
{
public:
    /// @brief Construct ACM, ECM, NCM or RNDIS interface descriptors.
    explicit host_descriptors(uint8_t subclass, uint8_t protocol = 0, uint8_t cls = 2) noexcept
        : active_alt(subclass == 6 || subclass == 13 ? 1U : 0U)
    {
        const std::array<uint8_t, 35U> prefix{
            9, 2,    0, 0,    2, 1, 0,    0x80, 50, 9, 4, 0, 0,    1, cls, subclass, protocol, 0,
            5, 0x24, 0, 0x20, 1, 5, 0x24, 6,    0,  1, 7, 5, 0x82, 3, 16,  0,        8};
        std::copy(prefix.begin(), prefix.end(), config.begin());
        size_t pos = prefix.size();
        if (active_alt)
        {
            const std::array<uint8_t, 9U> idle{9, 4, 1, 0, 0, 0x0A, 0, 0, 0};
            std::copy(idle.begin(), idle.end(), config.begin() + static_cast<ptrdiff_t>(pos));
            pos += idle.size();
        }
        const std::array<uint8_t, 23U> data{9, 4,  1, active_alt, 2, 0x0A, 0,    0, 0,  7, 5, 1,
                                            2, 64, 0, 0,          7, 5,    0x81, 2, 64, 0, 0};
        std::copy(data.begin(), data.end(), config.begin() + static_cast<ptrdiff_t>(pos));
        length = pos + data.size();
        config[2] = static_cast<uint8_t>(length);
    }
    /// @brief Encoded device/configuration descriptors.
    [[nodiscard]] core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, usb::speed) const noexcept override
    {
        if (index != 0)
        {
            return core::error::not_found;
        }
        if (type == 1)
        {
            return std::span<const uint8_t>{device_bytes};
        }
        if (type == 2)
        {
            return std::span<const uint8_t>{config}.first(length);
        }
        return core::error::not_found;
    }
    /// @brief This configuration has two interfaces.
    [[nodiscard]] core::result<uint8_t> interface_count(uint8_t value) const noexcept override
    {
        if (value != 1)
        {
            return core::error::not_found;
        }
        return uint8_t{2};
    }
    /// @brief Endpoint layouts for each alternate.
    [[nodiscard]] core::result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t value, uint8_t iface, uint8_t alt, usb::speed) const noexcept override
    {
        if (value != 1)
        {
            return core::error::not_found;
        }
        if (iface == 0 && alt == 0)
        {
            return std::span<const pal::dcd_endpoint_config>{notification};
        }
        if (iface == 1 && alt == active_alt)
        {
            return std::span<const pal::dcd_endpoint_config>{bulk};
        }
        if (iface == 1 && alt == 0)
        {
            return std::span<const pal::dcd_endpoint_config>{};
        }
        return core::error::not_found;
    }
    /// @brief Bus powered.
    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    /// @brief No remote wakeup.
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }
    std::array<uint8_t, 18U> device_bytes{18,   1, 0, 2, 0, 0, 0, 64, 9,
                                          0x12, 1, 0, 0, 1, 0, 0, 0,  1}; ///< Device descriptor.
    std::array<uint8_t, 80U> config{}; ///< Configuration storage.
    size_t length{0};                  ///< Valid descriptor bytes.
    uint8_t active_alt;                ///< Active data alternate.
    std::array<pal::dcd_endpoint_config, 1U> notification{
        {{usb::endpoint_address{0x82}, usb::transfer_type::interrupt, 16, 1,
          0}}}; ///< Notification endpoint.
    std::array<pal::dcd_endpoint_config, 2U> bulk{
        {{usb::endpoint_address{1}, usb::transfer_type::bulk, 64, 1, 1},
         {usb::endpoint_address{0x81}, usb::transfer_type::bulk, 64, 1, 1}}}; ///< Data endpoints.
};
/// @brief Records bulk completion lengths without owning event polling.
class bulk_completion final : public device::control_handler
{
public:
    /// @brief Forward class requests to the actual device function.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> bytes) noexcept override
    {
        if (request_count < requests.size())
        {
            requests[request_count++] = setup;
        }
        const core::result<size_t> result = function->handle_request(setup, bytes);
        if (corrupt_response && setup.bm_request_type == 0xA1 && setup.b_request == 1 &&
            result.has_value() && result.value() >= 12)
        {
            bytes[8] ^= 0x40;
        }
        return result;
    }
    /// @brief Forward alternate selection.
    [[nodiscard]] core::error on_interface_changed(uint8_t iface, uint8_t alt) noexcept override
    {
        return function->on_interface_changed(iface, alt);
    }
    /// @brief Forward configuration lifecycle.
    void on_configuration_changed(uint8_t value) noexcept override
    {
        function->on_configuration_changed(value);
    }
    std::array<usb::setup_packet, 16U> requests{}; ///< Observed class requests.
    size_t request_count{0};                       ///< Captured requests.
    bool corrupt_response{false};                  ///< Corrupt a RNDIS completion RequestID.
    device::control_handler* function{nullptr};    ///< Wrapped function, owned by the test.
    /// @brief Capture completed OUT transfers.
    void on_transfer_complete(const pal::dcd_event& event) noexcept override
    {
        if (event.endpoint.raw() == 1)
        {
            out_length = event.actual_length;
            ++out_count;
        }
    }
    uint32_t out_length{0}; ///< Last received byte count.
    size_t out_count{0};    ///< Completion count.
};
/// @brief Full enumerating host and device with a deterministic clock.
class host_bus
{
public:
    /// @brief Select the function's interface class triple.
    explicit host_bus(uint8_t subclass, uint8_t protocol = 0, uint8_t cls = 2) noexcept
        : descriptors(subclass, protocol, cls)
        , device(bus.device(), descriptors)
        , host(bus.host(), clock)
    {
    }
    /// @brief Start both stacks and register a function on both interfaces.
    void start(host::class_driver& driver, device::control_handler& function, uint8_t subclass,
               uint8_t protocol = 0, uint8_t cls = 2)
    {
        completion.function = &function;
        ASSERT_EQ(device.register_interface_handler(0, completion), core::error::ok);
        ASSERT_EQ(device.register_interface_handler(1, completion), core::error::ok);
        ASSERT_EQ(host.register_class_driver(cls, subclass, protocol, driver), core::error::ok);
        ASSERT_EQ(device.start(), core::error::ok);
        ASSERT_EQ(host.start(), core::error::ok);
        pump();
        ASSERT_NE(host.address_on_port(1), 0);
        ASSERT_EQ(device.state(), device::device_state::configured);
    }
    /// @brief Advance simulation and drain both stack dispatchers.
    void pump(size_t steps = 300)
    {
        for (size_t i = 0; i < steps; ++i)
        {
            clock.advance_ms(1);
            ASSERT_EQ(bus.step(), core::error::ok);
            ASSERT_EQ(device.poll(), core::error::ok);
            ASSERT_EQ(host.poll(), core::error::ok);
        }
    }
    /// @brief Submit device OUT storage for the next host transmission.
    void post_out()
    {
        ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{1}, out), core::error::ok);
    }
    /// @brief Submit device IN bytes and complete the host's primed receive.
    void send_in(std::span<uint8_t> bytes)
    {
        ASSERT_EQ(bus.device().submit_transfer(usb::endpoint_address{0x81}, bytes),
                  core::error::ok);
        pump();
    }
    /// @brief Disconnect and drain cancellation completions while drivers are alive.
    void detach()
    {
        ASSERT_EQ(device.stop(), core::error::ok);
        pump();
        ASSERT_EQ(host.stop(), core::error::ok);
    }
    pal::sim::sim_bus<8U, 8U, 64U> bus{};      ///< Simulated wire.
    host_descriptors descriptors;              ///< Descriptor storage.
    device::device_stack<4U, 4U, 512U> device; ///< Device dispatcher.
    pal::mock::manual_clock clock{};           ///< Deterministic clock.
    host::host_stack<> host;                   ///< Host dispatcher.
    bulk_completion completion{};              ///< Device bulk completion observer.
    std::array<uint8_t, 16384U> out{};         ///< Device OUT storage.
};
} // namespace iris::cdc::test
