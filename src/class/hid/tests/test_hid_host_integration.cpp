// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_hid_host_integration.cpp
/// @brief hid_host ↔ hid_device end-to-end over sim_bus (USB-HID-001..003, USB-HOST-001).
/// @note Spec: USB-HID-1.11 §6.2.1 (HID descriptor), §7.1.1 (GET_DESCRIPTOR(Report)),
///       §7.2.2 (SET_REPORT), §7.2.4 (SET_IDLE), §7.2.6 (SET_PROTOCOL), Appendix B.1/B.2.

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/class/hid/report_parser.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"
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
using iris::hid::boot_keyboard_report;
using iris::hid::boot_mouse_report;
using iris::hid::hid_device;
using iris::hid::hid_device_kind;
using iris::hid::hid_host;
using iris::hid::hid_host_config;
using iris::hid::hid_host_state;
using iris::hid::hid_report_listener;
using iris::hid::main_tag;
using iris::hid::report_field;
using iris::host::device_attach_state;
using iris::host::host_stack;
using iris::host::host_stack_core;
using iris::host::interface_binding;
using iris::pal::dcd_endpoint_config;
using iris::pal::dcd_event;
using iris::pal::transfer_status;
using iris::pal::mock::manual_clock;
using iris::pal::sim::sim_bus;
using iris::usb::endpoint_address;
using iris::usb::setup_packet;
using iris::usb::speed;
using iris::usb::transfer_type;

using bus_type = sim_bus<4U, 8U, 64U>;
using device_stack_type = iris::device::device_stack<2U, 2U, 256U>;
using host_stack_type = host_stack<2U>;

constexpr uint8_t k_configuration_value = 1U;
constexpr endpoint_address k_int_in{0x81U};
constexpr endpoint_address k_int_out{0x01U};
constexpr uint16_t k_int_mps = 8U;
constexpr uint8_t k_int_interval = 10U;

// ── descriptors ──────────────────────────────────────────────

struct hid_shape
{
    uint8_t sub_class{0U};
    uint8_t protocol{0U};
    std::span<const uint8_t> report_descriptor{};
    bool interrupt_out{false};
};

[[nodiscard]] std::vector<uint8_t> make_device_bytes()
{
    // USB-2.0 Table 9-8; class defined at interface level.
    return {18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U,   0x09U,
            0x12U, 0x02U, 0x00U, 0x00U, 0x01U, 0x00U, 0x00U, 0x00U, 1U};
}

[[nodiscard]] std::vector<uint8_t> make_configuration_bytes(const hid_shape& shape)
{
    // Configuration (9) + interface (9) + HID (9, §6.2.1) + endpoints (7 each).
    const uint8_t endpoints = shape.interrupt_out ? 2U : 1U;
    const uint16_t total = static_cast<uint16_t>(27U + 7U * endpoints);
    const uint16_t report_length = static_cast<uint16_t>(shape.report_descriptor.size());
    std::vector<uint8_t> bytes{9U,
                               0x02U,
                               static_cast<uint8_t>(total & 0xFFU),
                               static_cast<uint8_t>(total >> 8U),
                               1U,
                               k_configuration_value,
                               0U,
                               0x80U,
                               50U,
                               9U,
                               0x04U,
                               0U,
                               0U,
                               endpoints,
                               iris::hid::k_class_hid,
                               shape.sub_class,
                               shape.protocol,
                               0U,
                               9U,
                               iris::hid::k_descriptor_type_hid,
                               0x11U,
                               0x01U,
                               0U,
                               1U,
                               iris::hid::k_descriptor_type_report,
                               static_cast<uint8_t>(report_length & 0xFFU),
                               static_cast<uint8_t>(report_length >> 8U),
                               7U,
                               0x05U,
                               k_int_in.raw(),
                               0x03U,
                               static_cast<uint8_t>(k_int_mps),
                               0U,
                               k_int_interval};
    if (shape.interrupt_out)
    {
        const std::array<uint8_t, 7U> out{
            7U, 0x05U, k_int_out.raw(), 0x03U, static_cast<uint8_t>(k_int_mps), 0U, k_int_interval};
        bytes.insert(bytes.end(), out.begin(), out.end());
    }
    return bytes;
}

