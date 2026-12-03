// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file msc_test_support.hpp
/// @brief Host-only fakes shared by the MSC tests (RAM block store, endpoint recorder).

#pragma once

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace iris::msc::test
{

// ── block store ──────────────────────────────────────────────

/// @brief RAM-backed block store with fault injection.
class ram_store final : public block_store
{
public:
    /// @brief Construct a store; @p backed false models huge geometry with no memory.
    /// @param blocks Block count.
    /// @param block_size Block size in bytes.
    /// @param backed Allocate backing memory.
    explicit ram_store(const uint32_t blocks = 16U, const uint32_t block_size = 512U,
                       const bool backed = true)
        : m_blocks(blocks)
        , m_block_size(block_size)
    {
        if (backed)
        {
            data.assign(static_cast<size_t>(blocks) * block_size, 0U);
        }
    }

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return m_blocks;
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return m_block_size;
    }
    [[nodiscard]] bool medium_present() const noexcept override
    {
        return present;
    }
    [[nodiscard]] bool read_only() const noexcept override
    {
        return write_protected;
    }

    [[nodiscard]] core::error read_blocks(const uint32_t lba, const uint32_t count,
                                          const std::span<uint8_t> out) noexcept override
    {
        ++read_calls;
        if (read_error != core::error::ok)
        {
            return read_error;
        }
        const size_t offset = static_cast<size_t>(lba) * m_block_size;
        const size_t length = static_cast<size_t>(count) * m_block_size;
        if (offset + length > data.size() || out.size() != length)
        {
            return core::error::invalid_argument;
        }
        for (size_t i = 0U; i < length; ++i)
        {
            out[i] = data[offset + i];
        }
        return core::error::ok;
    }

    [[nodiscard]] core::error write_blocks(const uint32_t lba, const uint32_t count,
                                           const std::span<const uint8_t> in) noexcept override
    {
        ++write_calls;
        if (write_error != core::error::ok)
        {
            return write_error;
        }
        const size_t offset = static_cast<size_t>(lba) * m_block_size;
        const size_t length = static_cast<size_t>(count) * m_block_size;
        if (offset + length > data.size() || in.size() != length)
        {
            return core::error::invalid_argument;
        }
        for (size_t i = 0U; i < length; ++i)
        {
            data[offset + i] = in[i];
        }
        return core::error::ok;
    }

    [[nodiscard]] core::error flush() noexcept override
    {
        ++flush_calls;
        return flush_error;
    }

    [[nodiscard]] core::error set_prevent_removal(const bool prevent) noexcept override
    {
        ++prevent_calls;
        last_prevent = prevent;
        return core::error::ok;
    }

    [[nodiscard]] core::error start_stop(const bool start, const bool load_eject) noexcept override
    {
        ++start_stop_calls;
        last_start = start;
        last_load_eject = load_eject;
        return core::error::ok;
    }

    std::vector<uint8_t> data;
    bool present{true};
    bool write_protected{false};
    core::error read_error{core::error::ok};
    core::error write_error{core::error::ok};
    core::error flush_error{core::error::ok};
    int read_calls{0};
    int write_calls{0};
    int flush_calls{0};
    int prevent_calls{0};
    int start_stop_calls{0};
    bool last_prevent{false};
    bool last_start{false};
    bool last_load_eject{false};

private:
    uint32_t m_blocks;
    uint32_t m_block_size;
};

// ── endpoint recorder ────────────────────────────────────────

/// @brief Records halt requests; halts can be made to fail.
class fake_endpoints final : public bot_endpoint_control
{
public:
    [[nodiscard]] core::error halt_bulk_in() noexcept override
    {
        ++halt_in;
        return halt_in_result;
    }
    [[nodiscard]] core::error halt_bulk_out() noexcept override
    {
        ++halt_out;
        return halt_out_result;
    }
    [[nodiscard]] core::error clear_bulk_in() noexcept override
    {
        return core::error::ok;
    }
    [[nodiscard]] core::error clear_bulk_out() noexcept override
    {
        return core::error::ok;
    }

    int halt_in{0};
    int halt_out{0};
    core::error halt_in_result{core::error::ok};
    core::error halt_out_result{core::error::ok};
};

// ── CDB builders ─────────────────────────────────────────────

/// @brief Build a 6-byte CDB with byte 4 = @p allocation.
inline std::array<uint8_t, 6U> cdb6(const uint8_t opcode, const uint8_t allocation = 0U,
                                    const uint8_t byte2 = 0U)
{
    return std::array<uint8_t, 6U>{opcode, 0U, byte2, 0U, allocation, 0U};
}

/// @brief Build a 10-byte CDB with LBA in bytes 2..5 and a 16-bit length in bytes 7..8.
inline std::array<uint8_t, 10U> cdb10(const uint8_t opcode, const uint32_t lba,
                                      const uint16_t length, const uint8_t byte2 = 0U)
{
    std::array<uint8_t, 10U> cdb{};
    cdb[0] = opcode;
    if (byte2 != 0U)
    {
        cdb[2] = byte2;
    }
    else
    {
        cdb[2] = static_cast<uint8_t>((lba >> 24U) & 0xFFU);
        cdb[3] = static_cast<uint8_t>((lba >> 16U) & 0xFFU);
        cdb[4] = static_cast<uint8_t>((lba >> 8U) & 0xFFU);
        cdb[5] = static_cast<uint8_t>(lba & 0xFFU);
    }
    cdb[7] = static_cast<uint8_t>((length >> 8U) & 0xFFU);
    cdb[8] = static_cast<uint8_t>(length & 0xFFU);
    return cdb;
}

} // namespace iris::msc::test
