// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/crc.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

// USB-2.0 §8.3.5 (usb_20.pdf p.198) defines the generator and checker as a shift register,
// seeded with all ones, that for each bus bit XORs the register's high-order bit with the data
// bit, shifts left, and XORs in the generator polynomial when that XOR was one. The generated
// CRC is the inverted register sent MSb first; a checker that also consumes the CRC bits ends
// with the residual (§8.3.5.1 token: 01100B, §8.3.5.2 data: 1000000000001101B).
//
// Bits enter LSb first (§8.1, p.195). The USB-IF white paper crcdes.pdf (pp.3-4) gives the same
// algorithm as Perl, and its worked examples (pp.5-6) are the unit-test vectors.
//
// CRC5 runs the §8.3.5 register literally: only 11 or 16 bits are ever processed.
//
// CRC16 runs over up to 1024 data bytes, so it uses a byte-wise table of the bit-reversed
// register. Reversing the register (bit k <-> bit 15-k) turns "test x^15, shift left, XOR
// 8005h" into "test bit 0, shift right, XOR reverse(8005h) = A001h". The inverted register
// sent x^15 first then appears in bus order directly, and the residual becomes
// reverse(800Dh) = B001h. A static_assert below checks this form against the literal one.

namespace iris::usb
{

namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr uint8_t k_crc5_seed = 0x1FU;
constexpr uint8_t k_crc5_high_bit = 0x10U;
constexpr uint8_t k_crc5_checked_bits = 16U; // 11-bit field + 5-bit CRC.
constexpr uint16_t k_crc16_seed = 0xFFFFU;
constexpr uint16_t k_crc16_high_bit = 0x8000U;
constexpr uint8_t k_bits_per_byte = 8U;
constexpr size_t k_crc16_bytes = 2U;

/// Reverse the low @p width bits of @p value.
constexpr uint32_t reverse_bits(const uint32_t value, const uint8_t width) noexcept
{
    uint32_t reversed = 0U;
    for (uint8_t i = 0U; i < width; ++i)
    {
        reversed |= ((value >> i) & 1U) << (width - 1U - i);
    }
    return reversed;
}

constexpr uint16_t k_crc16_reflected_polynomial =
    static_cast<uint16_t>(reverse_bits(k_crc16_polynomial, 16U));
constexpr uint16_t k_crc16_reflected_residual =
    static_cast<uint16_t>(reverse_bits(k_crc16_residual, 16U));

static_assert(k_crc16_reflected_polynomial == 0xA001U);
static_assert(k_crc16_reflected_residual == 0xB001U);

/// One §8.3.5 step of the CRC5 register for one bus bit. Branch-free: the polynomial is
/// masked in when (high bit XOR data bit) is one.
constexpr uint8_t crc5_step(const uint8_t reg, const uint32_t bit) noexcept
{
    const uint32_t feedback = (((reg & k_crc5_high_bit) != 0U ? 1U : 0U) ^ (bit & 1U));
    const auto shifted = static_cast<uint8_t>((reg << 1U) & k_crc5_mask);
    return static_cast<uint8_t>(shifted ^ (k_crc5_polynomial & (0U - feedback)));
}

/// Run the CRC5 register over the low @p bit_count bits of @p bits, LSb first.
constexpr uint8_t crc5_register(const uint16_t bits, const uint8_t bit_count) noexcept
{
    uint8_t reg = k_crc5_seed;
    for (uint8_t i = 0U; i < bit_count; ++i)
    {
        reg = crc5_step(reg, static_cast<uint32_t>(bits >> i));
    }
    return reg;
}

/// One literal §8.3.5 step of the CRC16 register, used only to validate the table form.
constexpr uint16_t crc16_literal_step(const uint16_t reg, const uint32_t bit) noexcept
{
    const uint32_t feedback = (((reg & k_crc16_high_bit) != 0U ? 1U : 0U) ^ (bit & 1U));
    const auto shifted = static_cast<uint16_t>(reg << 1U);
    return static_cast<uint16_t>(shifted ^ (k_crc16_polynomial & (0U - feedback)));
}

/// Literal §8.3.5 CRC16 register over a whole byte array (compile-time cross-check only).
template <size_t N>
constexpr uint16_t crc16_literal_register(const std::array<uint8_t, N>& data) noexcept
{
    uint16_t reg = k_crc16_seed;
    for (const uint8_t byte : data)
    {
        for (uint8_t i = 0U; i < k_bits_per_byte; ++i)
        {
            reg = crc16_literal_step(reg, static_cast<uint32_t>(byte >> i));
        }
    }
    return reg;
}

constexpr std::array<uint16_t, 256> make_crc16_table() noexcept
{
    std::array<uint16_t, 256> table{};
    for (uint32_t index = 0U; index < table.size(); ++index)
    {
        uint32_t reg = index;
        for (uint8_t i = 0U; i < k_bits_per_byte; ++i)
        {
            reg = (reg >> 1U) ^ (k_crc16_reflected_polynomial & (0U - (reg & 1U)));
        }
        table[index] = static_cast<uint16_t>(reg);
    }
    return table;
}

constexpr std::array<uint16_t, 256> k_crc16_table = make_crc16_table();

/// Bit-reversed CRC16 register after consuming @p data, LSb of each byte first.
constexpr uint16_t crc16_reflected_register(const std::span<const uint8_t> data) noexcept
{
    uint16_t reg = k_crc16_seed;
    for (const uint8_t byte : data)
    {
        reg = static_cast<uint16_t>((reg >> k_bits_per_byte) ^
                                    k_crc16_table[static_cast<uint8_t>(reg ^ byte)]);
    }
    return reg;
}

// The table form must agree with the literal register on crcdes.pdf p.6 "data1 23 45 67 89".
constexpr std::array<uint8_t, 4> k_crosscheck_data{0x23U, 0x45U, 0x67U, 0x89U};
static_assert(crc16_reflected_register(k_crosscheck_data) ==
              reverse_bits(crc16_literal_register(k_crosscheck_data), 16U));

} // namespace

// ── crc5 ─────────────────────────────────────────────────────

uint8_t crc5(const uint16_t field) noexcept
{
    const uint8_t reg =
        crc5_register(static_cast<uint16_t>(field & k_token_field_mask), k_token_field_bits);
    // §8.3.5: the inverted register is sent MSb first, i.e. x^4 becomes bus bit 0.
    return static_cast<uint8_t>(reverse_bits(static_cast<uint8_t>(~reg) & k_crc5_mask, 5U));
}

bool check_crc5(const uint16_t field_with_crc) noexcept
{
    return crc5_register(field_with_crc, k_crc5_checked_bits) == k_crc5_residual;
}

// ── crc16 ────────────────────────────────────────────────────

uint16_t crc16(const std::span<const uint8_t> data) noexcept
{
    return static_cast<uint16_t>(~crc16_reflected_register(data));
}

bool check_crc16(const std::span<const uint8_t> data_with_crc) noexcept
{
    if (data_with_crc.size() < k_crc16_bytes)
    {
        return false;
    }
    return crc16_reflected_register(data_with_crc) == k_crc16_reflected_residual;
}

} // namespace iris::usb
