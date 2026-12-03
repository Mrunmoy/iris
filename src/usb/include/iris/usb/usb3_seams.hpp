// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file usb3_seams.hpp
/// @brief USB 3.2 forward-compat type and constant seams (NOT a SuperSpeed stack).
/// @note Spec: USB-3.2 Revision 1.1 (`USB 3.2 Revision 1.1.pdf`) §9.6 / Tables 9-6,
///       9-12..9-16, 9-28..9-29. Status: forward-compat only — no SS link, protocol,
///       or device-state machine.

#pragma once

#include <cstddef>
#include <cstdint>

namespace iris::usb::usb3
{

// ── Descriptor types (USB 3.2 Table 9-6, printed p.332 / file p.363) ──

/// @brief BOS descriptor type.
inline constexpr uint8_t k_descriptor_bos = 15U;
/// @brief DEVICE CAPABILITY descriptor type.
inline constexpr uint8_t k_descriptor_device_capability = 16U;
/// @brief SuperSpeed Endpoint Companion descriptor type.
inline constexpr uint8_t k_descriptor_ss_ep_companion = 48U;
/// @brief SuperSpeedPlus Isochronous Endpoint Companion descriptor type.
inline constexpr uint8_t k_descriptor_ssp_iso_ep_companion = 49U;

// ── BOS (USB 3.2 Table 9-12) ─────────────────────────────────

/// @brief BOS descriptor bLength.
inline constexpr uint8_t k_bos_size = 5U;

// ── Device Capability type codes (USB 3.2 Table 9-14) ────────

enum class device_capability_type : uint8_t
{
    wireless_usb = 0x01U,
    usb20_extension = 0x02U,
    superspeed_usb = 0x03U,
    container_id = 0x04U,
    platform = 0x05U,
    power_delivery = 0x06U,
    battery_info = 0x07U,
    pd_consumer_port = 0x08U,
    pd_provider_port = 0x09U,
    superspeed_plus = 0x0AU,
    precision_time_measurement = 0x0BU,
    wireless_usb_ext = 0x0CU,
    billboard = 0x0DU,
    authentication = 0x0EU,
    billboard_ex = 0x0FU,
    configuration_summary = 0x10U,
    fw_status = 0x11U,
};

// ── USB 2.0 Extension capability (Table 9-15) ────────────────

inline constexpr uint8_t k_usb20_extension_size = 7U;
inline constexpr uint32_t k_usb20_extension_lpm_bit = 1U << 1U;

// ── SuperSpeed Device Capability (Table 9-16) ────────────────

/// @brief SuperSpeed Device Capability descriptor bLength (hub example / Table 9-16).
inline constexpr uint8_t k_ss_device_capability_size = 10U;

/// @brief bmAttributes bit 1: LTM Capable.
inline constexpr uint8_t k_ss_ltm_capable_bit = 1U << 1U;

/// @brief wSpeedsSupported bit encodings (Table 9-16).
inline constexpr uint16_t k_ss_speed_low = 1U << 0U;
inline constexpr uint16_t k_ss_speed_full = 1U << 1U;
inline constexpr uint16_t k_ss_speed_high = 1U << 2U;
inline constexpr uint16_t k_ss_speed_gen1 = 1U << 3U;

/// @brief Host-order SuperSpeed Device Capability fields (layout seam only).
struct ss_device_capability
{
    uint8_t bm_attributes{0U};
    uint16_t w_speeds_supported{0U};
    uint8_t b_functionality_support{0U};
    uint8_t b_u1_dev_exit_lat{0U};
    uint16_t w_u2_dev_exit_lat{0U};

    [[nodiscard]] static constexpr size_t wire_size() noexcept
    {
        return k_ss_device_capability_size;
    }
};

// ── SuperSpeed Endpoint Companion (Table 9-28) ───────────────

/// @brief Companion descriptor size: bLength..wBytesPerInterval (6 bytes).
inline constexpr uint8_t k_ss_ep_companion_size = 6U;

struct ss_endpoint_companion
{
    uint8_t b_max_burst{0U};
    uint8_t bm_attributes{0U};
    uint16_t w_bytes_per_interval{0U};

    [[nodiscard]] static constexpr size_t wire_size() noexcept
    {
        return k_ss_ep_companion_size;
    }
};

// ── SuperSpeedPlus Isoch Endpoint Companion (Table 9-29) ─────

inline constexpr uint8_t k_ssp_iso_ep_companion_size = 8U;

struct ssp_isoc_endpoint_companion
{
    uint16_t w_reserved{0U};
    uint32_t dw_bytes_per_interval{0U};

    [[nodiscard]] static constexpr size_t wire_size() noexcept
    {
        return k_ssp_iso_ep_companion_size;
    }
};

// ── Forward-compat hooks (no-op placeholders) ────────────────

/// @brief Future hook: classify a DEVICE CAPABILITY bDevCapabilityType byte.
[[nodiscard]] constexpr bool is_known_capability(const uint8_t type) noexcept
{
    return type >= static_cast<uint8_t>(device_capability_type::wireless_usb) &&
           type <= static_cast<uint8_t>(device_capability_type::fw_status);
}

/// @brief Future hook: Enhanced SuperSpeed default control MPS exponent (09H → 512).
inline constexpr uint8_t k_ss_b_max_packet_size0 = 0x09U;

} // namespace iris::usb::usb3
