// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rtos_cdc_acm.hpp
/// @brief Shared zero-heap CDC ACM loopback device for STM32F407 RTOS qualifications
///        (FreeRTOS bcdDevice=0x0201, ThreadX bcdDevice=0x0202, Zephyr bcdDevice=0x0203).

#pragma once

#include "iris/class/cdc/acm.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"
#include "iris/usb/ch9.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace rtos_usb
{

template <typename T>
inline void discard(const T&) noexcept
{
}

inline constexpr uint16_t k_vid = 0x1209U;
inline constexpr uint16_t k_pid = 0x4952U;

[[nodiscard]] inline iris::drivers::dwc2::dwc2_dcd_config stm32f407_dcd_cfg() noexcept
{
    iris::drivers::dwc2::dwc2_dcd_config cfg{};
    cfg.dma_enabled = false;
    cfg.fifo_words = 320U;
    cfg.rx_fifo_words = 128U;
    cfg.ep0_tx_fifo_words = 32U;
    cfg.endpoint_count = 4U;
    cfg.max_speed = iris::usb::speed::full;
    return cfg;
}

/// @brief Zero-heap CDC ACM loopback application parameterized by bcdDevice.
template <uint16_t k_bcd_device>
class cdc_acm_loopback final : public iris::device::descriptor_provider,
                               public iris::device::control_handler
{
public:
    static constexpr iris::usb::endpoint_address k_ep_int_in{0x82U};
    static constexpr iris::usb::endpoint_address k_ep_bulk_out{0x01U};
    static constexpr iris::usb::endpoint_address k_ep_bulk_in{0x81U};

    explicit cdc_acm_loopback(iris::drivers::dwc2::dwc2_dcd& dcd) noexcept
        : m_dcd(dcd)
        , m_stack(dcd, *this)
    {
    }

    [[nodiscard]] bool start() noexcept
    {
        if (m_stack.register_interface_handler(0U, *this) != iris::core::error::ok ||
            m_stack.register_interface_handler(1U, *this) != iris::core::error::ok)
        {
            return false;
        }
        return m_stack.start() == iris::core::error::ok;
    }

    /// @brief Service DWC2 hardware interrupts and drain all Iris stack events.
    void service_usb() noexcept
    {
        m_dcd.handle_irq();
        discard(m_stack.poll());
    }

    [[nodiscard]] uint32_t baud_rate() const noexcept
    {
        return m_acm.coding().dw_dte_rate;
    }

    [[nodiscard]] bool dtr() const noexcept
    {
        return (m_acm.control_line_state() & 1U) != 0U;
    }

    [[nodiscard]] bool rts() const noexcept
    {
        return (m_acm.control_line_state() & 2U) != 0U;
    }

    [[nodiscard]] uint32_t rx_bytes() const noexcept
    {
        return m_rx_bytes;
    }

    [[nodiscard]] uint32_t tx_bytes() const noexcept
    {
        return m_tx_bytes;
    }

    void reset_counters() noexcept
    {
        m_rx_bytes = 0U;
        m_tx_bytes = 0U;
    }

    [[nodiscard]] iris::core::result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (type == iris::usb::ch9::k_descriptor_device && index == 0U)
        {
            return std::span<const uint8_t>{k_dev_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_configuration && index == 0U)
        {
            return std::span<const uint8_t>{k_cfg_desc};
        }
        if (type == iris::usb::ch9::k_descriptor_string)
        {
            switch (index)
            {
                case 0U: return std::span<const uint8_t>{k_str_lang};
                case 1U: return std::span<const uint8_t>{k_str_mfr};
                case 2U: return std::span<const uint8_t>{k_str_prod};
                case 3U: return std::span<const uint8_t>{k_str_ser};
                default: return iris::core::error::not_found;
            }
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] iris::core::result<uint8_t> interface_count(uint8_t cfg) const noexcept override
    {
        return cfg == 1U ? iris::core::result<uint8_t>{uint8_t{2U}}
                         : iris::core::result<uint8_t>{iris::core::error::not_found};
    }

    [[nodiscard]] iris::core::result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t cfg, uint8_t iface, uint8_t alt, iris::usb::speed) const noexcept override
    {
        if (cfg == 1U && iface == 0U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{k_comm_eps};
        }
        if (cfg == 1U && iface == 1U && alt == 0U)
        {
            return std::span<const iris::pal::dcd_endpoint_config>{k_data_eps};
        }
        return iris::core::error::not_found;
    }

    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

    [[nodiscard]] iris::core::result<size_t>
    handle_request(const iris::usb::setup_packet& setup, std::span<uint8_t> data) noexcept override
    {
        return m_acm.handle_request(setup, data);
    }

    void on_configuration_changed(uint8_t cfg) noexcept override
    {
        m_acm.on_configuration_changed(cfg);
        m_configured = (cfg != 0U);
        m_tx_pending = false;
        m_zlp_needed = false;
        if (m_configured)
        {
            discard(m_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
        }
    }

    void on_transfer_complete(const iris::pal::dcd_event& ev) noexcept override
    {
        if (ev.endpoint == k_ep_bulk_out && ev.status == iris::pal::transfer_status::completed)
        {
            m_rx_bytes += ev.actual_length;
            if (ev.actual_length > 0U && !m_tx_pending)
            {
                std::copy_n(m_rx_buf.begin(), ev.actual_length, m_tx_buf.begin());
                m_zlp_needed = (ev.actual_length % 64U) == 0U;
                if (m_dcd.submit_transfer(k_ep_bulk_in,
                                          std::span<uint8_t>{m_tx_buf}.first(ev.actual_length)) ==
                    iris::core::error::ok)
                {
                    m_tx_pending = true;
                }
            }
            else if (m_configured)
            {
                discard(m_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
            }
        }
        else if (ev.endpoint == k_ep_bulk_in)
        {
            if (ev.status == iris::pal::transfer_status::completed)
            {
                m_tx_bytes += ev.actual_length;
            }
            if (m_zlp_needed && ev.status == iris::pal::transfer_status::completed)
            {
                m_zlp_needed = false;
                if (m_dcd.submit_transfer(k_ep_bulk_in, {}) == iris::core::error::ok)
                {
                    return;
                }
            }
            m_tx_pending = false;
            if (m_configured)
            {
                discard(m_dcd.submit_transfer(k_ep_bulk_out, m_rx_buf));
            }
        }
    }

private:
    static constexpr uint8_t k_vid_lo = static_cast<uint8_t>(k_vid & 0xFFU);
    static constexpr uint8_t k_vid_hi = static_cast<uint8_t>(k_vid >> 8U);
    static constexpr uint8_t k_pid_lo = static_cast<uint8_t>(k_pid & 0xFFU);
    static constexpr uint8_t k_pid_hi = static_cast<uint8_t>(k_pid >> 8U);
    static constexpr uint8_t k_bcd_lo = static_cast<uint8_t>(k_bcd_device & 0xFFU);
    static constexpr uint8_t k_bcd_hi = static_cast<uint8_t>(k_bcd_device >> 8U);

    static constexpr std::array<uint8_t, 18U> k_dev_desc{
        18U,      0x01U,    0x00U,    0x02U,    0x02U,    0x00U, 0x00U, 64U, k_vid_lo,
        k_vid_hi, k_pid_lo, k_pid_hi, k_bcd_lo, k_bcd_hi, 1U,    2U,    3U,  1U};

    static constexpr std::array<uint8_t, 67U> k_cfg_desc{
        9U,    0x02U, 67U,   0U,    2U,    1U,    0U,    0x80U, 50U,   9U,    0x04U, 0U,
        0U,    1U,    0x02U, 0x02U, 0x00U, 0U,    5U,    0x24U, 0x00U, 0x10U, 0x01U, // Header
        5U,    0x24U, 0x01U, 0x00U, 0x01U,                                           // Call Mgmt
        4U,    0x24U, 0x02U, 0x02U,                                                  // ACM
        5U,    0x24U, 0x06U, 0x00U, 0x01U,                                           // Union
        7U,    0x05U, 0x82U, 0x03U, 16U,   0U,    8U,    9U,    0x04U, 1U,    0U,    2U,
        0x0AU, 0x00U, 0x00U, 0U,    7U,    0x05U, 0x01U, 0x02U, 64U,   0U,    0U,    7U,
        0x05U, 0x81U, 0x02U, 64U,   0U,    0U};

    static constexpr std::array<uint8_t, 4U> k_str_lang{4U, 0x03U, 0x09U, 0x04U};
    static constexpr std::array<uint8_t, 18U> k_str_mfr{18U, 0x03U, 'I', 0, 'r', 0, 'i', 0, 's', 0,
                                                        ' ', 0,     'U', 0, 'S', 0, 'B', 0};
    static constexpr std::array<uint8_t, 30U> k_str_prod{
        30U, 0x03U, 'S', 0,   'T', 0,   'M', 0,   '3', 0,   '2', 0,   'F', 0,   '4',
        0,   '0',   0,   '7', 0,   ' ', 0,   'R', 0,   'T', 0,   'O', 0,   'S', 0};
    static constexpr std::array<uint8_t, 26U> k_str_ser{26U, 0x03U, '0', 0, '2', 0, '1', 0, '2', 0,
                                                        '0', 0,     '9', 0, '4', 0, '9', 0, '5', 0,
                                                        '2', 0,     '0', 0, '2', 0};

    static constexpr std::array<iris::pal::dcd_endpoint_config, 1U> k_comm_eps{
        iris::pal::dcd_endpoint_config{k_ep_int_in, iris::usb::transfer_type::interrupt, 16U, 1U,
                                       8U}};
    static constexpr std::array<iris::pal::dcd_endpoint_config, 2U> k_data_eps{
        iris::pal::dcd_endpoint_config{k_ep_bulk_out, iris::usb::transfer_type::bulk, 64U, 1U, 0U},
        iris::pal::dcd_endpoint_config{k_ep_bulk_in, iris::usb::transfer_type::bulk, 64U, 1U, 0U}};

    iris::drivers::dwc2::dwc2_dcd& m_dcd;
    iris::device::device_stack<4U, 4U, 512U> m_stack;
    iris::cdc::acm_device m_acm{};
    bool m_configured{false};
    bool m_tx_pending{false};
    bool m_zlp_needed{false};
    uint32_t m_rx_bytes{0U};
    uint32_t m_tx_bytes{0U};
    std::array<uint8_t, 64U> m_rx_buf{};
    std::array<uint8_t, 64U> m_tx_buf{};
};

} // namespace rtos_usb
