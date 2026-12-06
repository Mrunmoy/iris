// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 03_hid_keyboard.cpp
/// @brief Example 03: USB HID Boot Keyboard (hid_device <-> hid_host + LED SET_REPORT).

#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;

constexpr iris::usb::endpoint_address k_ep_int_in{0x81U};

class keyboard_descriptors final : public iris::device::descriptor_provider
{
public:
    keyboard_descriptors() noexcept
    {
        const uint16_t rlen =
            static_cast<uint16_t>(iris::hid::boot_keyboard_report_descriptor().size());
        m_cfg[25] = static_cast<uint8_t>(rlen & 0xFFU);
        m_cfg[26] = static_cast<uint8_t>(rlen >> 8U);
    }

    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (index == 0U && type == iris::usb::ch9::k_descriptor_device)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (index == 0U && type == iris::usb::ch9::k_descriptor_configuration)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{1U}} : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_eps};
        }
        return error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

private:
    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U, 0x02U, 0x00U, 0x00U, 0x00U, 64U, 0x09U,
                                   0x12U, 0x06U, 0x49U, 0x00U, 0x01U, 0U,    0U,    0U,  1U};
    std::array<uint8_t, 34U> m_cfg{9U, 0x02U, 34U,   0U,    1U, 1U,    0U,    0x80U, 50U,
                                   9U, 0x04U, 0U,    0U,    1U, 0x03U, 0x01U, 0x01U, 0U,
                                   9U, 0x21U, 0x11U, 0x01U, 0U, 1U,    0x22U, 0U,    0U,
                                   7U, 0x05U, 0x81U, 0x03U, 8U, 0U,    10U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_eps{iris::pal::dcd_endpoint_config{
        k_ep_int_in, iris::usb::transfer_type::interrupt, 8U, 1U, 10U}};
};

struct key_listener final : iris::hid::hid_report_listener
{
    uint8_t last_keycode{0U};
    uint32_t reports{0U};

    void on_boot_keyboard(const iris::hid::boot_keyboard_report& report) noexcept override
    {
        last_keycode = report.keycodes[0];
        ++reports;
    }
};

} // namespace

int main()
{
    iris::pal::sim::sim_bus<4U, 8U, 64U> bus{};
    iris::pal::mock::manual_clock clock{};

    keyboard_descriptors descriptors{};
    iris::device::device_stack<2U, 2U, 256U> dev_stack{bus.device(), descriptors};
    iris::hid::hid_device kbd_dev{0U, true};
    if (kbd_dev.set_report_descriptor(iris::hid::boot_keyboard_report_descriptor()) != error::ok)
    {
        return 1;
    }

    iris::host::host_stack<2U> host_stack{bus.host(), clock};
    iris::hid::hid_host kbd_host{host_stack};
    key_listener listener{};
    kbd_host.set_listener(&listener);

    if (dev_stack.register_interface_handler(0U, kbd_dev) != error::ok ||
        host_stack.register_class_driver(0x03U, 0xFFU, 0xFFU, kbd_host) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    auto pump = [&](size_t rounds) -> bool
    {
        for (size_t i = 0U; i < rounds; ++i)
        {
            clock.advance_us(10'000U);
            if (host_stack.poll() != error::ok || bus.step() != error::ok ||
                dev_stack.poll() != error::ok || host_stack.poll() != error::ok)
            {
                return false;
            }
        }
        return true;
    };

    if (!pump(80U) || kbd_host.state() != iris::hid::hid_host_state::running)
    {
        return 1;
    }

    // Device sends key 'A' (HID usage 0x04) over Interrupt IN.
    std::array<uint8_t, 8U> key_a{0x02U /* Left Shift */, 0U, 0x04U /* 'A' */, 0U, 0U, 0U, 0U, 0U};
    if (bus.device().submit_transfer(k_ep_int_in, key_a) != error::ok || !pump(16U) ||
        listener.reports == 0U || listener.last_keycode != 0x04U)
    {
        return 1;
    }

    // Host toggles Caps Lock LED (bit 1) via SET_REPORT.
    const std::array<uint8_t, 1U> caps_led{0x02U};
    if (kbd_host.send_output_report(0U, caps_led) != error::ok || !pump(16U))
    {
        return 1;
    }

    std::printf("[03_hid_keyboard] rdesc=%zu B keycode=0x%02x LED SET_REPORT OK\n",
                kbd_host.report_descriptor().size(), static_cast<unsigned>(listener.last_keycode));
    return 0;
}
