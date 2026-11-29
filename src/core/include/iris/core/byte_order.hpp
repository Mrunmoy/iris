// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file byte_order.hpp
/// @brief Bounds-checked little-endian and big-endian unsigned integer codecs.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::core
{

// ── little-endian load / store ─────────────────────────────

/// @brief Decode a 16-bit little-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint16_t> load_le16(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 2U)
    {
        return error::invalid_length;
    }
    uint16_t value = 0;
    for (size_t i = 0; i < 2U; ++i)
    {
        value =
            static_cast<uint16_t>(value | (static_cast<uint16_t>(bytes[offset + i]) << (i * 8U)));
    }
    return value;
}

/// @brief Encode a 16-bit little-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_le16(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint16_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 2U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 2U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8U));
    }
    return error::ok;
}

/// @brief Decode a 32-bit little-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint32_t> load_le32(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 4U)
    {
        return error::invalid_length;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < 4U; ++i)
    {
        value =
            static_cast<uint32_t>(value | (static_cast<uint32_t>(bytes[offset + i]) << (i * 8U)));
    }
    return value;
}

/// @brief Encode a 32-bit little-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_le32(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint32_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 4U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 4U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8U));
    }
    return error::ok;
}

/// @brief Decode a 64-bit little-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint64_t> load_le64(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 8U)
    {
        return error::invalid_length;
    }
    uint64_t value = 0;
    for (size_t i = 0; i < 8U; ++i)
    {
        value =
            static_cast<uint64_t>(value | (static_cast<uint64_t>(bytes[offset + i]) << (i * 8U)));
    }
    return value;
}

/// @brief Encode a 64-bit little-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_le64(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint64_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 8U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 8U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> (i * 8U));
    }
    return error::ok;
}

// ── big-endian load / store ─────────────────────────────

/// @brief Decode a 16-bit big-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint16_t> load_be16(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 2U)
    {
        return error::invalid_length;
    }
    uint16_t value = 0;
    for (size_t i = 0; i < 2U; ++i)
    {
        value = static_cast<uint16_t>(
            value | (static_cast<uint16_t>(bytes[offset + i]) << ((2U - 1U - i) * 8U)));
    }
    return value;
}

/// @brief Encode a 16-bit big-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_be16(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint16_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 2U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 2U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> ((2U - 1U - i) * 8U));
    }
    return error::ok;
}

/// @brief Decode a 32-bit big-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint32_t> load_be32(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 4U)
    {
        return error::invalid_length;
    }
    uint32_t value = 0;
    for (size_t i = 0; i < 4U; ++i)
    {
        value = static_cast<uint32_t>(
            value | (static_cast<uint32_t>(bytes[offset + i]) << ((4U - 1U - i) * 8U)));
    }
    return value;
}

/// @brief Encode a 32-bit big-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_be32(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint32_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 4U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 4U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> ((4U - 1U - i) * 8U));
    }
    return error::ok;
}

/// @brief Decode a 64-bit big-endian unsigned integer.
/// @param bytes Source bytes.
/// @param offset Starting byte offset.
/// @return Decoded value, or invalid_length if the entire field does not fit.
[[nodiscard]] inline result<uint64_t> load_be64(const std::span<const uint8_t> bytes,
                                                const size_t offset = 0U) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 8U)
    {
        return error::invalid_length;
    }
    uint64_t value = 0;
    for (size_t i = 0; i < 8U; ++i)
    {
        value = static_cast<uint64_t>(
            value | (static_cast<uint64_t>(bytes[offset + i]) << ((8U - 1U - i) * 8U)));
    }
    return value;
}

/// @brief Encode a 64-bit big-endian unsigned integer.
/// @param bytes Destination bytes.
/// @param offset Starting byte offset.
/// @param value Value to encode.
/// @return ok, or invalid_length without modifying bytes if the entire field does not fit.
[[nodiscard]] inline error store_be64(const std::span<uint8_t> bytes, const size_t offset,
                                      const uint64_t value) noexcept
{
    if (offset > bytes.size() || bytes.size() - offset < 8U)
    {
        return error::invalid_length;
    }
    for (size_t i = 0; i < 8U; ++i)
    {
        bytes[offset + i] = static_cast<uint8_t>(value >> ((8U - 1U - i) * 8U));
    }
    return error::ok;
}

} // namespace iris::core
