// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ehci_regs.hpp
/// @brief EHCI capability/operational register offsets and USBCMD bits.
/// @note Spec: EHCI 1.0 §2.3 (printed pp.18–32). ChipIdea CI13xxx is EHCI-compatible.

#pragma once

#include <cstdint>

namespace iris::drivers::chipidea
{

// Operational register offsets relative to the operational base (EHCI §2.3).
inline constexpr uint32_t k_usbcmd = 0x00U;
inline constexpr uint32_t k_usbsts = 0x04U;
inline constexpr uint32_t k_usbintr = 0x08U;
inline constexpr uint32_t k_frindex = 0x0CU;
inline constexpr uint32_t k_ctrldssegment = 0x10U;
inline constexpr uint32_t k_periodiclistbase = 0x14U;
inline constexpr uint32_t k_asynclistaddr = 0x18U;
inline constexpr uint32_t k_configflag = 0x40U;
inline constexpr uint32_t k_portsc = 0x44U; ///< PORTSC[0]; +4 per port.

// USBCMD bits (EHCI §2.3.1 / Table 2-9).
inline constexpr uint32_t k_usbcmd_run_stop = 1U << 0U;
inline constexpr uint32_t k_usbcmd_hcreset = 1U << 1U;
inline constexpr uint32_t k_usbcmd_periodic_enable = 1U << 4U;
inline constexpr uint32_t k_usbcmd_async_enable = 1U << 5U;
inline constexpr uint32_t k_usbcmd_doorbell = 1U << 6U; ///< Interrupt on Async Advance Doorbell.

// USBSTS bits (EHCI §2.3.2 / Table 2-10).
inline constexpr uint32_t k_usbsts_usbint = 1U << 0U;
inline constexpr uint32_t k_usbsts_usberrint = 1U << 1U;
inline constexpr uint32_t k_usbsts_pcd = 1U << 2U;
inline constexpr uint32_t k_usbsts_flr = 1U << 3U;
inline constexpr uint32_t k_usbsts_hse = 1U << 4U;
inline constexpr uint32_t k_usbsts_iaa = 1U << 5U;
inline constexpr uint32_t k_usbsts_hchalted = 1U << 12U;

// PORTSC bits (EHCI §2.3.9 / Table 2-16); port N at k_portsc + 4*(N-1).
inline constexpr uint32_t k_portsc_ccs = 1U << 0U;   ///< Current Connect Status.
inline constexpr uint32_t k_portsc_csc = 1U << 1U;   ///< Connect Status Change.
inline constexpr uint32_t k_portsc_pe = 1U << 2U;    ///< Port Enabled.
inline constexpr uint32_t k_portsc_pec = 1U << 3U;   ///< Port Enable/Disable Change.
inline constexpr uint32_t k_portsc_oca = 1U << 4U;   ///< Over-current Active.
inline constexpr uint32_t k_portsc_occ = 1U << 5U;   ///< Over-current Change.
inline constexpr uint32_t k_portsc_fpr = 1U << 6U;   ///< Force Port Resume.
inline constexpr uint32_t k_portsc_suspend = 1U << 7U;
inline constexpr uint32_t k_portsc_pr = 1U << 8U;    ///< Port Reset.
inline constexpr uint32_t k_portsc_pp = 1U << 12U;   ///< Port Power.
inline constexpr uint32_t k_portsc_owner = 1U << 13U;

} // namespace iris::drivers::chipidea