class hid_descriptors final : public iris::device::descriptor_provider
{
public:
    explicit hid_descriptors(const hid_shape& shape)
        : m_device(make_device_bytes())
        , m_configuration(make_configuration_bytes(shape))
    {
        m_endpoints.push_back(
            dcd_endpoint_config{k_int_in, transfer_type::interrupt, k_int_mps, 1U, k_int_interval});
        if (shape.interrupt_out)
        {
            m_endpoints.push_back(dcd_endpoint_config{k_int_out, transfer_type::interrupt,
                                                      k_int_mps, 1U, k_int_interval});
        }
    }

    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(const uint8_t type, const uint8_t index, const uint16_t /*language_id*/,
               const speed /*bus_speed*/) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{m_device};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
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
            return std::span<const dcd_endpoint_config>{m_endpoints};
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
    std::vector<uint8_t> m_device;
    std::vector<uint8_t> m_configuration;
    std::vector<dcd_endpoint_config> m_endpoints;
};

// ── device function ──────────────────────────────────────────

/// Wraps hid_device (EP0 requests) and records Interrupt endpoint completions (DD-012).
class hid_function final : public iris::device::control_handler
{
public:
    explicit hid_function(hid_device& hid) noexcept
        : m_hid(hid)
    {
    }

    [[nodiscard]] result<size_t> handle_request(const setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_hid.handle_request(setup, data);
    }

    void on_configuration_changed(const uint8_t configuration_value) noexcept override
    {
        m_hid.on_configuration_changed(configuration_value);
    }

    void on_transfer_complete(const dcd_event& event) noexcept override
    {
        completions.push_back(event);
    }

    std::vector<dcd_event> completions{};

private:
    hid_device& m_hid;
};

// ── host listener ────────────────────────────────────────────

class recording_listener final : public hid_report_listener
{
public:
    void on_input_report(const uint8_t interface_number,
                         const std::span<const uint8_t> report) noexcept override
    {
        interfaces.push_back(interface_number);
        reports.emplace_back(report.begin(), report.end());
    }

    void on_boot_keyboard(const boot_keyboard_report& report) noexcept override
    {
        keyboards.push_back(report);
    }

    void on_boot_mouse(const boot_mouse_report& report) noexcept override
    {
        mice.push_back(report);
    }

    std::vector<uint8_t> interfaces{};
    std::vector<std::vector<uint8_t>> reports{};
    std::vector<boot_keyboard_report> keyboards{};
    std::vector<boot_mouse_report> mice{};
};

// ── rig ──────────────────────────────────────────────────────

/// Device and host stacks on one sim_bus, stepped cooperatively with a manual clock.
class hid_rig
{
public:
    hid_rig(const hid_shape& shape, const hid_host_config& config, const bool boot_capable)
        : descriptors(shape)
        , hid(0U, boot_capable, 0U)
        , driver(host, config)
    {
        EXPECT_EQ(hid.set_report_descriptor(shape.report_descriptor), error::ok);
        EXPECT_EQ(device.register_interface_handler(0U, function), error::ok);
        EXPECT_EQ(host.register_class_driver(iris::hid::k_class_hid, 0xFFU, 0xFFU, driver),
                  error::ok);
        driver.set_listener(&listener);
        EXPECT_EQ(device.start(), error::ok);
        EXPECT_EQ(host.start(), error::ok);
    }

    template <typename Predicate>
    [[nodiscard]] bool pump(Predicate done, const size_t max_iterations = 4000U)
    {
        for (size_t i = 0U; i < max_iterations; ++i)
        {
            if (done())
            {
                return true;
            }
            if (host.state_on_port(1U) == device_attach_state::attached)
            {
                clock.advance_us(host_stack_core::k_attach_debounce_us);
            }
            else if (host.state_on_port(1U) == device_attach_state::defaulted &&
                     host.address_on_port(1U) == 0U)
            {
                clock.advance_us(host_stack_core::k_reset_recovery_us);
            }
            if (!poll_both())
            {
                return false;
            }
            const error stepped = bus.step();
            if (stepped != error::ok && stepped != error::queue_full)
            {
                ADD_FAILURE() << "bus.step failed";
                return false;
            }
            if (!poll_both())
            {
                return false;
            }
            clock.advance_us(1000U);
        }
        return done();
    }

