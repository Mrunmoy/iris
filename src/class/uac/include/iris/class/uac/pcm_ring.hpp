// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file pcm_ring.hpp
/// @brief Caller-owned bounded byte FIFO for PCM streams.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uac
{
// ── bounded storage ──────────────────────────────────────────
/// @brief Non-owning, single-context PCM FIFO; overflow preserves the oldest bytes.
/// @note Storage must outlive the ring and must not alias transfer buffers.
class pcm_ring
{
public:
    /// @brief Bind caller storage, which may be empty for an unused stream.
    explicit pcm_ring(std::span<uint8_t> storage) noexcept
        : m_storage(storage)
    {
    }
    /// @brief Append as many bytes as fit; return accepted byte count.
    [[nodiscard]] size_t write(std::span<const uint8_t> bytes) noexcept
    {
        const size_t count = std::min(bytes.size(), m_storage.size() - m_size);
        for (size_t i = 0U; i < count; ++i)
        {
            m_storage[(m_head + m_size + i) % m_storage.size()] = bytes[i];
        }
        m_size += count;
        return count;
    }
    /// @brief Consume up to out.size() bytes; return copied byte count.
    [[nodiscard]] size_t read(std::span<uint8_t> out) noexcept
    {
        const size_t count = std::min(out.size(), m_size);
        for (size_t i = 0U; i < count; ++i)
        {
            out[i] = m_storage[m_head];
            m_head = (m_head + 1U) % m_storage.size();
        }
        m_size -= count;
        return count;
    }
    /// @brief Discard queued bytes.
    void clear() noexcept
    {
        m_head = 0U;
        m_size = 0U;
    }

private:
    std::span<uint8_t> m_storage;
    size_t m_head{0U};
    size_t m_size{0U};
};
} // namespace iris::uac
