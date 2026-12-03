// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bandwidth_scheduler.cpp
/// @brief Periodic bandwidth budget (USB-HOST-002).
/// @note Spec: USB-2.0 (`usb_20.pdf`) §5.10 (printed p.86) budget caps; §5.11.3 (printed
///       pp.63–64) transaction-time equations. Host_Delay and Hub_LS_Setup are configurable.

#include "iris/host/bandwidth_scheduler.hpp"

namespace iris::host
{
// ── conservative bus-time accounting ──────────────────────────
uint32_t bandwidth_scheduler::estimate_ns(const bandwidth_claim& claim) noexcept
{
    const bool isoc = claim.type == usb::transfer_type::isochronous;
    if ((!isoc && claim.type != usb::transfer_type::interrupt) || claim.interval == 0U ||
        claim.max_packet_size == 0U)
    {
        return 0U;
    }
    const bool hs = claim.bus_speed == usb::speed::high;
    if ((hs && (claim.transactions_per_microframe < 1U || claim.transactions_per_microframe > 3U ||
                claim.max_packet_size > 1024U || claim.interval > 16U)) ||
        (!hs && claim.transactions_per_microframe != 1U) ||
        (claim.bus_speed == usb::speed::low && (isoc || claim.max_packet_size > 8U)) ||
        (claim.bus_speed == usb::speed::full &&
         (claim.max_packet_size > (isoc ? 1023U : 64U) || (isoc && claim.interval > 16U))))
    {
        return 0U;
    }
    // USB-2.0 §5.11.3: round each fractional term upward, including bit stuffing.
    const uint64_t bits = 4U + (static_cast<uint64_t>(claim.max_packet_size) * 56U + 5U) / 6U;
    uint64_t ns = 0U;
    switch (claim.bus_speed)
    {
        case usb::speed::high:
            ns = ((isoc ? 38U : 55U) * 8U * 2083U + 2083U * bits + 999U) / 1000U;
            break;
        case usb::speed::full: ns = (isoc ? 7268U : 9107U) + (8354U * bits + 99U) / 100U; break;
        case usb::speed::low:
            ns = 64060U + 2ULL * claim.hub_ls_setup_ns + (67667U * bits + 99U) / 100U;
            break;
        default: return 0U;
    }
    ns = (ns + claim.host_delay_ns) * claim.transactions_per_microframe;
    return ns > UINT32_MAX ? 0U : static_cast<uint32_t>(ns);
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
