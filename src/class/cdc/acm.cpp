// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file acm.cpp
/// @brief CDC ACM line coding / control line / SERIAL_STATE (USB-ACM-001).

#include "iris/class/cdc/acm.hpp"

#include "iris/class/cdc/wire.hpp"
#include "iris/core/byte_order.hpp"

#include <algorithm>
#include <array>

namespace iris::cdc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint8_t k_class_out = 0x21U;
constexpr uint8_t k_class_in = 0xA1U;

} // namespace

// ── line coding ──────────────────────────────────────────────

bool line_coding::is_valid() const noexcept
{
    // PSTN120 Table 17: bCharFormat 0..2, bParityType 0..4, bDataBits in {5,6,7,8,16}.
    const bool bits_ok = (b_data_bits >= 5U && b_data_bits <= 8U) || b_data_bits == 16U;
    return b_char_format <= 2U && b_parity_type <= 4U && bits_ok;
}

core::error line_coding::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le32(0U, dw_dte_rate);
    w.u8(4U, b_char_format);
    w.u8(5U, b_parity_type);
    w.u8(6U, b_data_bits);
    return w.status();
}

core::result<line_coding> line_coding::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    line_coding out{};
    out.dw_dte_rate = r.le32(0U);
    out.b_char_format = r.u8(4U);
    out.b_parity_type = r.u8(5U);
    out.b_data_bits = r.u8(6U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    return out;
}

// ── serial state ─────────────────────────────────────────────

core::error serial_state_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.u8(0U, k_class_in);
    w.u8(1U, k_notification_serial_state);
    w.le16(2U, 0U);
    w.le16(4U, interface_number);
    w.le16(6U, 2U);
    w.le16(8U, uart_state);
    return w.status();
}

core::result<serial_state_notification>
serial_state_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != k_class_in || bytes[1] != k_notification_serial_state)
    {
        return core::error::malformed;
    }
    wire_reader r{bytes};
    const uint16_t w_value = r.le16(2U);
    const uint16_t w_index = r.le16(4U);
    const uint16_t w_length = r.le16(6U);
    const uint16_t state = r.le16(8U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    // PSTN120 §6.5.4: wValue is zero and wLength is 2.
    if (w_value != 0U || w_length != 2U)
    {
        return core::error::malformed;
    }
    serial_state_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index & 0xFFU);
    out.uart_state = state;
    return out;
}

// ── device ───────────────────────────────────────────────────

acm_device::acm_device(const uint8_t interface_number, const uint8_t bm_capabilities) noexcept
    : m_interface(interface_number)
    , m_capabilities(bm_capabilities)
{
}

// ── requests ─────────────────────────────────────────────────

core::result<size_t> acm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    if ((setup.bm_request_type != k_class_out && setup.bm_request_type != k_class_in) ||
        static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }

    switch (setup.b_request)
    {
        case k_request_set_line_coding:
        {
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            if (setup.w_length != line_coding::k_size || data.size() < line_coding::k_size)
            {
                return core::error::stall;
            }
            const auto decoded = line_coding::decode(data);
            if (!decoded.has_value())
            {
                return decoded.err();
            }
            if (!decoded.value().is_valid())
            {
                return core::error::stall;
            }
            m_coding = decoded.value();
            return size_t{0U};
        }

        case k_request_get_line_coding:
        {
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            // Encode locally so a short wLength returns a truncated structure (USB 2.0 §9.3.5)
            // instead of failing the bounds check of the encoder.
            std::array<uint8_t, line_coding::k_size> buf{};
            const auto err = m_coding.encode(buf);
            if (err != core::error::ok)
            {
                return err;
            }
            const size_t n =
                std::min({static_cast<size_t>(setup.w_length), data.size(), line_coding::k_size});
            std::copy_n(buf.begin(), n, data.begin());
            return n;
        }

        case k_request_set_control_line_state:
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            m_control_lines = static_cast<uint16_t>(setup.w_value & k_control_line_mask);
            return size_t{0U};

        case k_request_send_break:
            if ((m_capabilities & k_acm_cap_send_break) == 0U ||
                setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            m_break_ms = setup.w_value;
            return size_t{0U};

        default: return core::error::unsupported;
    }
}

// ── notifications ────────────────────────────────────────────

core::error acm_device::queue_serial_state(const uint16_t state) noexcept
{
    const auto masked = static_cast<uint16_t>(state & k_serial_state_mask);
    const auto err = m_pending.push(masked);
    if (err != core::error::ok)
    {
        return err;
    }
    m_uart_state = masked;
    return core::error::ok;
}

core::result<size_t> acm_device::pop_notification(const std::span<uint8_t> out) noexcept
{
    if (m_pending.empty())
    {
        return core::error::would_block;
    }
    if (out.size() < serial_state_notification::k_size)
    {
        return core::error::invalid_length;
    }
    serial_state_notification n{};
    n.interface_number = m_interface;
    n.uart_state = m_pending.front();
    const auto err = n.encode(out);
    if (err != core::error::ok)
    {
        return err;
    }
    if (!m_pending.drop_front())
    {
        return core::error::invalid_state;
    }
    m_uart_state = static_cast<uint16_t>(m_uart_state & ~k_serial_state_one_shot_mask);
    return serial_state_notification::k_size;
}

} // namespace iris::cdc
