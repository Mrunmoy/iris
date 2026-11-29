// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/error.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::usb::decode_setup;
using iris::usb::direction;
using iris::usb::encode_setup;
using iris::usb::recipient;
using iris::usb::request_direction;
using iris::usb::request_kind;
using iris::usb::request_recipient;
using iris::usb::request_type;
using iris::usb::setup_packet;

// ── bmRequestType helpers (USB-2.0 Table 9-2, p.248) ────────

TEST(usb_setup_packet, request_direction_reads_d7)
{
    static_assert(request_direction(0x00U) == direction::out);
    static_assert(request_direction(0x80U) == direction::in);
    EXPECT_EQ(request_direction(0x7FU), direction::out);
    EXPECT_EQ(request_direction(0xFFU), direction::in);
}

TEST(usb_setup_packet, request_kind_reads_d6_d5)
{
    using kind = request_type;
    static_assert(request_kind(0x00U) == kind::standard);
    EXPECT_EQ(request_kind(0x20U), kind::class_);
    EXPECT_EQ(request_kind(0x40U), kind::vendor);
    EXPECT_EQ(request_kind(0x60U), kind::reserved);
    // Other bits do not disturb the field.
    EXPECT_EQ(request_kind(0x9FU), kind::standard);
    EXPECT_EQ(request_kind(0xBFU), kind::class_);
    EXPECT_EQ(request_kind(0xC1U), kind::vendor);
}

TEST(usb_setup_packet, request_recipient_reads_d4_d0)
{
    static_assert(request_recipient(0x00U) == recipient::device);
    EXPECT_EQ(request_recipient(0x01U), recipient::interface);
    EXPECT_EQ(request_recipient(0x02U), recipient::endpoint);
    EXPECT_EQ(request_recipient(0x03U), recipient::other);
    EXPECT_EQ(request_recipient(0xE2U), recipient::endpoint);
}

TEST(usb_setup_packet, request_recipient_maps_4_to_31_to_reserved)
{
    // Table 9-2: D4...0 values 4...31 are reserved.
    for (uint8_t value = 4U; value <= 31U; ++value)
    {
        EXPECT_EQ(request_recipient(value), recipient::reserved) << +value;
        EXPECT_EQ(request_recipient(static_cast<uint8_t>(value | 0xE0U)), recipient::reserved)
            << +value;
    }
}

TEST(usb_setup_packet, helpers_accept_a_decoded_packet)
{
    // GET_DESCRIPTOR(Device) as issued by every host: bmRequestType 80h (Table 9-3).
    constexpr setup_packet get_descriptor{0x80U, 0x06U, 0x0100U, 0x0000U, 0x0040U};
    static_assert(request_direction(get_descriptor) == direction::in);
    static_assert(request_kind(get_descriptor) == request_type::standard);
    static_assert(request_recipient(get_descriptor) == recipient::device);

    constexpr setup_packet class_interface_out{0x21U, 0x09U, 0x0200U, 0x0001U, 0x0008U};
    EXPECT_EQ(request_direction(class_interface_out), direction::out);
    EXPECT_EQ(request_kind(class_interface_out), request_type::class_);
    EXPECT_EQ(request_recipient(class_interface_out), recipient::interface);
}

// ── decode ───────────────────────────────────────────────────

TEST(usb_setup_packet, decode_reads_little_endian_fields)
{
    // USB-2.0 §8.1 (p.195): multi-byte fields are little-endian. Offsets per Table 9-2.
    constexpr std::array<uint8_t, 8> wire{0xC1U, 0x5AU, 0x34U, 0x12U, 0x78U, 0x56U, 0xBCU, 0x9AU};
    const auto decoded = decode_setup(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().bm_request_type, 0xC1U);
    EXPECT_EQ(decoded.value().b_request, 0x5AU);
    EXPECT_EQ(decoded.value().w_value, 0x1234U);
    EXPECT_EQ(decoded.value().w_index, 0x5678U);
    EXPECT_EQ(decoded.value().w_length, 0x9ABCU);
}

