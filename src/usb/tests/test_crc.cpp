// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/crc.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace
{

using iris::usb::check_crc16;
using iris::usb::check_crc5;
using iris::usb::crc16;
using iris::usb::crc5;
using iris::usb::token_field;

// Value convention used throughout (USB-2.0 §8.1, p.195: bits go on the bus LSb first): bit i of
// every field or CRC value is the i-th bit transmitted. crcdes.pdf prints NRZ streams left to
// right in transmission order, so its printed string "b0 b1 b2 ..." maps to sum(b_i << i).

/// @brief Convert a crcdes.pdf left-to-right bit string into a value (first character = bit 0).
template <size_t N>
constexpr uint32_t from_stream(const char (&bits)[N])
{
    uint32_t value = 0U;
    for (size_t i = 0U; i + 1U < N; ++i)
    {
        if (bits[i] == '1')
        {
            value |= (uint32_t{1U} << i);
        }
    }
    return value;
}

/// @brief Assemble the 16 bits that follow the PID of a token: field bits 0..10, CRC5 bits 11..15.
constexpr uint16_t token_with_crc(const uint16_t field, const uint8_t crc)
{
    return static_cast<uint16_t>(field | (crc << 11U));
}

// ── constants (USB-2.0 §8.3.5.1/§8.3.5.2, p.198) ────────────

TEST(usb_crc, spec_constants)
{
    // §8.3.5.1: G(X) = X^5 + X^2 + 1 -> 00101B; residual 01100B.
    EXPECT_EQ(iris::usb::k_crc5_polynomial, 0x05U);
    EXPECT_EQ(iris::usb::k_crc5_residual, 0x0CU);
    // §8.3.5.2: G(X) = X^16 + X^15 + X^2 + 1 -> 1000000000000101B; residual 1000000000001101B.
    EXPECT_EQ(iris::usb::k_crc16_polynomial, 0x8005U);
    EXPECT_EQ(iris::usb::k_crc16_residual, 0x800DU);
}

// ── token field packing ─────────────────────────────────────

// USB-2.0 §8.4.1 Figure 8-5 (p.199): ADDR (7 bits) is sent before ENDP (4 bits), each LSb first.
TEST(usb_crc, token_field_packs_address_then_endpoint)
{
    static_assert(token_field(0x15U, 0x0EU) == 0x0715U);
    EXPECT_EQ(token_field(0x7FU, 0x0FU), 0x07FFU);
    EXPECT_EQ(token_field(0x00U, 0x00U), 0x0000U);
    // Out-of-range bits are discarded rather than leaking into the neighbouring field.
    EXPECT_EQ(token_field(0xFFU, 0x00U), 0x007FU);
    EXPECT_EQ(token_field(0x00U, 0xF1U), 0x0080U);
}

TEST(usb_crc, token_field_matches_crcdes_streams)
{
    // crcdes.pdf p.5: "setup addr 15 endp e" is fed to crc5 as 10101000111.
    EXPECT_EQ(token_field(0x15U, 0x0EU), from_stream("10101000111"));
    // crcdes.pdf p.5: "out addr 3a endp a" -> 01011100101.
    EXPECT_EQ(token_field(0x3AU, 0x0AU), from_stream("01011100101"));
    // crcdes.pdf p.5: "in addr 70 endp 4" -> 00001110010.
    EXPECT_EQ(token_field(0x70U, 0x04U), from_stream("00001110010"));
}

// ── crc5 generation: worked examples in crcdes.pdf ─────────

TEST(usb_crc, crc5_sof_710_crcdes_page5)
{
    // crcdes.pdf p.5: SOF timestamp 710h, crc5 00001000111 -> 10100.
    EXPECT_EQ(from_stream("00001000111"), 0x710U);
    EXPECT_EQ(crc5(0x710U), from_stream("10100"));
}

TEST(usb_crc, crc5_setup_addr15_endp_e_crcdes_page5)
{
    EXPECT_EQ(crc5(token_field(0x15U, 0x0EU)), from_stream("10111"));
}

TEST(usb_crc, crc5_out_addr3a_endp_a_crcdes_page5)
{
    EXPECT_EQ(crc5(token_field(0x3AU, 0x0AU)), from_stream("11100"));
}

TEST(usb_crc, crc5_in_addr70_endp4_crcdes_page5)
{
    EXPECT_EQ(crc5(token_field(0x70U, 0x04U)), from_stream("01110"));
}

TEST(usb_crc, crc5_sof_001_crcdes_page5)
{
    // crcdes.pdf p.5: "sof timestamp 001", crc5 10000000000 -> 10111.
    EXPECT_EQ(from_stream("10000000000"), 0x001U);
    EXPECT_EQ(crc5(0x001U), from_stream("10111"));
}

TEST(usb_crc, crc5_matches_full_nrz_packet_crcdes_page5)
{
    // crcdes.pdf p.5 SETUP packet: 00000001 (SYNC) 10110100 (PID 0x2D LSb first)
    // 10101000111 (field) 10111 (CRC5). The 16 bits after the PID equal token_with_crc().
    const uint16_t field = token_field(0x15U, 0x0EU);
    EXPECT_EQ(token_with_crc(field, crc5(field)), from_stream("1010100011110111"));
}

TEST(usb_crc, crc5_ignores_bits_above_the_11_bit_field)
{
    EXPECT_EQ(crc5(0xF710U), crc5(0x0710U));
    EXPECT_LE(crc5(0x07FFU), 0x1FU);
}

TEST(usb_crc, crc5_all_zero_field_hand_derived)
{
    // No printed example. Derivation from the §8.3.5 algorithm (register x^4..x^0, seed 11111,
    // G = 00101): each 0 input bit XORs the high bit with 0, so the register feeds back whenever
    // its high bit is 1. Stepping 11 zero bits:
    //   11111 -> 11011 -> 10011 -> 00011 -> 00110 -> 01100 -> 11000 -> 10101 -> 01111 -> 11110
    //   -> 11001 -> 10111. Inverted: 01000, sent MSb (x^4) first, so the stream is 0,1,0,0,0.
    EXPECT_EQ(crc5(0x000U), from_stream("01000"));
}

// ── crc5 checking against the residual ──────────────────────

TEST(usb_crc, check_crc5_accepts_every_crcdes_token)
{
    EXPECT_TRUE(check_crc5(from_stream("0000100011110100"))); // SOF 710h
    EXPECT_TRUE(check_crc5(from_stream("1010100011110111"))); // SETUP addr 15 endp e
    EXPECT_TRUE(check_crc5(from_stream("0101110010111100"))); // OUT addr 3a endp a
    EXPECT_TRUE(check_crc5(from_stream("0000111001001110"))); // IN addr 70 endp 4
    EXPECT_TRUE(check_crc5(from_stream("1000000000010111"))); // SOF 001
}

TEST(usb_crc, check_crc5_round_trips_every_11_bit_field)
{
    for (uint32_t field = 0U; field <= 0x7FFU; ++field)
    {
        const auto f = static_cast<uint16_t>(field);
        ASSERT_TRUE(check_crc5(token_with_crc(f, crc5(f)))) << field;
    }
}

TEST(usb_crc, check_crc5_detects_every_single_bit_error)
{
    // §8.3.5: token CRCs give 100% coverage of single- and double-bit errors.
    const uint16_t field = token_field(0x3AU, 0x0AU);
    const uint16_t good = token_with_crc(field, crc5(field));
    for (uint32_t a = 0U; a < 16U; ++a)
    {
        EXPECT_FALSE(check_crc5(static_cast<uint16_t>(good ^ (1U << a)))) << a;
        for (uint32_t b = a + 1U; b < 16U; ++b)
        {
            EXPECT_FALSE(check_crc5(static_cast<uint16_t>(good ^ (1U << a) ^ (1U << b))))
                << a << "," << b;
        }
    }
}

// ── crc16 generation: worked examples in crcdes.pdf ────────

TEST(usb_crc, crc16_data0_00_01_02_03_crcdes_page6)
{
    // crcdes.pdf p.6: data0 00 01 02 03 -> 1111011101011110.
    constexpr std::array<uint8_t, 4> data{0x00U, 0x01U, 0x02U, 0x03U};
    EXPECT_EQ(crc16(data), from_stream("1111011101011110"));
    EXPECT_EQ(crc16(data), 0x7AEFU);
}

TEST(usb_crc, crc16_data1_23_45_67_89_crcdes_page6)
{
    // crcdes.pdf p.6: data1 23 45 67 89 -> 0111000000111000.
    constexpr std::array<uint8_t, 4> data{0x23U, 0x45U, 0x67U, 0x89U};
    EXPECT_EQ(crc16(data), from_stream("0111000000111000"));
    EXPECT_EQ(crc16(data), 0x1C0EU);
}

TEST(usb_crc, crc16_zero_length_packet_hand_derived)
{
    // No printed example. With no data bits the §8.3.5 register keeps its all-ones seed, so the
    // inverted remainder is all zeros: a zero-length data packet carries CRC16 0000h.
    EXPECT_EQ(crc16(std::span<const uint8_t>{}), 0x0000U);
}

TEST(usb_crc, crc16_single_zero_byte_hand_derived)
{
    // No printed example. Derivation from §8.3.5 (register x^15..x^0, seed FFFFh, G = 8005h),
    // eight 0 input bits; each step shifts left and XORs G when the old high bit was 1:
    //   1: FFFF<<1=FFFE, hi=1 -> FFFE^8005=7FFB    2: hi=0 -> FFF6
    //   3: hi=1 -> FFEC^8005=7FE9                  4: hi=0 -> FFD2
    //   5: hi=1 -> FFA4^8005=7FA1                  6: hi=0 -> FF42
    //   7: hi=1 -> FE84^8005=7E81                  8: hi=0 -> FD02
    // Inverted: 02FDh = 0000 0010 1111 1101 (x^15..x^0), sent x^15 first:
    // stream 0000001011111101 -> value 0xBF40.
    constexpr std::array<uint8_t, 1> data{0x00U};
    EXPECT_EQ(crc16(data), from_stream("0000001011111101"));
    EXPECT_EQ(crc16(data), 0xBF40U);
}

// ── crc16 checking against the residual ─────────────────────

TEST(usb_crc, check_crc16_accepts_crcdes_packets)
{
    // CRC bytes go on the wire after the data, low byte first (value bit 0 is sent first).
    constexpr std::array<uint8_t, 6> data0{0x00U, 0x01U, 0x02U, 0x03U, 0xEFU, 0x7AU};
    constexpr std::array<uint8_t, 6> data1{0x23U, 0x45U, 0x67U, 0x89U, 0x0EU, 0x1CU};
    EXPECT_TRUE(check_crc16(data0));
    EXPECT_TRUE(check_crc16(data1));
}

TEST(usb_crc, check_crc16_accepts_zero_length_packet)
{
    constexpr std::array<uint8_t, 2> zlp{0x00U, 0x00U};
    EXPECT_TRUE(check_crc16(zlp));
}

TEST(usb_crc, check_crc16_rejects_spans_shorter_than_the_crc)
{
    constexpr std::array<uint8_t, 1> one{0x00U};
    EXPECT_FALSE(check_crc16(std::span<const uint8_t>{}));
    EXPECT_FALSE(check_crc16(one));
}

TEST(usb_crc, check_crc16_detects_every_single_and_double_bit_error)
{
    std::array<uint8_t, 6> packet{0x23U, 0x45U, 0x67U, 0x89U, 0x0EU, 0x1CU};
    const size_t bits = packet.size() * 8U;
    for (size_t a = 0U; a < bits; ++a)
    {
        packet[a / 8U] = static_cast<uint8_t>(packet[a / 8U] ^ (1U << (a % 8U)));
        EXPECT_FALSE(check_crc16(packet)) << a;
        for (size_t b = a + 1U; b < bits; ++b)
        {
            packet[b / 8U] = static_cast<uint8_t>(packet[b / 8U] ^ (1U << (b % 8U)));
            EXPECT_FALSE(check_crc16(packet)) << a << "," << b;
            packet[b / 8U] = static_cast<uint8_t>(packet[b / 8U] ^ (1U << (b % 8U)));
        }
        packet[a / 8U] = static_cast<uint8_t>(packet[a / 8U] ^ (1U << (a % 8U)));
    }
    EXPECT_TRUE(check_crc16(packet));
}

TEST(usb_crc, check_crc16_round_trips_max_full_speed_iso_payload)
{
    // 1023 bytes is the largest full-speed data payload (crcdes.pdf p.2).
    std::array<uint8_t, 1025> packet{};
    for (size_t i = 0U; i < 1023U; ++i)
    {
        packet[i] = static_cast<uint8_t>((i * 37U) ^ (i >> 3U));
    }
    const uint16_t crc = crc16(std::span<const uint8_t>{packet.data(), 1023U});
    packet[1023] = static_cast<uint8_t>(crc & 0xFFU);
    packet[1024] = static_cast<uint8_t>(crc >> 8U);
    EXPECT_TRUE(check_crc16(packet));
    packet[512] = static_cast<uint8_t>(packet[512] ^ 0x10U);
    EXPECT_FALSE(check_crc16(packet));
}

} // namespace
