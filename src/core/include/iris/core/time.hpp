// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file time.hpp
/// @brief Monotonic time vocabulary types.
/// @note USB timing is specified down to the 125 us microframe (USB 2.0 §8.4.3.1), so the base
///       unit is the microsecond.

#pragma once

#include <cstdint>

namespace iris::core
{

/// @brief Monotonic timestamp in microseconds. Wraps after about 584,000 years.
using timestamp_us = uint64_t;

/// @brief Duration in microseconds.
using duration_us = uint64_t;

/// @brief Convert milliseconds to microseconds.
/// @param ms Duration in milliseconds.
/// @return Duration in microseconds.
[[nodiscard]] constexpr duration_us ms_to_us(const uint64_t ms) noexcept
{
    return ms * 1000U;
}

} // namespace iris::core
