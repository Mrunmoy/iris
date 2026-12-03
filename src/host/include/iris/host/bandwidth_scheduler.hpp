// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bandwidth_scheduler.hpp
/// @brief Periodic bus bandwidth budget for host scheduling (USB 2.0 §5.10).

#pragma once

#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>

namespace iris::host
{

/// @brief One periodic reservation claim against a frame or microframe budget.
struct bandwidth_claim
{
    usb::speed bus_speed{usb::speed::full};                 ///< Schedule speed (root or TT domain).
    usb::transfer_type type{usb::transfer_type::interrupt}; ///< Interrupt or isochronous.
    uint16_t max_packet_size{0U};                           ///< wMaxPacketSize bits 10..0.
    uint8_t transactions_per_microframe{1U};                ///< 1..3 high-speed high-bandwidth.
    uint32_t host_delay_ns{0U};     ///< Controller-specific scheduling delay.
    uint32_t hub_ls_setup_ns{333U}; ///< Four FS bit times, USB-2.0 §5.11.3.
    uint8_t interval{1U};           ///< bInterval (frames FS/LS, 2^(bInterval-1) HS microframes).
};

/// @brief Tracks admitted periodic bandwidth; rejects claims that would exceed the budget.
/// @note USB-HOST-002 / USB-2.0 §5.10: FS periodic ≤ 90% of 1 ms frame; HS ≤ 80% of 125 µs
///       microframe. Intervals are validated, but every claim reserves its worst-case
///       cost in every frame/microframe. No phase spreading or average-cost admission is used.
///       Budget is expressed in nanoseconds of bus time per (micro)frame.
class bandwidth_scheduler
{
public:
    static constexpr uint32_t k_fs_frame_ns = 1'000'000U;        ///< 1 ms full-speed frame.
    static constexpr uint32_t k_hs_microframe_ns = 125'000U;     ///< 125 µs high-speed microframe.
    static constexpr uint32_t k_fs_periodic_limit_ns = 900'000U; ///< 90% of FS frame.
    static constexpr uint32_t k_hs_periodic_limit_ns = 100'000U; ///< 80% of HS microframe.

    // ── construction ─────────────────────────────────────────

    /// @brief Construct with empty FS and HS budgets.
    constexpr bandwidth_scheduler() noexcept = default;

    // ── reservation ──────────────────────────────────────────

    /// @brief Estimate bus time for a claim and admit it if the budget allows.
    /// @param claim Periodic endpoint parameters.
    /// @return @ref core::error::ok, @ref core::error::invalid_argument, or
    ///         @ref core::error::bandwidth_exceeded.
    [[nodiscard]] core::error reserve(const bandwidth_claim& claim) noexcept;

    /// @brief Release a previously admitted claim (best-effort; ignores unknown sizes).
    /// @param claim Same parameters passed to a successful @ref reserve.
    void release(const bandwidth_claim& claim) noexcept;

    /// @brief Clear every reservation.
    void reset() noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Nanoseconds of FS periodic time currently reserved.
    [[nodiscard]] constexpr uint32_t fs_reserved_ns() const noexcept
    {
        return m_fs_reserved_ns;
    }

    /// @brief Nanoseconds of HS periodic time currently reserved (worst microframe).
    [[nodiscard]] constexpr uint32_t hs_reserved_ns() const noexcept
    {
        return m_hs_reserved_ns;
    }

    /// @brief Estimate bit-stuffed bus time for a periodic packet (USB-2.0 §5.10.3 formulas).
    /// @param claim Endpoint parameters.
    /// @return Estimated nanoseconds, or 0 when the claim is invalid.
    [[nodiscard]] static uint32_t estimate_ns(const bandwidth_claim& claim) noexcept;

private:
    uint32_t m_fs_reserved_ns{0U};
    uint32_t m_hs_reserved_ns{0U};
};

} // namespace iris::host
