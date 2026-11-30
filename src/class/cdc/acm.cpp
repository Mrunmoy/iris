// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file acm.cpp
/// @brief CDC ACM line coding / control line / SERIAL_STATE (USB-ACM-001).

#include "iris/class/cdc/acm.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::cdc
{

core::error line_coding::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    (void)core::store_le32(out, 0U, dw_dte_rate);
    out[4] = b_char_format;
    out[5] = b_parity_type;
    out[6] = b_data_bits;
    return core::error::ok;
}

core::result<line_coding> line_coding::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    const auto rate = core::load_le32(bytes, 0U);
    if (!rate.has_value())
    {
        return core::error::invalid_length;
    }
    line_coding out{};
    out.dw_dte_rate = rate.value();
    out.b_char_format = bytes[4];
    out.b_parity_type = bytes[5];
    out.b_data_bits = bytes[6];
    return out;
}

core::error serial_state_notification::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = 0xA1U;
    out[1] = k_notification_serial_state;
    (void)core::store_le16(out, 2U, 0U);
    (void)core::store_le16(out, 4U, interface_number);
    (void)core::store_le16(out, 6U, 2U);
    (void)core::store_le16(out, 8U, uart_state);
    return core::error::ok;
}

core::result<serial_state_notification>
serial_state_notification::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes[0] != 0xA1U || bytes[1] != k_notification_serial_state)
    {
        return core::error::malformed;
    }
    const auto w_index = core::load_le16(bytes, 4U);
    const auto w_length = core::load_le16(bytes, 6U);
    const auto state = core::load_le16(bytes, 8U);
    if (!w_index.has_value() || !w_length.has_value() || !state.has_value())
    {
        return core::error::invalid_length;
    }
    if (w_length.value() != 2U)
    {
        return core::error::malformed;
    }
    serial_state_notification out{};
    out.interface_number = static_cast<uint8_t>(w_index.value() & 0xFFU);
    out.uart_state = state.value();
    return out;
}

acm_device::acm_device(const uint8_t interface_number, const uint8_t bm_capabilities) noexcept
    : m_interface(interface_number)
    , m_capabilities(bm_capabilities)
{
}

core::result<size_t> acm_device::handle_request(const usb::setup_packet& setup,
                                                const std::span<uint8_t> data) noexcept
{
    constexpr uint8_t k_class_out = 0x21U;
    constexpr uint8_t k_class_in = 0xA1U;
    if ((setup.bm_request_type != k_class_out && setup.bm_request_type != k_class_in) ||
        static_cast<uint8_t>(setup.w_index & 0xFFU) != m_interface)
    {
        return core::error::unsupported;
    }

    switch (setup.b_request)
    {
        case k_request_set_line_coding:
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            {
                const auto decoded = line_coding::decode(data);
                if (!decoded.has_value())
                {
                    return decoded.err();
                }
                m_coding = decoded.value();
            }
            return size_t{0U};

        case k_request_get_line_coding:
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_in)
            {
                return core::error::unsupported;
            }
            {
                const auto err = m_coding.encode(data);
                if (err != core::error::ok)
                {
                    return err;
                }
            }
            return line_coding::k_size;

        case k_request_set_control_line_state:
            if ((m_capabilities & k_acm_cap_line) == 0U || setup.bm_request_type != k_class_out)
            {
                return core::error::unsupported;
            }
            m_control_lines = setup.w_value;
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

} // namespace iris::cdc