TEST(usb_setup_packet, decode_get_descriptor_device)
{
    constexpr std::array<uint8_t, 8> wire{0x80U, 0x06U, 0x00U, 0x01U, 0x00U, 0x00U, 0x40U, 0x00U};
    const auto decoded = decode_setup(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value(), (setup_packet{0x80U, 0x06U, 0x0100U, 0x0000U, 0x0040U}));
}

TEST(usb_setup_packet, decode_keeps_reserved_values_for_the_caller_to_judge)
{
    // Reserved type and recipient are not a framing error; the Ch9 layer decides how to answer.
    constexpr std::array<uint8_t, 8> wire{0x7FU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU, 0xFFU};
    const auto decoded = decode_setup(wire);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value(), (setup_packet{0x7FU, 0xFFU, 0xFFFFU, 0xFFFFU, 0xFFFFU}));
}

TEST(usb_setup_packet, decode_rejects_wrong_lengths)
{
    // §9.3: every Setup packet has eight bytes.
    std::array<uint8_t, 16> buffer{};
    for (size_t length = 0U; length <= buffer.size(); ++length)
    {
        const auto decoded = decode_setup(std::span<const uint8_t>{buffer.data(), length});
        if (length == 8U)
        {
            EXPECT_TRUE(decoded.has_value());
        }
        else
        {
            ASSERT_FALSE(decoded.has_value()) << length;
            EXPECT_EQ(decoded.err(), error::invalid_length) << length;
        }
    }
}

// ── encode ───────────────────────────────────────────────────

TEST(usb_setup_packet, encode_writes_little_endian_fields)
{
    constexpr setup_packet packet{0x21U, 0x0AU, 0xBEEFU, 0x0102U, 0x8001U};
    std::array<uint8_t, 8> wire{};
    ASSERT_EQ(encode_setup(packet, wire), error::ok);
    constexpr std::array<uint8_t, 8> expected{0x21U, 0x0AU, 0xEFU, 0xBEU,
                                              0x02U, 0x01U, 0x01U, 0x80U};
    EXPECT_EQ(wire, expected);
}

TEST(usb_setup_packet, encode_into_larger_buffer_writes_only_eight_bytes)
{
    constexpr setup_packet packet{0x00U, 0x05U, 0x0007U, 0x0000U, 0x0000U};
    std::array<uint8_t, 10> wire{};
    wire.fill(0xAAU);
    ASSERT_EQ(encode_setup(packet, wire), error::ok);
    constexpr std::array<uint8_t, 10> expected{0x00U, 0x05U, 0x07U, 0x00U, 0x00U,
                                               0x00U, 0x00U, 0x00U, 0xAAU, 0xAAU};
    EXPECT_EQ(wire, expected);
}

TEST(usb_setup_packet, encode_rejects_short_buffer_without_writing)
{
    constexpr setup_packet packet{0x80U, 0x06U, 0x0100U, 0x0000U, 0x0012U};
    std::array<uint8_t, 7> wire{};
    wire.fill(0x55U);
    EXPECT_EQ(encode_setup(packet, wire), error::invalid_length);
    for (const uint8_t byte : wire)
    {
        EXPECT_EQ(byte, 0x55U);
    }
    EXPECT_EQ(encode_setup(packet, std::span<uint8_t>{}), error::invalid_length);
}

TEST(usb_setup_packet, encode_then_decode_round_trips)
{
    constexpr std::array<setup_packet, 4> packets{{
        {0x00U, 0x09U, 0x0001U, 0x0000U, 0x0000U},
        {0x82U, 0x00U, 0x0000U, 0x0081U, 0x0002U},
        {0xA1U, 0xFEU, 0x0000U, 0x0000U, 0x0001U},
        {0xFFU, 0xFFU, 0xFFFFU, 0xFFFFU, 0xFFFFU},
    }};
    for (const setup_packet& packet : packets)
    {
        std::array<uint8_t, 8> wire{};
        ASSERT_EQ(encode_setup(packet, wire), error::ok);
        const auto decoded = decode_setup(wire);
        ASSERT_TRUE(decoded.has_value());
        EXPECT_EQ(decoded.value(), packet);
    }
}

} // namespace
