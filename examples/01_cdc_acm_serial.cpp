// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 01_cdc_acm_serial.cpp
/// @brief Example 01: USB Virtual COM Port (CDC ACM Device <-> Host).
///
/// The device application (acm_serial_app) is 100% OS-independent and zero-heap:
/// drop it onto bare-metal STM32/Pi/i.MX RT, FreeRTOS, ThreadX, or Zephyr by swapping
/// `sim_bus` in `main()` for `dwc2_dcd` / `chipidea_dcd` (or `dwc2_hcd` / `chipidea_hcd`).

#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/acm_host.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/mock/manual_clock.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/ch9.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;

constexpr iris::usb::endpoint_address k_ep_int_in{0x82U};
constexpr iris::usb::endpoint_address k_ep_bulk_out{0x01U};
constexpr iris::usb::endpoint_address k_ep_bulk_in{0x81U};

// ── Portable Embedded USB Device Application (Zero Heap) ─────

class acm_descriptors final : public iris::device::descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (index != 0U)
        {
            return error::not_found;
        }
        if (type == iris::usb::ch9::k_descriptor_device)
        {
            return std::span<const uint8_t>{m_dev};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration)
        {
            return std::span<const uint8_t>{m_cfg};
        }
        return error::not_found;
    }

    [[nodiscard]] result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? result<uint8_t>{uint8_t{2U}} : result<uint8_t>{error::not_found};
    }

    [[nodiscard]] result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{m_data_eps};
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
    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                   0x12U, 0x02U, 0x49U, 0x00U, 0x01U, 0U,    0U,    0U,  1U};
    std::array<uint8_t, 58U> m_cfg{
        9U,    0x02U, 58U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,
        0U,    1U,    0x02U, 0x02U, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x20U, 0x01U, 5U,
        0x24U, 0x06U, 0x00U, 0x01U, 7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,    9U,
        0x04U, 1U,    0U,    2U,    0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U,
        64U,   0U,    0U,    7U,    0x05U, 0x81U, 0x02U, 64U,   0U,    0U};
    std::array<iris::pal::dcd_endpoint_config, 1U> m_comm_eps{iris::pal::dcd_endpoint_config{
        k_ep_int_in, iris::usb::transfer_type::interrupt, 16U, 1U, 8U}};
    std::array<iris::pal::dcd_endpoint_config, 2U> m_data_eps{
        iris::pal::dcd_endpoint_config{k_ep_bulk_out, iris::usb::transfer_type::bulk, 64U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_ep_bulk_in, iris::usb::transfer_type::bulk, 64U, 1U, 0U}};
};

/// Loops back every Bulk OUT serial frame on Bulk IN.
class acm_echo_device final : public iris::device::control_handler
{
public:
    explicit acm_echo_device(iris::pal::device_controller& dcd) noexcept
        : m_dcd(dcd)
    {
    }

    [[nodiscard]] result<size_t> handle_request(const iris::usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept override
    {
        return m_acm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_configured = cfg != 0U;
        if (m_configured)
        {
            const error err = m_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf);
            if (err != error::ok)
            {
                std::fprintf(stderr, "prime bulk out failed: %u\n", static_cast<unsigned>(err));
            }
        }
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out && ev.status == iris::pal::transfer_status::completed &&
            ev.actual_length > 0U)
        {
            std::copy_n(m_rx_buf.begin(), ev.actual_length, m_tx_buf.begin());
            const error tx_err = m_dcd.submit_transfer(
                k_ep_bulk_in, std::span<uint8_t>{m_tx_buf}.first(ev.actual_length));
            const error rx_err = m_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf);
            if (tx_err != error::ok || rx_err != error::ok)
            {
                std::fprintf(stderr, "echo resubmit failed\n");
            }
        }
    }

    [[nodiscard]] const iris::cdc::acm_device& acm() const noexcept
    {
        return m_acm;
    }

private:
    iris::pal::device_controller& m_dcd;
    iris::cdc::acm_device m_acm{};
    bool m_configured{false};
    std::array<uint8_t, 64U> m_rx_buf{};
    std::array<uint8_t, 64U> m_tx_buf{};
};

} // namespace

// ── Host Simulation Runner (Swap sim_bus for dwc2/chipidea on MCU) ──

int main()
{
    iris::pal::sim::sim_bus<4U, 8U, 64U> bus{};
    iris::pal::mock::manual_clock clock{};

    acm_descriptors descriptors{};
    iris::device::device_stack<4U, 4U, 256U> dev_stack{bus.device(), descriptors};
    acm_echo_device echo_dev{bus.device()};

    iris::host::host_stack<4U> host_stack{bus.host(), clock};
    iris::cdc::acm_host acm_host{host_stack};

    if (dev_stack.register_interface_handler(0U, echo_dev) != error::ok ||
        dev_stack.register_interface_handler(1U, echo_dev) != error::ok ||
        host_stack.register_class_driver(0x02U, 0x02U, 0xFFU, acm_host) != error::ok ||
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

    if (!pump(40U) || dev_stack.state() != iris::device::device_state::configured)
    {
        return 1;
    }

    // Configure 115200 8N1 and assert DTR + RTS.
    iris::cdc::line_coding coding{};
    coding.dw_dte_rate = 115200U;
    if (acm_host.set_line_coding(coding) != error::ok || !pump(16U) ||
        acm_host.set_control_line_state(true, true) != error::ok || !pump(16U))
    {
        return 1;
    }

    // Send a serial message from Host -> Device and read the echo back.
    static constexpr std::array<uint8_t, 16U> k_msg{'H', 'e', 'l', 'l', 'o', ',', ' ', 'I',
                                                    'r', 'i', 's', ' ', 'A', 'C', 'M', '!'};
    if (acm_host.send_data(k_msg) != error::ok || !pump(24U))
    {
        return 1;
    }

    std::array<uint8_t, 32U> rx{};
    const result<size_t> n = acm_host.poll_rx(rx);
    if (!n.has_value() || n.value() != k_msg.size() ||
        !std::equal(k_msg.begin(), k_msg.end(), rx.begin()))
    {
        return 1;
    }

    std::printf("[01_cdc_acm] baud=%u dtr_rts=0x%x echoed='%.*s'\n",
                static_cast<unsigned>(echo_dev.acm().coding().dw_dte_rate),
                static_cast<unsigned>(echo_dev.acm().control_line_state()),
                static_cast<int>(n.value()), reinterpret_cast<const char*>(rx.data()));
    return 0;
}
