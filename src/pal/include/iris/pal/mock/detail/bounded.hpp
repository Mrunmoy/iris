// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bounded.hpp
/// @brief Fixed-capacity FIFO and call log shared by the PAL test doubles.
/// @note Test-support building blocks; library code uses the iris::core containers.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>

namespace iris::pal::mock::detail
{

/// @brief Bounded first-in first-out queue with no heap allocation.
/// @tparam T Element type; must be default constructible and copyable.
/// @tparam Capacity Maximum number of queued elements.
template <typename T, size_t Capacity>
class fixed_queue
{
public:
    static_assert(Capacity > 0U, "fixed_queue needs at least one slot");

    // ── capacity ─────────────────────────────────────────────

    /// @brief Return the maximum number of elements.
    [[nodiscard]] static constexpr size_t capacity() noexcept
    {
        return Capacity;
    }

    /// @brief Return the number of queued elements.
    [[nodiscard]] constexpr size_t size() const noexcept
    {
        return m_size;
    }

    /// @brief Return the number of elements that can still be pushed.
    [[nodiscard]] constexpr size_t free_space() const noexcept
    {
        return Capacity - m_size;
    }

    /// @brief Return true when nothing is queued.
    [[nodiscard]] constexpr bool empty() const noexcept
    {
        return m_size == 0U;
    }

    /// @brief Return true when no further element fits.
    [[nodiscard]] constexpr bool full() const noexcept
    {
        return m_size == Capacity;
    }

    // ── modifiers ────────────────────────────────────────────

    /// @brief Append @p value at the tail.
    /// @param value Element to copy in.
    /// @return true on success, false (queue unchanged) when full.
    [[nodiscard]] constexpr bool push(const T& value) noexcept
    {
        if (full())
        {
            return false;
        }
        m_items[(m_head + m_size) % Capacity] = value;
        ++m_size;
        return true;
    }

    /// @brief Remove the head element.
    /// @param[out] value Receives the head element; untouched when empty.
    /// @return true if an element was removed.
    [[nodiscard]] constexpr bool pop(T& value) noexcept
    {
        if (empty())
        {
            return false;
        }
        value = m_items[m_head];
        m_head = (m_head + 1U) % Capacity;
        --m_size;
        return true;
    }

    /// @brief Read the element @p index positions behind the head (precondition: index < size).
    /// @param index Zero-based offset from the head.
    /// @return Reference to the element.
    [[nodiscard]] constexpr const T& peek(const size_t index) const noexcept
    {
        return m_items[(m_head + index) % Capacity];
    }

    /// @brief Remove every element.
    constexpr void clear() noexcept
    {
        m_head = 0U;
        m_size = 0U;
    }

private:
    std::array<T, Capacity> m_items{};
    size_t m_head{0U};
    size_t m_size{0U};
};

/// @brief Append-only record of calls made on a test double.
/// @tparam Entry Record type; must expose a public `method` member comparable with
///         `decltype(Entry::method)`.
/// @tparam Capacity Maximum number of retained records. Later records are counted, not kept.
template <typename Entry, size_t Capacity>
class call_log
{
public:
    /// @brief Type of the method discriminator stored in each entry.
    using method_type = decltype(Entry::method);

    static_assert(Capacity > 0U, "call_log needs at least one slot");

    // ── recording ────────────────────────────────────────────

    /// @brief Append @p entry, or count it as dropped when the log is full.
    /// @param entry Record to keep.
    constexpr void record(const Entry& entry) noexcept
    {
        if (m_size == Capacity)
        {
            ++m_dropped;
            return;
        }
        m_entries[m_size] = entry;
        ++m_size;
    }

    /// @brief Forget every record and reset the dropped counter.
    constexpr void clear() noexcept
    {
        m_size = 0U;
        m_dropped = 0U;
    }

    // ── inspection ───────────────────────────────────────────

    /// @brief Return the number of retained records.
    [[nodiscard]] constexpr size_t size() const noexcept
    {
        return m_size;
    }

    /// @brief Return the number of records discarded because the log was full.
    [[nodiscard]] constexpr size_t dropped() const noexcept
    {
        return m_dropped;
    }

    /// @brief Return a copy of record @p index.
    /// @param index Zero-based position in call order.
    /// @return The record, or @ref core::error::not_found when out of range.
    [[nodiscard]] core::result<Entry> at(const size_t index) const noexcept
    {
        if (index >= m_size)
        {
            return core::error::not_found;
        }
        return m_entries[index];
    }

    /// @brief Return a copy of the most recent retained record.
    /// @return The record, or @ref core::error::not_found when the log is empty.
    [[nodiscard]] core::result<Entry> last() const noexcept
    {
        if (m_size == 0U)
        {
            return core::error::not_found;
        }
        return m_entries[m_size - 1U];
    }

    /// @brief Count retained records whose method equals @p method.
    /// @param method Discriminator to match.
    /// @return Number of matching records.
    [[nodiscard]] constexpr size_t count_of(const method_type method) const noexcept
    {
        size_t count = 0U;
        for (size_t i = 0U; i < m_size; ++i)
        {
            count += (m_entries[i].method == method) ? 1U : 0U;
        }
        return count;
    }

private:
    std::array<Entry, Capacity> m_entries{};
    size_t m_size{0U};
    size_t m_dropped{0U};
};

} // namespace iris::pal::mock::detail
