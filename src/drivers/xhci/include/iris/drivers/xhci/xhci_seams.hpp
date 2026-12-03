// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file xhci_seams.hpp
/// @brief xHCI 1.2b forward-compat register / TRB type seams (NOT a host controller driver).
/// @note Spec: USB-HC-XHCI-1.2B (`625472_xHCI_Rev1_2b.pdf`) Tables 5-9, 5-18..5-20, 6-91.
///       Status: forward-compat only — no schedule, doorbell, or port bring-up.

#pragma once

#include <cstddef>
#include <cstdint>

namespace iris::drivers::xhci
{

// ── Capability registers (Table 5-9, printed p.347) ──────────

inline constexpr uint32_t k_cap_caplength = 0x00U;  ///< 1 byte.
inline constexpr uint32_t k_cap_hciversion = 0x02U; ///< 2 bytes BCD.
inline constexpr uint32_t k_cap_hcsparams1 = 0x04U;
inline constexpr uint32_t k_cap_hcsparams2 = 0x08U;
inline constexpr uint32_t k_cap_hcsparams3 = 0x0CU;
inline constexpr uint32_t k_cap_hccparams1 = 0x10U;
inline constexpr uint32_t k_cap_dboff = 0x14U;
inline constexpr uint32_t k_cap_rtsoff = 0x18U;
inline constexpr uint32_t k_cap_hccparams2 = 0x1CU;

// ── Operational registers (Table 5-18, printed pp.356–357) ───

inline constexpr uint32_t k_op_usbcmd = 0x00U;
inline constexpr uint32_t k_op_usbsts = 0x04U;
inline constexpr uint32_t k_op_pagesize = 0x08U;
inline constexpr uint32_t k_op_dnctrl = 0x14U;
inline constexpr uint32_t k_op_crcr = 0x18U;   ///< 64-bit.
inline constexpr uint32_t k_op_dcbaap = 0x30U; ///< 64-bit.
inline constexpr uint32_t k_op_config = 0x38U;
inline constexpr uint32_t k_op_portsc_base = 0x400U; ///< Port Register Set 1.

/// @brief Bytes between consecutive Port Register Sets (Table 5-19).
inline constexpr uint32_t k_op_port_register_set_stride = 0x10U;

// ── USBCMD bits (Table 5-20, printed p.358) ──────────────────

inline constexpr uint32_t k_usbcmd_run_stop = 1U << 0U;
inline constexpr uint32_t k_usbcmd_hcrst = 1U << 1U;
inline constexpr uint32_t k_usbcmd_inte = 1U << 2U;
inline constexpr uint32_t k_usbcmd_hsee = 1U << 3U;
inline constexpr uint32_t k_usbcmd_lhcrst = 1U << 7U;

// ── USBSTS bits (commonly paired with USBCMD; Table 5-21) ────

inline constexpr uint32_t k_usbsts_hch = 1U << 0U; ///< HCHalted.
inline constexpr uint32_t k_usbsts_hse = 1U << 2U;
inline constexpr uint32_t k_usbsts_eint = 1U << 3U;
inline constexpr uint32_t k_usbsts_pcd = 1U << 4U;
inline constexpr uint32_t k_usbsts_sss = 1U << 8U;
inline constexpr uint32_t k_usbsts_rss = 1U << 9U;
inline constexpr uint32_t k_usbsts_sre = 1U << 10U;
inline constexpr uint32_t k_usbsts_cnr = 1U << 11U;
inline constexpr uint32_t k_usbsts_hce = 1U << 12U;

// ── TRB Type IDs (Table 6-91, printed pp.469–471) ────────────

/// @brief Transfer ring block type identifiers.
enum class trb_type : uint8_t
{
    reserved = 0U,
    normal = 1U,
    setup_stage = 2U,
    data_stage = 3U,
    status_stage = 4U,
    isoch = 5U,
    link = 6U,
    event_data = 7U,
    no_op = 8U, ///< Transfer-ring No-Op.
    enable_slot_command = 9U,
    disable_slot_command = 10U,
    address_device_command = 11U,
    configure_endpoint_command = 12U,
    evaluate_context_command = 13U,
    reset_endpoint_command = 14U,
    stop_endpoint_command = 15U,
    set_tr_dequeue_pointer_command = 16U,
    reset_device_command = 17U,
    force_event_command = 18U,
    negotiate_bandwidth_command = 19U,
    set_latency_tolerance_value_command = 20U,
    get_port_bandwidth_command = 21U,
    force_header_command = 22U,
    no_op_command = 23U,
    get_extended_property_command = 24U,
    set_extended_property_command = 25U,
    // 26–31 reserved
    transfer_event = 32U,
    command_completion_event = 33U,
    port_status_change_event = 34U,
    bandwidth_request_event = 35U,
    doorbell_event = 36U,
    host_controller_event = 37U,
    device_notification_event = 38U,
    mfindex_wrap_event = 39U,
    // 40–47 reserved; 48–63 vendor defined
};

/// @brief TRB Type field occupies bits 15:10 of dword 3 (Figure 6-8 / §6.4.1).
inline constexpr uint32_t k_trb_type_shift = 10U;
inline constexpr uint32_t k_trb_type_mask = 0x3FU;

/// @brief Encode a TRB type into the control word.
/// @param type TRB type.
/// @return Shifted type bits.
[[nodiscard]] constexpr uint32_t pack_trb_type(const trb_type type) noexcept
{
    return (static_cast<uint32_t>(type) & k_trb_type_mask) << k_trb_type_shift;
}

/// @brief Decode the control word type field.
/// @param control_dword TRB control word.
/// @return Type identifier.
[[nodiscard]] constexpr trb_type unpack_trb_type(const uint32_t control_dword) noexcept
{
    return static_cast<trb_type>((control_dword >> k_trb_type_shift) & k_trb_type_mask);
}

/// @brief 16-byte TRB size (all xHCI TRBs).
inline constexpr size_t k_trb_size = 16U;

/// @brief Port register set base for 1-based port index.
/// @param port_index_1based One-based port number.
/// @return Register offset, or zero for invalid port zero; callers must reject the sentinel.
[[nodiscard]] constexpr uint32_t portsc_offset(const uint8_t port_index_1based) noexcept
{
    // Zero is an invalid port; return an explicit sentinel, never an underflowed offset.
    if (port_index_1based == 0U)
    {
        return 0U;
    }
    return k_op_portsc_base +
           (static_cast<uint32_t>(port_index_1based - 1U) * k_op_port_register_set_stride);
}

} // namespace iris::drivers::xhci
