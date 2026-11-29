// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/core/byte_order.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <limits>
#include <utility>

using namespace iris::core;

// USB-2.0 §8.1, printed p. 195 (PDF p. 223): multi-byte standard fields use little-endian order.
// USB-2.0 §2, printed p. 3 (PDF p. 31): big-endian places the most significant byte at the lower
// address.
// ── tests ───────────────────────────────────────────────────

TEST(core_byte_order, le16_values_and_all_short_buffers)
{
    constexpr uint16_t k_value = 0x1234U;
    const std::array<uint8_t, 4> expected{0xAA, 0x34, 0x12, 0xAA};
    std::array<uint8_t, 4> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_le16(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint16_t> value = load_le16(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 2; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_le16(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_le16(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_le16(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_le16(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint16_t> zero_offset = load_le16(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_le16({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_le16({}, 0, k_value), error::invalid_length);
    for (const uint16_t boundary : {uint16_t{0}, std::numeric_limits<uint16_t>::max()})
    {
        EXPECT_EQ(store_le16(bytes, 2, boundary), error::ok);
        result<uint16_t> round_trip = load_le16(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}
TEST(core_byte_order, le32_values_and_all_short_buffers)
{
    constexpr uint32_t k_value = 0x12345678U;
    const std::array<uint8_t, 6> expected{0xAA, 0x78, 0x56, 0x34, 0x12, 0xAA};
    std::array<uint8_t, 6> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_le32(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint32_t> value = load_le32(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 4; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_le32(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_le32(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_le32(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_le32(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint32_t> zero_offset = load_le32(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_le32({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_le32({}, 0, k_value), error::invalid_length);
    for (const uint32_t boundary : {uint32_t{0}, std::numeric_limits<uint32_t>::max()})
    {
        EXPECT_EQ(store_le32(bytes, 2, boundary), error::ok);
        result<uint32_t> round_trip = load_le32(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}
TEST(core_byte_order, le64_values_and_all_short_buffers)
{
    constexpr uint64_t k_value = 0x123456789ABCDEF0ULL;
    const std::array<uint8_t, 10> expected{0xAA, 0xf0, 0xde, 0xbc, 0x9a,
                                           0x78, 0x56, 0x34, 0x12, 0xAA};
    std::array<uint8_t, 10> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_le64(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint64_t> value = load_le64(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 8; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_le64(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_le64(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_le64(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_le64(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint64_t> zero_offset = load_le64(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_le64({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_le64({}, 0, k_value), error::invalid_length);
    for (const uint64_t boundary : {uint64_t{0}, std::numeric_limits<uint64_t>::max()})
    {
        EXPECT_EQ(store_le64(bytes, 2, boundary), error::ok);
        result<uint64_t> round_trip = load_le64(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}
TEST(core_byte_order, be16_values_and_all_short_buffers)
{
    constexpr uint16_t k_value = 0x1234U;
    const std::array<uint8_t, 4> expected{0xAA, 0x12, 0x34, 0xAA};
    std::array<uint8_t, 4> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_be16(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint16_t> value = load_be16(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 2; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_be16(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_be16(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_be16(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_be16(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint16_t> zero_offset = load_be16(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_be16({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_be16({}, 0, k_value), error::invalid_length);
    for (const uint16_t boundary : {uint16_t{0}, std::numeric_limits<uint16_t>::max()})
    {
        EXPECT_EQ(store_be16(bytes, 2, boundary), error::ok);
        result<uint16_t> round_trip = load_be16(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}
TEST(core_byte_order, be32_values_and_all_short_buffers)
{
    constexpr uint32_t k_value = 0x12345678U;
    const std::array<uint8_t, 6> expected{0xAA, 0x12, 0x34, 0x56, 0x78, 0xAA};
    std::array<uint8_t, 6> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_be32(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint32_t> value = load_be32(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 4; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_be32(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_be32(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_be32(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_be32(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint32_t> zero_offset = load_be32(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_be32({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_be32({}, 0, k_value), error::invalid_length);
    for (const uint32_t boundary : {uint32_t{0}, std::numeric_limits<uint32_t>::max()})
    {
        EXPECT_EQ(store_be32(bytes, 2, boundary), error::ok);
        result<uint32_t> round_trip = load_be32(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}
TEST(core_byte_order, be64_values_and_all_short_buffers)
{
    constexpr uint64_t k_value = 0x123456789ABCDEF0ULL;
    const std::array<uint8_t, 10> expected{0xAA, 0x12, 0x34, 0x56, 0x78,
                                           0x9a, 0xbc, 0xde, 0xf0, 0xAA};
    std::array<uint8_t, 10> bytes{};
    bytes.fill(0xAA);
    EXPECT_EQ(store_be64(bytes, 1, k_value), error::ok);
    EXPECT_EQ(bytes, expected);
    result<uint64_t> value = load_be64(expected, 1);
    ASSERT_TRUE(value);
    EXPECT_EQ(value.value(), k_value);
    for (size_t length = 0; length < 8; ++length)
    {
        for (size_t offset = 0; offset <= 2; ++offset)
        {
            std::span<uint8_t> short_buffer(bytes.data(), length + offset);
            EXPECT_EQ(load_be64(short_buffer, offset).err(), error::invalid_length);
            EXPECT_EQ(store_be64(short_buffer, offset, k_value), error::invalid_length);
            EXPECT_EQ(bytes, expected);
        }
    }
    for (const size_t offset : {bytes.size(), bytes.size() + 1, std::numeric_limits<size_t>::max()})
    {
        EXPECT_EQ(load_be64(bytes, offset).err(), error::invalid_length);
        EXPECT_EQ(store_be64(bytes, offset, k_value), error::invalid_length);
        EXPECT_EQ(bytes, expected);
    }
    result<uint64_t> zero_offset = load_be64(std::span<const uint8_t>(expected).subspan(1));
    ASSERT_TRUE(zero_offset);
    EXPECT_EQ(zero_offset.value(), k_value);
    EXPECT_EQ(load_be64({}, 0).err(), error::invalid_length);
    EXPECT_EQ(store_be64({}, 0, k_value), error::invalid_length);
    for (const uint64_t boundary : {uint64_t{0}, std::numeric_limits<uint64_t>::max()})
    {
        EXPECT_EQ(store_be64(bytes, 2, boundary), error::ok);
        result<uint64_t> round_trip = load_be64(bytes, 2);
        ASSERT_TRUE(round_trip);
        EXPECT_EQ(round_trip.value(), boundary);
    }
}

// USB-MSC-UFI-1.0 §4.7, table 25, p. 30: READ(10) LBA bytes 2..5 are MSB first.
TEST(core_byte_order, ufi_read10_lba_is_big_endian)
{
    std::array<uint8_t, 12> cdb{};
    EXPECT_EQ(store_be32(cdb, 2, 0x12345678U), error::ok);
    EXPECT_EQ(cdb[2], 0x12);
    EXPECT_EQ(cdb[5], 0x78);
}
