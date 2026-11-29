// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file manual_clock.hpp
/// @brief Test clock whose time only moves when the test advances it.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/time.hpp"
#include "iris/pal/monotonic_clock.hpp"

#include <cstdint>
#include <limits>

namespace iris::pal::mock
{

/// @brief Deterministic @ref monotonic_clock for host tests.
/// @note Never goes backwards: advancing saturates at the maximum timestamp and
///       @ref set_us refuses earlier times.
class manual_clock final : public monotonic_clock
{
public:
    // ── construction ─────────────────────────────────────────

    /// @brief Start the clock at @p start_us.
    /// @param start_us Initial timestamp in microseconds.
    constexpr explicit manual_clock(const core::timestamp_us start_us = 0U) noexcept
        : m_now_us(start_us)
    {
    }

    // ── monotonic_clock ──────────────────────────────────────

    /// @brief Return the current simulated time.
    [[nodiscard]] core::timestamp_us now_us() const noexcept override
    {
        return m_now_us;
    }

    // ── control ──────────────────────────────────────────────

    /// @brief Move time forward by @p delta_us, saturating at the maximum timestamp.
    /// @param delta_us Microseconds to add.
    constexpr void advance_us(const core::duration_us delta_us) noexcept
    {
        const core::timestamp_us headroom = k_max_timestamp - m_now_us;
        m_now_us = delta_us > headroom ? k_max_timestamp : m_now_us + delta_us;
    }

    /// @brief Move time forward by @p delta_ms milliseconds, saturating.
    /// @param delta_ms Milliseconds to add.
    constexpr void advance_ms(const uint64_t delta_ms) noexcept
    {
        constexpr uint64_t k_max_ms = k_max_timestamp / 1000U;
        advance_us(delta_ms > k_max_ms ? k_max_timestamp : core::ms_to_us(delta_ms));
    }

    /// @brief Jump to an absolute time that is not earlier than now.
    /// @param now_us New timestamp.
    /// @return @ref core::error::ok, or @ref core::error::invalid_argument (time unchanged) if
    ///         @p now_us is in the past.
    [[nodiscard]] constexpr core::error set_us(const core::timestamp_us now_us) noexcept
    {
        if (now_us < m_now_us)
        {
            return core::error::invalid_argument;
        }
        m_now_us = now_us;
        return core::error::ok;
    }

private:
    static constexpr core::timestamp_us k_max_timestamp =
        std::numeric_limits<core::timestamp_us>::max();

    core::timestamp_us m_now_us;
};

} // namespace iris::pal::mock
