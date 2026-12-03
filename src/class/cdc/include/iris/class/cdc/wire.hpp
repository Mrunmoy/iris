// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file wire.hpp
/// @brief Sticky-error little-endian field codecs and IEEE 802.3 CRC-32 shared by CDC codecs.
/// @note Every store/load is bounds-checked; the first failure latches and later operations are
///       skipped, so a codec reports one error without silencing any intermediate result.

#pragma once

#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

// ── field writer ─────────────────────────────────────────────

/// @brief Little-endian field writer that latches the first bounds error.
class wire_writer
{
public:
    /// @brief Bind the writer to a caller-owned destination.
    /// @param out Destination bytes.
    explicit constexpr wire_writer(const std::span<uint8_t> out) noexcept
        : m_out(out)
    {
    }

    /// @brief Store one byte at @p offset.
    /// @param offset Byte offset within the destination.
    /// @param value Byte to store.
    constexpr void u8(const size_t offset, const uint8_t value) noexcept
    {
        if (m_err != core::error::ok)
        {
            return;
        }
        if (offset >= m_out.size())
        {
            m_err = core::error::invalid_length;
            return;
        }
        m_out[offset] = value;
    }

    /// @brief Store a 16-bit little-endian value at @p offset.
    /// @param offset Byte offset within the destination.
    /// @param value Value to store.
    void le16(const size_t offset, const uint16_t value) noexcept
    {
        if (m_err == core::error::ok)
        {
            m_err = core::store_le16(m_out, offset, value);
        }
    }

    /// @brief Store a 32-bit little-endian value at @p offset.
    /// @param offset Byte offset within the destination.
    /// @param value Value to store.
    void le32(const size_t offset, const uint32_t value) noexcept
    {
        if (m_err == core::error::ok)
        {
            m_err = core::store_le32(m_out, offset, value);
        }
    }

    /// @brief Store a 32-bit big-endian value at @p offset.
    /// @param offset Byte offset within the destination.
    /// @param value Value to store.
    void be32(const size_t offset, const uint32_t value) noexcept
    {
        if (m_err == core::error::ok)
        {
            m_err = core::store_be32(m_out, offset, value);
        }
    }

    /// @brief First error encountered, or @ref core::error::ok.
    /// @return Latched status.
    [[nodiscard]] constexpr core::error status() const noexcept
    {
        return m_err;
    }

private:
    std::span<uint8_t> m_out;
    core::error m_err{core::error::ok};
};

// ── field reader ─────────────────────────────────────────────

/// @brief Little-endian field reader that latches the first bounds error and yields zero after.
class wire_reader
{
public:
    /// @brief Bind the reader to caller-owned source bytes.
    /// @param in Source bytes.
    explicit constexpr wire_reader(const std::span<const uint8_t> in) noexcept
        : m_in(in)
    {
    }

    /// @brief Load one byte at @p offset.
    /// @param offset Byte offset within the source.
    /// @return Byte value, or zero once an error has latched.
    [[nodiscard]] constexpr uint8_t u8(const size_t offset) noexcept
    {
        if (m_err != core::error::ok)
        {
            return 0U;
        }
        if (offset >= m_in.size())
        {
            m_err = core::error::invalid_length;
            return 0U;
        }
        return m_in[offset];
    }

    /// @brief Load a 16-bit little-endian value at @p offset.
    /// @param offset Byte offset within the source.
    /// @return Value, or zero once an error has latched.
    [[nodiscard]] uint16_t le16(const size_t offset) noexcept
    {
        if (m_err != core::error::ok)
        {
            return 0U;
        }
        const auto v = core::load_le16(m_in, offset);
        if (!v.has_value())
        {
            m_err = v.err();
            return 0U;
        }
        return v.value();
    }

    /// @brief Load a 32-bit little-endian value at @p offset.
    /// @param offset Byte offset within the source.
    /// @return Value, or zero once an error has latched.
    [[nodiscard]] uint32_t le32(const size_t offset) noexcept
    {
        if (m_err != core::error::ok)
        {
            return 0U;
        }
        const auto v = core::load_le32(m_in, offset);
        if (!v.has_value())
        {
            m_err = v.err();
            return 0U;
        }
        return v.value();
    }

    /// @brief Load a 32-bit big-endian value at @p offset.
    /// @param offset Byte offset within the source.
    /// @return Value, or zero once an error has latched.
    [[nodiscard]] uint32_t be32(const size_t offset) noexcept
    {
        if (m_err != core::error::ok)
        {
            return 0U;
        }
        const auto v = core::load_be32(m_in, offset);
        if (!v.has_value())
        {
            m_err = v.err();
            return 0U;
        }
        return v.value();
    }

    /// @brief First error encountered, or @ref core::error::ok.
    /// @return Latched status.
    [[nodiscard]] constexpr core::error status() const noexcept
    {
        return m_err;
    }

private:
    std::span<const uint8_t> m_in;
    core::error m_err{core::error::ok};
};

// ── crc-32 ───────────────────────────────────────────────────

namespace detail
{

/// @brief Reflected IEEE 802.3 CRC-32 table (polynomial 0xEDB88320), built at compile time.
inline constexpr std::array<uint32_t, 256U> k_crc32_table = []() consteval
{
    std::array<uint32_t, 256U> table{};
    for (uint32_t i = 0U; i < 256U; ++i)
    {
        uint32_t c = i;
        for (uint32_t bit = 0U; bit < 8U; ++bit)
        {
            const uint32_t mask = 0U - (c & 1U);
            c = (c >> 1U) ^ (0xEDB88320U & mask);
        }
        table[i] = c;
    }
    return table;
}();

} // namespace detail

/// @brief IEEE 802.3 frame check sequence over @p bytes.
/// @param bytes Frame bytes (destination address through end of data/padding).
/// @return CRC-32 value; transmitted least-significant byte first (store with @ref
///         wire_writer::le32).
[[nodiscard]] constexpr uint32_t crc32_ieee(const std::span<const uint8_t> bytes) noexcept
{
    uint32_t crc = 0xFFFFFFFFU;
    for (const uint8_t b : bytes)
    {
        crc = detail::k_crc32_table[(crc ^ b) & 0xFFU] ^ (crc >> 8U);
    }
    return ~crc;
}

static_assert(crc32_ieee(std::span<const uint8_t>{}) == 0U);

} // namespace iris::cdc