    [[nodiscard]] bool poll_both()
    {
        const error host_err = host.poll();
        const error device_err = device.poll();
        if (host_err != error::ok || device_err != error::ok)
        {
            ADD_FAILURE() << "poll failed";
            return false;
        }
        return true;
    }

    [[nodiscard]] bool running()
    {
        return pump([this]() { return driver.is_running(); });
    }

    /// Hand one Interrupt IN report to the device controller and wait for the host to see it.
    [[nodiscard]] bool send_input(const std::vector<uint8_t>& report)
    {
        in_report = report;
        const uint32_t before = driver.report_count();
        if (bus.device().submit_transfer(k_int_in, in_report) != error::ok)
        {
            return false;
        }
        return pump([this, before]() { return driver.report_count() == before + 1U; });
    }

    bus_type bus{speed::full, speed::full};
    hid_descriptors descriptors;
    hid_device hid;
    hid_function function{hid};
    device_stack_type device{bus.device(), descriptors};
    manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    hid_host driver;
    recording_listener listener{};
    std::vector<uint8_t> in_report{};
};

[[nodiscard]] std::vector<uint8_t> to_vector(const std::span<const uint8_t> bytes)
{
    return {bytes.begin(), bytes.end()};
}

} // namespace

// ── boot keyboard ────────────────────────────────────────────

TEST(hid_host_integration, boot_keyboard_enumerates_reports_and_drives_leds)
{
    // USB-HID-003 Appendix B.1 keyboard: GET_DESCRIPTOR(Report) → SET_IDLE → Interrupt IN.
    const hid_shape shape{iris::hid::k_subclass_boot, iris::hid::k_protocol_keyboard,
                          iris::hid::boot_keyboard_report_descriptor(), false};
    hid_host_config config{};
    config.idle_rate = 125U; // §7.2.4: 500 ms recommended for keyboards.
    hid_rig rig{shape, config, true};

    ASSERT_TRUE(rig.running());
    EXPECT_EQ(rig.device.configuration(), k_configuration_value);
    EXPECT_EQ(rig.driver.kind(), hid_device_kind::boot_keyboard);
    EXPECT_EQ(rig.driver.in_endpoint(), k_int_in);
    EXPECT_FALSE(rig.driver.has_out_endpoint());
    EXPECT_EQ(rig.driver.last_error(), error::ok);

    // §6.2.1 wDescriptorLength drives the GET_DESCRIPTOR(Report) length.
    EXPECT_EQ(rig.driver.report_descriptor_length(), shape.report_descriptor.size());
    EXPECT_EQ(to_vector(rig.driver.report_descriptor()), to_vector(shape.report_descriptor));
    ASSERT_TRUE(rig.driver.has_report_layout());
    bool modifiers = false;
    bool leds = false;
    for (const report_field& field : rig.driver.report_layout().fields)
    {
        modifiers = modifiers || (field.tag == main_tag::input && field.report_size == 1U &&
                                  field.report_count == 8U);
        leds = leds || (field.tag == main_tag::output && field.report_size == 1U &&
                        field.report_count == 5U);
    }
    EXPECT_TRUE(modifiers);
    EXPECT_TRUE(leds);

    // §7.2.4: SET_IDLE reached the device.
    EXPECT_EQ(rig.hid.idle_rate(0U), 125U);

    // Left Shift + 'a' 'b' (Usage IDs 04h, 05h).
    const std::vector<uint8_t> pressed{
        iris::hid::k_mod_left_shift, 0U, 0x04U, 0x05U, 0U, 0U, 0U, 0U};
    ASSERT_TRUE(rig.send_input(pressed));
    ASSERT_EQ(rig.listener.keyboards.size(), 1U);
    EXPECT_EQ(rig.listener.keyboards[0].modifiers, iris::hid::k_mod_left_shift);
    EXPECT_EQ(rig.listener.keyboards[0].keycodes[0], 0x04U);
    EXPECT_EQ(rig.listener.keyboards[0].keycodes[1], 0x05U);
    ASSERT_EQ(rig.listener.reports.size(), 1U);
    EXPECT_EQ(rig.listener.reports[0], pressed);
    EXPECT_EQ(rig.listener.interfaces[0], 0U);

    // Release: the host re-primed Interrupt IN after the first report.
    const std::vector<uint8_t> released(8U, 0U);
    ASSERT_TRUE(rig.send_input(released));
    EXPECT_EQ(rig.driver.report_count(), 2U);
    EXPECT_EQ(rig.driver.last_keyboard_report().modifiers, 0U);
    EXPECT_EQ(rig.driver.last_keyboard_report().keycodes[0], 0U);
    EXPECT_EQ(to_vector(rig.driver.last_report()), released);

    // §7.2.2 SET_REPORT(Output) over EP0 since there is no Interrupt OUT pipe.
    ASSERT_EQ(rig.driver.set_keyboard_leds(iris::hid::k_led_caps_lock | iris::hid::k_led_num_lock),
              error::ok);
    EXPECT_EQ(rig.driver.set_keyboard_leds(0U), error::busy);
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.output_count() == 1U; }));
    const std::vector<uint8_t> expected_leds{
        static_cast<uint8_t>(iris::hid::k_led_caps_lock | iris::hid::k_led_num_lock)};
    EXPECT_EQ(to_vector(rig.hid.output_report()), expected_leds);
    EXPECT_EQ(rig.driver.last_error(), error::ok);

    // Polling continues after the control-pipe output.
    ASSERT_TRUE(rig.send_input(pressed));
    EXPECT_EQ(rig.driver.report_count(), 3U);
}

