// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file device_test_fixture.hpp
/// @brief Shared fakes and GoogleTest fixture for the device stack tests.
/// @note Spec references are USB-2.0 (references/specs/core/usb-2_0/.../usb_20.pdf); page
///       numbers are the printed page numbers (PDF page = printed + 28).

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/device/device_state.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/mock_device_controller.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace iris::device::test
{

using core::error;
using pal::dcd_endpoint_config;
using pal::transfer_status;
using pal::mock::dcd_method;
using usb::endpoint_address;
using usb::setup_packet;
using usb::speed;
using usb::transfer_type;

// ── request constants, restated from the spec ────────────────
// Kept independent of the implementation's private header on purpose.

// Table 9-4 (p.251).
inline constexpr uint8_t k_get_status = 0U;
inline constexpr uint8_t k_clear_feature = 1U;
inline constexpr uint8_t k_set_feature = 3U;
inline constexpr uint8_t k_set_address = 5U;
inline constexpr uint8_t k_get_descriptor = 6U;
inline constexpr uint8_t k_set_descriptor = 7U;
inline constexpr uint8_t k_get_configuration = 8U;
inline constexpr uint8_t k_set_configuration = 9U;
inline constexpr uint8_t k_get_interface = 10U;
inline constexpr uint8_t k_set_interface = 11U;
inline constexpr uint8_t k_synch_frame = 12U;

// Table 9-3 (p.250) bmRequestType values.
inline constexpr uint8_t k_out_device = 0x00U;
inline constexpr uint8_t k_out_interface = 0x01U;
inline constexpr uint8_t k_out_endpoint = 0x02U;
inline constexpr uint8_t k_in_device = 0x80U;
inline constexpr uint8_t k_in_interface = 0x81U;
inline constexpr uint8_t k_in_endpoint = 0x82U;

// Table 9-2 (p.248) type field.
inline constexpr uint8_t k_type_class = 0x20U;
inline constexpr uint8_t k_type_vendor = 0x40U;
inline constexpr uint8_t k_type_reserved = 0x60U;

// Table 9-5 (p.251).
inline constexpr uint8_t k_desc_device = 1U;
inline constexpr uint8_t k_desc_configuration = 2U;
inline constexpr uint8_t k_desc_string = 3U;
inline constexpr uint8_t k_desc_interface = 4U;
inline constexpr uint8_t k_desc_endpoint = 5U;
inline constexpr uint8_t k_desc_device_qualifier = 6U;
inline constexpr uint8_t k_desc_other_speed = 7U;
inline constexpr uint8_t k_desc_interface_power = 8U;

// Table 9-6 (p.252).
inline constexpr uint16_t k_endpoint_halt = 0U;
inline constexpr uint16_t k_device_remote_wakeup = 1U;
inline constexpr uint16_t k_test_mode = 2U;

inline constexpr endpoint_address k_ep0_out{0x00U};
inline constexpr endpoint_address k_ep0_in{0x80U};
inline constexpr endpoint_address k_ep1_in{0x81U};
inline constexpr endpoint_address k_ep2_out{0x02U};
inline constexpr endpoint_address k_ep3_in{0x83U};

[[nodiscard]] constexpr uint16_t descriptor_value(const uint8_t type, const uint8_t index) noexcept
{
    return static_cast<uint16_t>((type << 8U) | index);
}

// ── descriptor bytes ─────────────────────────────────────────

// Table 9-8 (p.262-263): bcdUSB 2.00 at offset 2, bMaxPacketSize0 64 at offset 7.
inline constexpr std::array<uint8_t, 18> k_device_descriptor{
    18U,   1U,    0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x34U,
    0x12U, 0x78U, 0x56U, 0x00U, 0x01U, 1U,    2U,    0U,  2U};

// Same device with bMaxPacketSize0 = 8 (full-speed).
inline constexpr std::array<uint8_t, 18> k_device_descriptor_mps8{
    18U,   1U,    0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 8U, 0x34U,
    0x12U, 0x78U, 0x56U, 0x00U, 0x01U, 1U,    2U,    0U, 2U};

// USB 1.1 device (bcdUSB 0110H), §9.2.6.6 (p.247).
inline constexpr std::array<uint8_t, 18> k_device_descriptor_usb11{
    18U,   1U,    0x10U, 0x01U, 0x00U, 0x00U, 0x00U, 64U, 0x34U,
    0x12U, 0x78U, 0x56U, 0x00U, 0x01U, 1U,    2U,    0U,  2U};

// Invalid bMaxPacketSize0 (7) and a truncated device descriptor.
inline constexpr std::array<uint8_t, 18> k_device_descriptor_bad_mps{
    18U,   1U,    0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 7U, 0x34U,
    0x12U, 0x78U, 0x56U, 0x00U, 0x01U, 1U,    2U,    0U, 2U};
inline constexpr std::array<uint8_t, 3> k_device_descriptor_truncated{18U, 1U, 0x00U};

[[nodiscard]] constexpr std::array<uint8_t, 32> make_configuration_32() noexcept
{
    std::array<uint8_t, 32> bytes{};
    for (size_t i = 0U; i < bytes.size(); ++i)
    {
        bytes[i] = static_cast<uint8_t>(0xA0U + i);
    }
    bytes[0] = 9U;
    bytes[1] = 2U;
    return bytes;
}

template <size_t N>
[[nodiscard]] constexpr std::array<uint8_t, N> make_pattern(const uint8_t seed) noexcept
{
    std::array<uint8_t, N> bytes{};
    for (size_t i = 0U; i < N; ++i)
    {
        bytes[i] = static_cast<uint8_t>(seed + i);
    }
    return bytes;
}

inline constexpr std::array<uint8_t, 32> k_configuration_1 = make_configuration_32();
inline constexpr std::array<uint8_t, 64> k_configuration_64 = make_pattern<64>(0x10U);
inline constexpr std::array<uint8_t, 130> k_configuration_130 = make_pattern<130>(0x20U);
inline constexpr std::array<uint8_t, 300> k_configuration_300 = make_pattern<300>(0x30U);
inline constexpr std::array<uint8_t, 16> k_configuration_16 = make_pattern<16>(0x40U);
inline constexpr std::array<uint8_t, 4> k_string_0{4U, 3U, 0x09U, 0x04U};
inline constexpr std::array<uint8_t, 10> k_string_1{10U, 3U, 'I', 0U, 'r', 0U, 'i', 0U, 's', 0U};
inline constexpr std::array<uint8_t, 10> k_device_qualifier{10U, 6U, 0x00U, 0x02U, 0U,
                                                            0U,  0U, 64U,   1U,    0U};
inline constexpr std::array<uint8_t, 9> k_other_speed{9U, 7U, 9U, 0U, 1U, 1U, 0U, 0x80U, 50U};

// ── endpoint layouts ─────────────────────────────────────────
// Configuration 1: interface 0 alt 0 = EP1 IN interrupt; interface 1 alt 0 = none,
// alt 1 = EP2 OUT bulk + EP3 IN isochronous.
// Configuration 2: interface 0 alt 0 = EP1 IN bulk.
// Configuration 3: nine interfaces (more than the stack's MaxInterfaces of 8).
// Configuration 4: two interfaces, interface 1 missing (provider error).
// Configuration 5: interface 0 alt 0 = EP1 IN twice (controller refuses the duplicate).

inline constexpr std::array<dcd_endpoint_config, 1> k_c1_i0_a0{
    dcd_endpoint_config{k_ep1_in, transfer_type::interrupt, 8U, 1U, 10U}};
inline constexpr std::array<dcd_endpoint_config, 2> k_c1_i1_a1{
    dcd_endpoint_config{k_ep2_out, transfer_type::bulk, 64U, 1U, 0U},
    dcd_endpoint_config{k_ep3_in, transfer_type::isochronous, 192U, 1U, 1U}};
inline constexpr std::array<dcd_endpoint_config, 2> k_c1_i1_a1_hs{
    dcd_endpoint_config{k_ep2_out, transfer_type::bulk, 512U, 1U, 0U},
    dcd_endpoint_config{k_ep3_in, transfer_type::isochronous, 192U, 1U, 1U}};
inline constexpr std::array<dcd_endpoint_config, 1> k_c2_i0_a0{
    dcd_endpoint_config{k_ep1_in, transfer_type::bulk, 64U, 1U, 0U}};
inline constexpr std::array<dcd_endpoint_config, 2> k_c5_i0_a0{
    dcd_endpoint_config{k_ep1_in, transfer_type::bulk, 64U, 1U, 0U},
    dcd_endpoint_config{k_ep1_in, transfer_type::bulk, 64U, 1U, 0U}};

// ── fake descriptor provider ─────────────────────────────────

class fake_descriptors final : public descriptor_provider
{
public:
    [[nodiscard]] core::result<std::span<const uint8_t>>
    descriptor(const uint8_t type, const uint8_t index, const uint16_t language_id,
               const speed bus_speed) const noexcept override
    {
        ++descriptor_calls;
        last_type = type;
        last_index = index;
        last_language_id = language_id;
        last_speed = bus_speed;
        switch (type)
        {
            case k_desc_device:
                if (index == 0U)
                {
                    return device;
                }
                break;
            case k_desc_configuration:
                if (index == 0U)
                {
                    return configuration;
                }
                if (index == 1U)
                {
                    return std::span<const uint8_t>{k_configuration_64};
                }
                if (index == 2U)
                {
                    return std::span<const uint8_t>{k_configuration_130};
                }
                if (index == 3U)
                {
                    return std::span<const uint8_t>{k_configuration_300};
                }
                if (index == 4U)
                {
                    return std::span<const uint8_t>{k_configuration_16};
                }
                break;
            case k_desc_string:
                if (index == 0U && language_id == 0U)
                {
                    return std::span<const uint8_t>{k_string_0};
                }
                if (index == 1U && language_id == 0x0409U)
                {
                    return std::span<const uint8_t>{k_string_1};
                }
                break;
            case k_desc_device_qualifier:
                if (index == 0U)
                {
                    return std::span<const uint8_t>{k_device_qualifier};
                }
                break;
            case k_desc_other_speed:
                if (index == 0U)
                {
                    return std::span<const uint8_t>{k_other_speed};
                }
                break;
            default: break;
        }
        return error::not_found;
    }

    [[nodiscard]] core::result<uint8_t>
    interface_count(const uint8_t configuration_value) const noexcept override
    {
        switch (configuration_value)
        {
            case 1U: return uint8_t{2U};
            case 2U: return uint8_t{1U};
            case 3U: return uint8_t{9U};
            case 4U: return uint8_t{2U};
            case 5U: return uint8_t{1U};
            default: return error::not_found;
        }
    }

    [[nodiscard]] core::result<std::span<const dcd_endpoint_config>>
    endpoints(const uint8_t configuration_value, const uint8_t interface_number,
              const uint8_t alternate_setting, const speed bus_speed) const noexcept override
    {
        using span_t = std::span<const dcd_endpoint_config>;
        if (configuration_value == 1U)
        {
            if (swap_endpoint_owner && alternate_setting == 0U)
            {
                return interface_number == 1U ? span_t{k_c1_i0_a0} : span_t{};
            }
            if (interface_number == 0U && alternate_setting == 0U)
            {
                return span_t{k_c1_i0_a0};
            }
            if (interface_number == 1U && alternate_setting == 0U)
            {
                return span_t{};
            }
            if (interface_number == 1U && alternate_setting == 1U)
            {
                return bus_speed == speed::high ? span_t{k_c1_i1_a1_hs} : span_t{k_c1_i1_a1};
            }
        }
        if (configuration_value == 2U && interface_number == 0U && alternate_setting == 0U)
        {
            return span_t{k_c2_i0_a0};
        }
        if (configuration_value == 3U && interface_number < 9U && alternate_setting == 0U)
        {
            return span_t{};
        }
        if (configuration_value == 4U && interface_number == 0U && alternate_setting == 0U)
        {
            return span_t{k_c1_i0_a0};
        }
        if (configuration_value == 5U && interface_number == 0U && alternate_setting == 0U)
        {
            return span_t{k_c5_i0_a0};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(const uint8_t /*configuration_value*/) const noexcept override
    {
        return is_self_powered;
    }

    [[nodiscard]] bool
    remote_wakeup_supported(const uint8_t /*configuration_value*/) const noexcept override
    {
        return supports_remote_wakeup;
    }

    std::span<const uint8_t> device{k_device_descriptor};
    std::span<const uint8_t> configuration{k_configuration_1};
    bool swap_endpoint_owner{false};
    bool is_self_powered{false};
    bool supports_remote_wakeup{true};
    mutable size_t descriptor_calls{0U};
    mutable uint8_t last_type{0U};
    mutable uint8_t last_index{0U};
    mutable uint16_t last_language_id{0U};
    mutable speed last_speed{speed::low};
};

// ── recording control handler ────────────────────────────────

class recording_handler final : public control_handler
{
public:
    [[nodiscard]] core::result<size_t>
    handle_request(const setup_packet& setup, const std::span<uint8_t> data) noexcept override
    {
        ++calls;
        last_setup = setup;
        data_size = data.size();
        received.assign(data.begin(), data.end());
        if (reply_error != error::ok)
        {
            return reply_error;
        }
        const size_t count = reply.size() < data.size() ? reply.size() : data.size();
        for (size_t i = 0U; i < count; ++i)
        {
            data[i] = reply[i];
        }
        return reply_length_override.value_or(count);
    }

    void on_configuration_changed(const uint8_t configuration_value) noexcept override
    {
        configurations.push_back(configuration_value);
    }

    [[nodiscard]] error on_interface_changed(const uint8_t interface_number,
                                             const uint8_t alternate_setting) noexcept override
    {
        interface_changes.emplace_back(interface_number, alternate_setting);
        return interface_result;
    }

    void on_transfer_complete(const pal::dcd_event& event) noexcept override
    {
        completions.push_back(event);
    }
    std::vector<pal::dcd_event> completions{};
    size_t calls{0U};
    setup_packet last_setup{};
    size_t data_size{0U};
    std::vector<uint8_t> received{};
    std::vector<uint8_t> reply{};
    error reply_error{error::ok};
    core::result<size_t> reply_length_override{error::not_found};
    std::vector<uint8_t> configurations{};
    std::vector<std::pair<uint8_t, uint8_t>> interface_changes{};
    error interface_result{error::ok};
};

// ── recording listener ───────────────────────────────────────

class recording_listener final : public device_listener
{
public:
    void on_state_changed(const device_state state) noexcept override
    {
        states.push_back(state);
    }

    void on_transfer_complete(const pal::dcd_event& event) noexcept override
    {
        transfers.push_back(event);
    }

    void on_sof(const uint16_t frame_number) noexcept override
    {
        frames.push_back(frame_number);
    }

    void on_endpoint_halt_cleared(const endpoint_address address) noexcept override
    {
        halts_cleared.push_back(address);
    }

    [[nodiscard]] bool test_mode_supported(const uint8_t selector) const noexcept override
    {
        ++test_mode_queries;
        return supports_test_mode && selector != 0x04U;
    }

    void enter_test_mode(const uint8_t selector) noexcept override
    {
        test_modes.push_back(selector);
    }

    std::vector<device_state> states{};
    std::vector<pal::dcd_event> transfers{};
    std::vector<uint16_t> frames{};
    std::vector<endpoint_address> halts_cleared{};
    std::vector<uint8_t> test_modes{};
    bool supports_test_mode{true};
    mutable size_t test_mode_queries{0U};
};

// ── fixture ──────────────────────────────────────────────────

using test_dcd = pal::mock::mock_device_controller<512U, 32U>;
using test_stack = device_stack<4U, 8U, 256U>;

class device_stack_test : public ::testing::Test
{
protected:
    // ── lifecycle helpers ────────────────────────────────────

    void start()
    {
        ASSERT_EQ(stack.start(), error::ok);
        ASSERT_EQ(stack.state(), device_state::attached);
    }

    void poll()
    {
        ASSERT_EQ(stack.poll(), error::ok);
    }

    void bus_reset(const speed bus_speed = speed::high)
    {
        ASSERT_EQ(dcd.inject_bus_reset(bus_speed), error::ok);
        poll();
    }

    /// Start, reset, and leave the stack in the Default state.
    void to_default(const speed bus_speed = speed::high)
    {
        start();
        bus_reset(bus_speed);
        ASSERT_EQ(stack.state(), device_state::default_);
    }

    /// Default -> Address via SET_ADDRESS(7).
    void to_address(const speed bus_speed = speed::high)
    {
        to_default(bus_speed);
        no_data(k_out_device, k_set_address, 7U, 0U);
        ASSERT_EQ(stack.state(), device_state::address);
    }

    /// Address -> Configured via SET_CONFIGURATION(value).
    void to_configured(const uint8_t value = 1U, const speed bus_speed = speed::high)
    {
        to_address(bus_speed);
        no_data(k_out_device, k_set_configuration, value, 0U);
        ASSERT_EQ(stack.state(), device_state::configured);
    }

    // ── control transfer helpers ─────────────────────────────

    void send_setup(const uint8_t bm_request_type, const uint8_t b_request, const uint16_t w_value,
                    const uint16_t w_index, const uint16_t w_length)
    {
        ASSERT_EQ(
            dcd.inject_setup(setup_packet{bm_request_type, b_request, w_value, w_index, w_length}),
            error::ok);
        poll();
    }

    [[nodiscard]] bool ep0_stalled() const
    {
        return dcd.is_stalled(k_ep0_in) && dcd.is_stalled(k_ep0_out);
    }

    /// No-data request expected to succeed: the status IN ZLP is pending; complete it.
    void no_data(const uint8_t bm_request_type, const uint8_t b_request, const uint16_t w_value,
                 const uint16_t w_index, const error expected = error::ok)
    {
        send_setup(bm_request_type, b_request, w_value, w_index, 0U);
        ASSERT_FALSE(ep0_stalled());
        ASSERT_TRUE(dcd.has_pending(k_ep0_in));
        ASSERT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
        ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
        EXPECT_EQ(stack.poll(), expected);
        ASSERT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
    }

    /// Request expected to be refused with a protocol STALL (USB-2.0 §8.5.3.4, §9.2.7).
    void expect_stall(const uint8_t bm_request_type, const uint8_t b_request,
                      const uint16_t w_value, const uint16_t w_index, const uint16_t w_length)
    {
        send_setup(bm_request_type, b_request, w_value, w_index, w_length);
        EXPECT_TRUE(ep0_stalled());
        EXPECT_FALSE(dcd.has_pending(k_ep0_in));
        EXPECT_FALSE(dcd.has_pending(k_ep0_out));
        EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::stalled);
    }

    /// Control read expected to succeed; returns the Data stage bytes (before ZLP) and finishes
    /// the transfer with the host's status OUT.
    [[nodiscard]] std::vector<uint8_t> read(const uint8_t bm_request_type, const uint8_t b_request,
                                            const uint16_t w_value, const uint16_t w_index,
                                            const uint16_t w_length)
    {
        send_setup(bm_request_type, b_request, w_value, w_index, w_length);
        EXPECT_FALSE(ep0_stalled());
        EXPECT_TRUE(dcd.has_pending(k_ep0_in));
        EXPECT_TRUE(dcd.has_pending(k_ep0_out));
        const std::span<uint8_t> sent = dcd.pending_buffer(k_ep0_in);
        std::vector<uint8_t> bytes(sent.begin(), sent.end());
        EXPECT_EQ(dcd.complete_transfer(k_ep0_in, static_cast<uint32_t>(sent.size())), error::ok);
        EXPECT_EQ(stack.poll(), error::ok);
        if (dcd.has_pending(k_ep0_in))
        {
            // Zero-length packet ending the Data stage (§5.5.3).
            EXPECT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
            EXPECT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
            EXPECT_EQ(stack.poll(), error::ok);
        }
        EXPECT_EQ(dcd.complete_transfer(k_ep0_out, 0U), error::ok);
        EXPECT_EQ(stack.poll(), error::ok);
        EXPECT_EQ(stack.pipe().current_stage(), control_pipe::stage::idle);
        return bytes;
    }

    /// Control write expected to succeed through the status IN.
    void write(const uint8_t bm_request_type, const uint8_t b_request, const uint16_t w_value,
               const uint16_t w_index, const std::vector<uint8_t>& payload)
    {
        send_setup(bm_request_type, b_request, w_value, w_index,
                   static_cast<uint16_t>(payload.size()));
        ASSERT_FALSE(ep0_stalled());
        ASSERT_TRUE(dcd.has_pending(k_ep0_out));
        ASSERT_EQ(dcd.complete_out_transfer(k_ep0_out, payload), error::ok);
        poll();
        ASSERT_FALSE(ep0_stalled());
        ASSERT_TRUE(dcd.has_pending(k_ep0_in));
        ASSERT_TRUE(dcd.pending_buffer(k_ep0_in).empty());
        ASSERT_EQ(dcd.complete_transfer(k_ep0_in, 0U), error::ok);
        poll();
    }

    [[nodiscard]] static uint16_t le16(const std::vector<uint8_t>& bytes)
    {
        return bytes.size() < 2U ? uint16_t{0xFFFFU}
                                 : static_cast<uint16_t>(bytes[0] | (bytes[1] << 8U));
    }

    test_dcd dcd{};
    fake_descriptors descriptors{};
    test_stack stack{dcd, descriptors};
};

} // namespace iris::device::test
