// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fixed_vector.hpp
/// @brief Fixed-capacity, allocation-free contiguous vector.

#pragma once

#include "iris/core/error.hpp"

#include <cassert>
#include <cstddef>
#include <new>
#include <span>
#include <type_traits>
#include <utility>

namespace iris::core
{

/// @brief Bounded contiguous sequence backed by static inline storage.
/// @tparam T Element type.
/// @tparam Capacity Maximum number of elements.
/// @note Single-context use; callers must serialize concurrent access.
template <typename T, size_t Capacity>
class fixed_vector
{
public:
    /// @brief Public type alias for value_type.
    using value_type = T;

    static_assert(Capacity > 0U, "Capacity must be non-zero");

    /// @brief Compile-time k_capacity bound.
    static constexpr size_t k_capacity = Capacity;

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty fixed_vector.
    fixed_vector() noexcept = default;

    /// @brief Destroy all constructed elements in reverse order.
    ~fixed_vector() noexcept(std::is_nothrow_destructible_v<T>)
    {
        clear();
    }

    /// @brief Disabled to preserve object identity and ownership.
    fixed_vector(const fixed_vector&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    fixed_vector& operator=(const fixed_vector&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    fixed_vector(fixed_vector&&) = delete;
    /// @brief Disabled to preserve object identity and ownership.
    fixed_vector& operator=(fixed_vector&&) = delete;

    // ── observers ────────────────────────────────────────────

    /// @brief Number of live elements.
    /// @return Constructed element count.
    [[nodiscard]] size_t size() const noexcept
    {
        return m_size;
    }

    /// @brief Maximum element capacity.
    /// @return Compile-time element capacity.
    [[nodiscard]] static constexpr size_t capacity() noexcept
    {
        return k_capacity;
    }

    /// @brief Return true if empty.
    /// @return Whether no elements are constructed.
    [[nodiscard]] bool empty() const noexcept
    {
        return m_size == 0U;
    }

    /// @brief Return true if full.
    /// @return Whether every slot contains an element.
    [[nodiscard]] bool full() const noexcept
    {
        return m_size == k_capacity;
    }

    /// @brief Element access by index (precondition: @p idx < size()).
    /// @param idx Live element index.
    /// @return Reference valid until that element is removed.
    [[nodiscard]] T& operator[](const size_t idx) noexcept
    {
        assert(idx < m_size);
        return *elem_ptr(idx);
    }

    /// @brief Element access by index (precondition: @p idx < size()).
    /// @param idx Live element index.
    /// @return Reference valid until that element is removed.
    [[nodiscard]] const T& operator[](const size_t idx) const noexcept
    {
        assert(idx < m_size);
        return *elem_ptr(idx);
    }

    /// @brief Pointer to first element.
    /// @return First element pointer, or nullptr when empty.
    [[nodiscard]] T* data() noexcept
    {
        return m_size > 0U ? elem_ptr(0U) : nullptr;
    }

    /// @brief Const pointer to first element.
    /// @return First element pointer, or nullptr when empty.
    [[nodiscard]] const T* data() const noexcept
    {
        return m_size > 0U ? elem_ptr(0U) : nullptr;
    }

    /// @brief View of live elements.
    /// @return Non-owning span; removal invalidates affected elements.
    [[nodiscard]] std::span<T> span() noexcept
    {
        return {data(), m_size};
    }

    /// @brief Const view of live elements.
    /// @return Non-owning span; removal invalidates affected elements.
    [[nodiscard]] std::span<const T> span() const noexcept
    {
        return {data(), m_size};
    }

    /// @brief Iterator to beginning.
    /// @return First element pointer, or nullptr when empty.
    [[nodiscard]] T* begin() noexcept
    {
        return data();
    }

    /// @brief Iterator to end.
    /// @return Past-the-end pointer, or nullptr when empty.
    [[nodiscard]] T* end() noexcept
    {
        return data() != nullptr ? data() + m_size : nullptr;
    }

    /// @brief Const iterator to beginning.
    /// @return First element pointer, or nullptr when empty.
    [[nodiscard]] const T* begin() const noexcept
    {
        return data();
    }

    /// @brief Const iterator to end.
    /// @return Past-the-end pointer, or nullptr when empty.
    [[nodiscard]] const T* end() const noexcept
    {
        return data() != nullptr ? data() + m_size : nullptr;
    }

    // ── modifiers ────────────────────────────────────────────

    /// @brief Construct an element in place at the back.
    /// @tparam Args Constructor argument types.
    /// @param args Arguments forwarded only when a slot is available.
    /// @return @ref error::ok or @ref error::table_full if at capacity.
    template <typename... Args>
    [[nodiscard]] error
    emplace_back(Args&&... args) noexcept(std::is_nothrow_constructible_v<T, Args...>)
    {
        if (m_size == k_capacity)
        {
            return error::table_full;
        }
        ::new (raw_slot(m_size)) T(std::forward<Args>(args)...);
        ++m_size;
        return error::ok;
    }

    /// @brief Append an element by copy.
    /// @param value Element to copy.
    /// @return ok or table_full.
    [[nodiscard]] error push_back(const T& value) noexcept(std::is_nothrow_copy_constructible_v<T>)
    {
        return emplace_back(value);
    }

    /// @brief Append an element by move.
    /// @param value Element to move; untouched when full.
    /// @return ok or table_full.
    [[nodiscard]] error push_back(T&& value) noexcept(std::is_nothrow_move_constructible_v<T>)
    {
        return emplace_back(std::move(value));
    }

    /// @brief Remove the last element (precondition: not empty).
    void pop_back() noexcept(std::is_nothrow_destructible_v<T>)
    {
        assert(m_size > 0U);
        --m_size;
        elem_ptr(m_size)->~T();
    }

    /// @brief Remove element at @p idx in O(1) by moving the last element into its slot.
    /// @param idx Element index; references to the removed and last elements are invalidated.
    /// @return @ref error::ok or @ref error::invalid_argument if out of range.
    [[nodiscard]] error
    erase_swap(const size_t idx) noexcept(std::is_nothrow_move_assignable_v<T> &&
                                          std::is_nothrow_destructible_v<T>)
    {
        if (idx >= m_size)
        {
            return error::invalid_argument;
        }
        const size_t last = m_size - 1U;
        if (idx != last)
        {
            *elem_ptr(idx) = std::move(*elem_ptr(last));
        }
        elem_ptr(last)->~T();
        --m_size;
        return error::ok;
    }

    /// @brief Destroy all elements.
    void clear() noexcept(std::is_nothrow_destructible_v<T>)
    {
        while (m_size > 0U)
        {
            --m_size;
            elem_ptr(m_size)->~T();
        }
    }

private:
    void* raw_slot(const size_t idx) noexcept
    {
        return static_cast<void*>(m_storage + idx * sizeof(T));
    }

    T* elem_ptr(const size_t idx) noexcept
    {
        return std::launder(reinterpret_cast<T*>(m_storage + idx * sizeof(T)));
    }

    const T* elem_ptr(const size_t idx) const noexcept
    {
        return std::launder(reinterpret_cast<const T*>(m_storage + idx * sizeof(T)));
    }

    alignas(T) unsigned char m_storage[sizeof(T) * k_capacity]{};
    size_t m_size{0};
};

} // namespace iris::core
