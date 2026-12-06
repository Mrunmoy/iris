// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 08_composite_iad.cpp
/// @brief Example 08: Composite Multi-Function Device (IAD: CDC ACM + HID Boot Keyboard).
///
/// Shows how `iris::usb::composite::configuration_builder` and `composite_provider` assemble
/// multiple USB functions atomically with zero dynamic allocation and bind BOTH `acm_host`
/// and `hid_host` simultaneously on one device.

#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/acm_host.hpp"
#include "iris/class/hid/boot_protocol.hpp"
#include "iris/class/hid/hid.hpp"
#include "iris/class/hid/hid_host.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/composite/builder.hpp"
#include "iris/usb/composite/provider.hpp"

#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;

constexpr std::array<uint8_t, 49U> k_acm_body{
    9U, 4U, 0U, 0U,    1U,    2U,  2U,  0U, 0U, 5U, 0x24U, 0U, 0x20U, 1U, 5U,    0x24U, 6U,
    0U, 1U, 7U, 5U,    0x82U, 3U,  16U, 0U, 8U, 9U, 4U,    1U, 0U,    2U, 0x0AU, 0U,    0U,
    0U, 7U, 5U, 0x01U, 2U,    64U, 0U,  0U, 7U, 5U, 0x81U, 2U, 64U,   0U, 0U};

constexpr std::array<iris::pal::dcd_endpoint_config, 1U> k_acm_comm_eps{
    iris::pal::dcd_endpoint_config{iris::usb::endpoint_address{0x82U},
                                   iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
constexpr std::array<iris::pal::dcd_endpoint_config, 2U> k_acm_data_eps{
    iris::pal::dcd_endpoint_config{iris::usb::endpoint_address{0x01U},
                                   iris::usb::transfer_type::bulk, 64U, 1U, 0U},
    iris::pal::dcd_endpoint_config{iris::usb::endpoint_address{0x81U},
                                   iris::usb::transfer_type::bulk, 64U, 1U, 0U}};
constexpr std::array<iris::pal::dcd_endpoint_config, 1U> k_hid_eps{iris::pal::dcd_endpoint_config{
    iris::usb::endpoint_address{0x83U}, iris::usb::transfer_type::interrupt, 8U, 1U, 10U}};

} // namespace

int main()
{
    std::array<uint8_t, 25U> hid_body{9U, 4U,    2U,    0U,    1U, 3U, 1U,    1U, 0U,
                                      9U, 0x21U, 0x11U, 0x01U, 0U, 1U, 0x22U, 0U, 0U,
                                      7U, 5U,    0x83U, 3U,    8U, 0U, 10U};
    const uint16_t rlen =
        static_cast<uint16_t>(iris::hid::boot_keyboard_report_descriptor().size());
    hid_body[16] = static_cast<uint8_t>(rlen & 0xFFU);
    hid_body[17] = static_cast<uint8_t>(rlen >> 8U);

    // Build a 3-interface composite configuration (IAD for ACM IF0+IF1, plus HID IF2).
    iris::usb::composite::configuration_builder builder{};
    const iris::usb::interface_association_descriptor acm_iad{0U, 2U, 0x02U, 0x02U, 0x00U, 0U};
    if (builder.add_associated_function(acm_iad, k_acm_body) != error::ok ||
        builder.add_interface_group(hid_body, 1U) != error::ok ||
        builder.bind_endpoints({0U, 0U, k_acm_comm_eps}) != error::ok ||
        builder.bind_endpoints({1U, 0U, k_acm_data_eps}) != error::ok ||
        builder.bind_endpoints({2U, 0U, k_hid_eps}) != error::ok ||
        !builder.finish(1U, 0U, 0x80U, 50U).has_value())
    {
        return 1;
    }

    iris::usb::device_descriptor dev_desc{};
    dev_desc.bcd_usb = 0x0200U;
    iris::usb::composite::apply_iad_device_codes(dev_desc);
    dev_desc.b_max_packet_size0 = 64U;
    dev_desc.id_vendor = 0x1209U;
    dev_desc.id_product = 0x4907U;

    iris::usb::composite::composite_provider provider{};
    if (provider.load(dev_desc, builder) != error::ok)
    {
        return 1;
    }

    iris::pal::sim::sim_bus<8U, 16U, 64U> bus{};
    iris::pal::mock::manual_clock clock{};
    iris::device::device_stack<4U, 4U, 256U> dev_stack{bus.device(), provider};
    iris::cdc::acm_device acm_dev{};
    iris::hid::hid_device hid_dev{2U, true};
    if (hid_dev.set_report_descriptor(iris::hid::boot_keyboard_report_descriptor()) != error::ok)
    {
        return 1;
    }

    iris::host::host_stack<4U> host_stack{bus.host(), clock};
    iris::cdc::acm_host acm_host{host_stack};
    iris::hid::hid_host hid_host{host_stack};

    if (dev_stack.register_interface_handler(0U, acm_dev) != error::ok ||
        dev_stack.register_interface_handler(1U, acm_dev) != error::ok ||
        dev_stack.register_interface_handler(2U, hid_dev) != error::ok ||
        host_stack.register_class_driver(0x02U, 0x02U, 0xFFU, acm_host) != error::ok ||
        host_stack.register_class_driver(0x03U, 0xFFU, 0xFFU, hid_host) != error::ok ||
        dev_stack.start() != error::ok || host_stack.start() != error::ok)
    {
        return 1;
    }

    for (size_t i = 0U; i < 120U; ++i)
    {
        clock.advance_us(10'000U);
        if (host_stack.poll() != error::ok || bus.step() != error::ok ||
            dev_stack.poll() != error::ok || host_stack.poll() != error::ok)
        {
            return 1;
        }
    }

    if (dev_stack.state() != iris::device::device_state::configured ||
        hid_host.state() != iris::hid::hid_host_state::running)
    {
        return 1;
    }

    iris::cdc::line_coding lc{};
    lc.dw_dte_rate = 921600U;
    if (acm_host.set_line_coding(lc) != error::ok)
    {
        return 1;
    }
    for (size_t i = 0U; i < 20U; ++i)
    {
        clock.advance_us(10'000U);
        if (host_stack.poll() != error::ok || bus.step() != error::ok ||
            dev_stack.poll() != error::ok || host_stack.poll() != error::ok)
        {
            return 1;
        }
    }

    if (acm_dev.coding().dw_dte_rate != 921600U)
    {
        return 1;
    }
    std::printf("[08_composite_iad] Composite IAD bound ACM (baud=%u) + HID (rdesc=%zu B)!\n",
                static_cast<unsigned>(acm_dev.coding().dw_dte_rate),
                hid_host.report_descriptor().size());
    return 0;
}
