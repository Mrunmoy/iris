// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ch9.hpp
/// @brief USB Chapter 9 request, descriptor, feature, and status vocabulary.
/// @note Values verified against USB-2.0 (`usb_20.pdf`) Tables 9-4..9-7 and Figures 9-4..9-6,
///       InterfaceAssociationDescriptor_ecn.pdf, iadclasscode_r10.pdf, LPM ECN + errata, and
///       the TEST_MODE selector ECN. See docs/SPEC_MANIFEST.md.

#pragma once

#include <cstdint>

namespace iris::usb::ch9
{

// ── bRequest (USB-2.0 Table 9-4) ────────────────────────────

/// @brief GET_STATUS (Table 9-4).
inline constexpr uint8_t k_request_get_status = 0U;
/// @brief CLEAR_FEATURE (Table 9-4).
inline constexpr uint8_t k_request_clear_feature = 1U;
/// @brief SET_FEATURE (Table 9-4).
inline constexpr uint8_t k_request_set_feature = 3U;
/// @brief SET_ADDRESS (Table 9-4).
inline constexpr uint8_t k_request_set_address = 5U;
/// @brief GET_DESCRIPTOR (Table 9-4).
inline constexpr uint8_t k_request_get_descriptor = 6U;
/// @brief SET_DESCRIPTOR (Table 9-4).
inline constexpr uint8_t k_request_set_descriptor = 7U;
/// @brief GET_CONFIGURATION (Table 9-4).
inline constexpr uint8_t k_request_get_configuration = 8U;
/// @brief SET_CONFIGURATION (Table 9-4).
inline constexpr uint8_t k_request_set_configuration = 9U;
/// @brief GET_INTERFACE (Table 9-4).
inline constexpr uint8_t k_request_get_interface = 10U;
/// @brief SET_INTERFACE (Table 9-4).
inline constexpr uint8_t k_request_set_interface = 11U;
/// @brief SYNCH_FRAME (Table 9-4).
inline constexpr uint8_t k_request_synch_frame = 12U;

// ── descriptor types (USB-2.0 Table 9-5 + ECNs) ─────────────

/// @brief DEVICE descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_device = 1U;
/// @brief CONFIGURATION descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_configuration = 2U;
/// @brief STRING descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_string = 3U;
/// @brief INTERFACE descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_interface = 4U;
/// @brief ENDPOINT descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_endpoint = 5U;
/// @brief DEVICE_QUALIFIER descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_device_qualifier = 6U;
/// @brief OTHER_SPEED_CONFIGURATION descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_other_speed_configuration = 7U;
/// @brief INTERFACE_POWER descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_interface_power = 8U;
/// @brief OTG descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_otg = 9U;
/// @brief DEBUG descriptor type (Table 9-5).
inline constexpr uint8_t k_descriptor_debug = 10U;
/// @brief INTERFACE_ASSOCIATION descriptor type (IAD ECN Table 9-Z).
inline constexpr uint8_t k_descriptor_interface_association = 11U;
/// @brief BOS descriptor type (USB 3.x Table 9-6; LPM ECN delegates here).
inline constexpr uint8_t k_descriptor_bos = 15U;
/// @brief DEVICE_CAPABILITY descriptor type (USB 3.x Table 9-6).
inline constexpr uint8_t k_descriptor_device_capability = 16U;

// ── feature selectors (USB-2.0 Table 9-6) ───────────────────

/// @brief ENDPOINT_HALT feature selector (Table 9-6).
inline constexpr uint8_t k_feature_endpoint_halt = 0U;
/// @brief DEVICE_REMOTE_WAKEUP feature selector (Table 9-6).
inline constexpr uint8_t k_feature_device_remote_wakeup = 1U;
/// @brief TEST_MODE feature selector (Table 9-6).
inline constexpr uint8_t k_feature_test_mode = 2U;

// ── test selectors (USB-2.0 Table 9-7 + TEST_MODE ECN) ──────

/// @brief Test_J (Table 9-7).
inline constexpr uint8_t k_test_j = 1U;
/// @brief Test_K (Table 9-7).
inline constexpr uint8_t k_test_k = 2U;
/// @brief Test_SE0_NAK (Table 9-7).
inline constexpr uint8_t k_test_se0_nak = 3U;
/// @brief Test_Packet (Table 9-7).
inline constexpr uint8_t k_test_packet = 4U;
/// @brief Test_Force_Enable (Table 9-7; hub ports only).
inline constexpr uint8_t k_test_force_enable = 5U;
/// @brief OTG/EH test selector 06h (TEST_MODE ECN).
inline constexpr uint8_t k_test_otg_eh_06 = 6U;
/// @brief OTG/EH test selector 07h (TEST_MODE ECN).
inline constexpr uint8_t k_test_otg_eh_07 = 7U;

// ── capabilities and IAD class codes ───────────────────────

/// @brief USB 2.0 Extension capability type (LPM ECN Table 3-1).
inline constexpr uint8_t k_capability_usb20_extension = 2U;
/// @brief IAD Use Model device class (iadclasscode_r10.pdf Table 1-1).
inline constexpr uint8_t k_iad_device_class = 239U;
/// @brief IAD Use Model device subclass.
inline constexpr uint8_t k_iad_device_sub_class = 2U;
/// @brief IAD Use Model device protocol.
inline constexpr uint8_t k_iad_device_protocol = 1U;

// ── configuration attributes (USB-2.0 Table 9-10) ───────────

/// @brief bmAttributes D7 must be set (Table 9-10).
inline constexpr uint8_t k_configuration_required = 128U;
/// @brief bmAttributes D6: Self-powered.
inline constexpr uint8_t k_configuration_self_powered = 64U;
/// @brief bmAttributes D5: Remote Wakeup.
inline constexpr uint8_t k_configuration_remote_wakeup = 32U;

// ── status bits (USB-2.0 Figures 9-4..9-6) ──────────────────

/// @brief GET_STATUS(device) D0: Self Powered (Figure 9-4).
inline constexpr uint8_t k_status_device_self_powered = 1U;
/// @brief GET_STATUS(device) D1: Remote Wakeup (Figure 9-4).
inline constexpr uint8_t k_status_device_remote_wakeup = 2U;
/// @brief GET_STATUS(endpoint) D0: Halt (Figure 9-6).
inline constexpr uint8_t k_status_endpoint_halt = 1U;
/// @brief GET_STATUS(interface) returns zero (Figure 9-5).
inline constexpr uint8_t k_status_interface = 0U;

} // namespace iris::usb::ch9
