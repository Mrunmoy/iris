// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bandwidth_scheduler.cpp
/// @brief Periodic bandwidth budget (USB-HOST-002).
/// @note Spec: USB-2.0 (`usb_20.pdf`) §5.10 (printed p.86) budget caps; §5.11.3 (printed
///       pp.63–64) transaction-time equations. Host_Delay and Hub_LS_Setup taken as 0 for
///       the portable estimate (spec allows coarser approximations).

#include "iris/host/bandwidth_scheduler.hpp"

namespace iris::host
{
namespace
{

[[nodiscard]] constexpr uint32_t bit_stuff_time(const uint16_t data_bc) noexcept
{
    // USB-2.0 §5.11.3: BitStuffTime = 1.1667 * 8 * Data_bc ≈ (7/6)*8*Data_bc.
    return (static_cast<uint32_t>(data_bc) * 8U * 7U) / 6U;
}

[[nodiscard]] constexpr uint32_t floor_term(const uint16_t data_bc) noexcept
{
    // Floor(3.167 + BitStuffTime(Data_bc)). Integer floor of 3 + BitStuffTime is sufficient
    // because BitStuffTime is integral in the 7/6 approximation and 0.167 < 1.
    return 3U + bit_stuff_time(data_bc);
}

} // namespace

uint32_t bandwidth_scheduler::estimate_ns(const bandwidth_claim& claim) noexcept
{
    if (claim.type != usb::transfer_type::interrupt &&
        claim.type != usb::transfer_type::isochronous)
    {
        return 0U;
    }
    if (claim.max_packet_size == 0U || claim.transactions_per_microframe == 0U ||
        claim.transactions_per_microframe > 3U)
    {
        return 0U;
    }

    const bool isoc = claim.type == usb::transfer_type::isochronous;
    const uint16_t data_bc = claim.max_packet_size;
    const uint32_t floor = floor_term(data_bc);
    uint32_t one_ns = 0U;

    switch (claim.bus_speed)
    {
        case usb::speed::high:
            // High-speed Input/Output equations are identical for IN vs OUT in §5.11.3.
            one_ns = isoc ? (38U * 8U * 2083U) / 1000U + (2083U * floor) / 1000U
                          : (55U * 8U * 2083U) / 1000U + (2083U * floor) / 1000U;
            break;
        case usb::speed::full:
            // Full-speed Output isoc uses 6265; Input isoc uses 7268. Interrupt uses 9107.
            // Without direction on the claim, use the larger isoc constant (conservative).
            one_ns = isoc ? (7268U + (8354U * floor) / 100U) : (9107U + (8354U * floor) / 100U);
            break;
        case usb::speed::low:
            // Low-speed Input (larger of IN/OUT constants) with Hub_LS_Setup = 0.
            one_ns = 64060U + (67667U * floor) / 100U;
            break;
    }

    return one_ns * claim.transactions_per_microframe;
}

core::error bandwidth_scheduler::reserve(const bandwidth_claim& claim) noexcept
{
    const uint32_t cost = estimate_ns(claim);
    if (cost == 0U)
    {
        return core::error::invalid_argument;
    }

    if (claim.bus_speed == usb::speed::high)
    {
        if (m_hs_reserved_ns > k_hs_periodic_limit_ns ||
            cost > k_hs_periodic_limit_ns - m_hs_reserved_ns)
        {
            return core::error::bandwidth_exceeded;
        }
        m_hs_reserved_ns += cost;
        return core::error::ok;
    }

    // Full- and low-speed share the 1 ms frame budget (90%).
    if (m_fs_reserved_ns > k_fs_periodic_limit_ns ||
        cost > k_fs_periodic_limit_ns - m_fs_reserved_ns)
    {
        return core::error::bandwidth_exceeded;
    }
    m_fs_reserved_ns += cost;
    return core::error::ok;
}

void bandwidth_scheduler::release(const bandwidth_claim& claim) noexcept
{
    const uint32_t cost = estimate_ns(claim);
    if (cost == 0U)
    {
        return;
    }
    if (claim.bus_speed == usb::speed::high)
    {
        m_hs_reserved_ns = cost >= m_hs_reserved_ns ? 0U : m_hs_reserved_ns - cost;
        return;
    }
    m_fs_reserved_ns = cost >= m_fs_reserved_ns ? 0U : m_fs_reserved_ns - cost;
}

void bandwidth_scheduler::reset() noexcept
{
    m_fs_reserved_ns = 0U;
    m_hs_reserved_ns = 0U;
}

} // namespace iris::host