// ── boot mouse ───────────────────────────────────────────────

TEST(hid_host_integration, boot_mouse_delivers_movement_and_buttons_byte_for_byte)
{
    // USB-HID-003 Appendix B.2 mouse; SET_PROTOCOL(Boot) per §7.2.6.
    const hid_shape shape{iris::hid::k_subclass_boot, iris::hid::k_protocol_mouse,
                          iris::hid::boot_mouse_report_descriptor(), false};
    hid_host_config config{};
    config.use_boot_protocol = true;
    hid_rig rig{shape, config, true};

    ASSERT_TRUE(rig.running());
    EXPECT_EQ(rig.driver.kind(), hid_device_kind::boot_mouse);
    EXPECT_EQ(rig.hid.protocol(), iris::hid::k_protocol_boot);
    EXPECT_TRUE(rig.driver.has_report_layout());

    const std::vector<std::vector<uint8_t>> reports{
        {iris::hid::k_mouse_button_1, 0x05U, 0xFDU},
        {static_cast<uint8_t>(iris::hid::k_mouse_button_1 | iris::hid::k_mouse_button_2), 0x80U,
         0x7FU},
        {0x00U, 0x00U, 0x01U},
    };
    for (const std::vector<uint8_t>& report : reports)
    {
        ASSERT_TRUE(rig.send_input(report));
    }
    ASSERT_EQ(rig.listener.reports.size(), reports.size());
    ASSERT_EQ(rig.listener.mice.size(), reports.size());
    for (size_t i = 0U; i < reports.size(); ++i)
    {
        EXPECT_EQ(rig.listener.reports[i], reports[i]);
        EXPECT_EQ(rig.listener.mice[i].buttons, reports[i][0]);
        EXPECT_EQ(rig.listener.mice[i].x, static_cast<int8_t>(reports[i][1]));
        EXPECT_EQ(rig.listener.mice[i].y, static_cast<int8_t>(reports[i][2]));
    }
    EXPECT_EQ(rig.listener.mice[1].x, -128);
    EXPECT_EQ(rig.listener.mice[1].y, 127);
    EXPECT_EQ(rig.driver.last_mouse_report().x, 0);
    EXPECT_EQ(rig.driver.last_mouse_report().y, 1);
    EXPECT_TRUE(rig.listener.keyboards.empty());

    // Disconnect: the stack unbinds and the pending Interrupt IN is cancelled cleanly.
    rig.bus.disconnect_next_step();
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.state() == hid_host_state::unbound; }));
    ASSERT_TRUE(
        rig.pump([&rig]() { return rig.host.state_on_port(1U) == device_attach_state::detached; }));
    EXPECT_EQ(rig.driver.send_output_report(0U, std::array<uint8_t, 1U>{1U}), error::invalid_state);
}

// ── generic hid with interrupt out ───────────────────────────

