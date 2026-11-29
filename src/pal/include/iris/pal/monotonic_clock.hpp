// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file monotonic_clock.hpp
/// @brief Platform abstraction for a monotonic microsecond clock.

#pragma once

#include "iris/core/time.hpp"

namespace iris::pal
{

/// @brief Monotonic time source injected into the USB stack.
/// @note Must never go backwards. Resolution of 1 ms is acceptable for device-only builds; host
///       schedulers require at least 125 us resolution.
class monotonic_clock
{
public:
    /// @brief Return the current monotonic timestamp in microseconds.
    [[nodiscard]] virtual core::timestamp_us now_us() const noexcept = 0;

protected:
    ~monotonic_clock() noexcept = default;
};

} // namespace iris::pal
