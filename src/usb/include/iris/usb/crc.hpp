// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file crc.hpp
/// @brief USB token CRC5 and data CRC16 generation and checking (USB 2.0 §8.3.5).
/// @note Bit-value convention: bit i of every field and CRC value passed to or returned from
///       this API is the i-th bit on the bus (USB 2.0 §8.1, LSb first). With that convention
///       the 16 bits that follow a token PID are `field | (crc5 << 11)`, and the CRC16 of a
///       data packet is appended low byte first.

#pragma once

#include <cstdint>
#include <span>

namespace iris::usb
{

// ── constants ────────────────────────────────────────────────

/// @brief Token CRC generator polynomial 00101B (x^5 + x^2 + 1), written x^4..x^0.
inline constexpr uint8_t k_crc5_polynomial = 0x05U;

/// @brief Token CRC residual 01100B left in the checker register (x^4..x^0) after an
///        error-free field and its CRC.
inline constexpr uint8_t k_crc5_residual = 0x0CU;

/// @brief Data CRC generator polynomial 1000000000000101B (x^16 + x^15 + x^2 + 1), x^15..x^0.
inline constexpr uint16_t k_crc16_polynomial = 0x8005U;

/// @brief Data CRC residual 1000000000001101B left in the checker register (x^15..x^0).
inline constexpr uint16_t k_crc16_residual = 0x800DU;

/// @brief Number of bits protected by the token CRC5 (ADDR + ENDP, or the SOF frame number).
inline constexpr uint8_t k_token_field_bits = 11U;

/// @brief Mask selecting the 11-bit token field.
inline constexpr uint16_t k_token_field_mask = 0x07FFU;

/// @brief Mask selecting a 5-bit CRC5 value.
inline constexpr uint8_t k_crc5_mask = 0x1FU;

// ── token field ──────────────────────────────────────────────

/// @brief Pack a token's ADDR and ENDP fields into the 11-bit CRC5-protected field.
/// @param address Device address; only bits 6..0 are used.
/// @param endpoint Endpoint number; only bits 3..0 are used.
/// @return ADDR in bits 6..0 and ENDP in bits 10..7, in bus order.
[[nodiscard]] constexpr uint16_t token_field(const uint8_t address, const uint8_t endpoint) noexcept
{
    return static_cast<uint16_t>((address & 0x7FU) | ((endpoint & 0x0FU) << 7U));
}

// ── crc5 ─────────────────────────────────────────────────────

/// @brief Generate the CRC5 of an 11-bit token field (ADDR/ENDP or SOF frame number).
/// @param field Field value in bus order; bits 15..11 are ignored.
/// @return The five CRC bits to transmit after the field, bit 0 first (range 0..31).
[[nodiscard]] uint8_t crc5(uint16_t field) noexcept;

/// @brief Check a received 11-bit token field together with its CRC5.
/// @param field_with_crc The 16 bits that follow the PID, in bus order: field in bits 10..0
///        and the received CRC5 in bits 15..11.
/// @return true when the checker register ends at the CRC5 residual.
[[nodiscard]] bool check_crc5(uint16_t field_with_crc) noexcept;

// ── crc16 ────────────────────────────────────────────────────

/// @brief Generate the CRC16 of a data packet's data field.
/// @param data Data bytes in transmission order (each byte sent LSb first). May be empty.
/// @return The sixteen CRC bits to transmit after the data, bit 0 first; on the wire this is
///         the low byte followed by the high byte.
[[nodiscard]] uint16_t crc16(std::span<const uint8_t> data) noexcept;

/// @brief Check a received data field together with its trailing two CRC16 bytes.
/// @param data_with_crc Data bytes followed by the received CRC16 (low byte first).
/// @return true when the checker register ends at the CRC16 residual; false if
///         @p data_with_crc is shorter than the two CRC bytes.
[[nodiscard]] bool check_crc16(std::span<const uint8_t> data_with_crc) noexcept;

} // namespace iris::usb