TEST(hid_host_integration, generic_hid_uses_interrupt_out_for_output_reports)
{
    // HID-1.11 §4.4: an optional Interrupt OUT pipe carries Output reports instead of EP0.
    const hid_shape shape{iris::hid::k_subclass_none, iris::hid::k_protocol_none,
                          iris::hid::boot_mouse_report_descriptor(), true};
    hid_host_config config{};
    config.fetch_report_descriptor = false;
    hid_rig rig{shape, config, false};

    ASSERT_TRUE(rig.running());
    EXPECT_EQ(rig.driver.kind(), hid_device_kind::generic);
    EXPECT_TRUE(rig.driver.has_out_endpoint());
    EXPECT_FALSE(rig.driver.has_report_layout());
    EXPECT_TRUE(rig.driver.report_descriptor().empty());

    std::array<uint8_t, 8U> out_buffer{};
    ASSERT_EQ(rig.bus.device().submit_transfer(k_int_out, out_buffer), error::ok);
    const std::array<uint8_t, 2U> payload{0xAAU, 0xBBU};
    ASSERT_EQ(rig.driver.send_output_report(0U, payload), error::ok);
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.output_count() == 1U; }));
    ASSERT_EQ(rig.function.completions.size(), 1U);
    EXPECT_EQ(rig.function.completions[0].endpoint, k_int_out);
    EXPECT_EQ(rig.function.completions[0].status, transfer_status::completed);
    ASSERT_EQ(rig.function.completions[0].actual_length, 2U);
    EXPECT_EQ(out_buffer[0], 0xAAU);
    EXPECT_EQ(out_buffer[1], 0xBBU);

    // §5.6: a nonzero Report ID prefixes the payload.
    out_buffer.fill(0U);
    ASSERT_EQ(rig.bus.device().submit_transfer(k_int_out, out_buffer), error::ok);
    ASSERT_EQ(rig.driver.send_output_report(5U, std::array<uint8_t, 1U>{0x11U}), error::ok);
    ASSERT_TRUE(rig.pump([&rig]() { return rig.driver.output_count() == 2U; }));
    ASSERT_EQ(rig.function.completions.size(), 2U);
    EXPECT_EQ(rig.function.completions[1].actual_length, 2U);
    EXPECT_EQ(out_buffer[0], 5U);
    EXPECT_EQ(out_buffer[1], 0x11U);

    // Generic interfaces deliver raw reports only.
    ASSERT_TRUE(rig.send_input({0x01U, 0x02U, 0x03U}));
    EXPECT_TRUE(rig.listener.mice.empty());
    ASSERT_EQ(rig.listener.reports.size(), 1U);
    EXPECT_EQ(rig.listener.reports[0], (std::vector<uint8_t>{0x01U, 0x02U, 0x03U}));
}

// ── descriptor validation ────────────────────────────────────

TEST(hid_host_binding, rejects_non_hid_and_missing_interrupt_in)
{
    bus_type bus{};
    manual_clock clock{};
    host_stack_type host{bus.host(), clock};
    hid_host driver{host};

    interface_binding binding{};
    binding.device_address = 1U;
    binding.root_port = 1U;
    binding.interface_class = 0x08U;
    EXPECT_EQ(driver.on_bound(binding), error::unsupported);

    // Interface with a HID descriptor but only a bulk endpoint.
    const std::array<uint8_t, 25U> no_interrupt{9U, 0x04U, 0U,    0U,    1U, 0x03U, 0U,    0U,  0U,
                                                9U, 0x21U, 0x11U, 0x01U, 0U, 1U,    0x22U, 10U, 0U,
                                                7U, 0x05U, 0x81U, 0x02U, 8U, 0U,    0U};
    binding.interface_class = iris::hid::k_class_hid;
    binding.config_descriptor = no_interrupt;
    EXPECT_EQ(driver.on_bound(binding), error::malformed);

    // Truncated descriptor chain.
    const std::array<uint8_t, 3U> truncated{9U, 0x04U, 0U};
    binding.config_descriptor = truncated;
    EXPECT_EQ(driver.on_bound(binding), error::malformed);
    EXPECT_EQ(driver.state(), hid_host_state::unbound);
    EXPECT_EQ(driver.set_keyboard_leds(1U), error::invalid_state);
}
