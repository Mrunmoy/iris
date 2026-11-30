// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file acm.hpp
/// @brief CDC Abstract Control Model requests and SERIAL_STATE (USB-ACM-001).
/// @note Spec: PSTN120 §§5.3.2, 6.3.10–6.3.13, 6.5.4.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

inline constexpr uint8_t k_request_set_line_coding = 0x20U;
inline constexpr uint8_t k_request_get_line_coding = 0x21U;
inline constexpr uint8_t k_request_set_control_line_state = 0x22U;
inline constexpr uint8_t k_request_send_break = 0x23U;
inline constexpr uint8_t k_notification_serial_state = 0x20U;

inline constexpr uint8_t k_acm_cap_comm_feature = 0x01U;
inline constexpr uint8_t k_acm_cap_line = 0x02U;
inline constexpr uint8_t k_acm_cap_send_break = 0x04U;
inline constexpr uint8_t k_acm_cap_network_connection = 0x08U;

inline constexpr uint16_t k_control_line_dtr = 0x0001U;
inline constexpr uint16_t k_control_line_rts = 0x0002U;

struct line_coding
{
    static constexpr size_t k_size = 7U;
    uint32_t dw_dte_rate{115200U};
    uint8_t b_char_format{0U};
    uint8_t b_parity_type{0U};
    uint8_t b_data_bits{8U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<line_coding> decode(std::span<const uint8_t> bytes) noexcept;
};

struct serial_state_notification
{
    static constexpr size_t k_size = 10U;
    uint8_t interface_number{0U};
    uint16_t uart_state{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<serial_state_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

class acm_device final : public device::control_handler
{
public:
    explicit acm_device(uint8_t interface_number = 0U,
                        uint8_t bm_capabilities = k_acm_cap_line | k_acm_cap_send_break) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] const line_coding& coding() const noexcept
    {
        return m_coding;
    }
    [[nodiscard]] uint16_t control_line_state() const noexcept
    {
        return m_control_lines;
    }
    [[nodiscard]] uint16_t break_duration_ms() const noexcept
    {
        return m_break_ms;
    }
    [[nodiscard]] uint16_t uart_state() const noexcept
    {
        return m_uart_state;
    }
    void set_uart_state(uint16_t state) noexcept
    {
        m_uart_state = state;
    }

private:
    uint8_t m_interface{0U};
    uint8_t m_capabilities{0U};
    line_coding m_coding{};
    uint16_t m_control_lines{0U};
    uint16_t m_break_ms{0U};
    uint16_t m_uart_state{0U};
};

} // namespace iris::cdc
