// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ch9.hpp
/// @brief Device-stack Chapter 9 helpers built on the canonical @ref iris::usb::ch9 vocabulary.
/// @note Module-private: not installed and not visible to dependents. Shared request,
///       descriptor, feature, and status codes come from `iris/usb/ch9.hpp`. Values that are
///       only meaningful inside the device stack (wIndex masks, device-descriptor offsets,
///       test-mode ranges) stay here. Spec: USB-2.0 (`usb_20.pdf`); page numbers are printed.

#pragma once

#include "iris/usb/ch9.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>

namespace iris::device::detail::ch9
{

// Bring the canonical vocabulary into this namespace so existing call sites keep compiling.
using usb::ch9::k_capability_usb20_extension;
using usb::ch9::k_configuration_remote_wakeup;
using usb::ch9::k_configuration_required;
using usb::ch9::k_configuration_self_powered;
using usb::ch9::k_descriptor_bos;
using usb::ch9::k_descriptor_configuration;
using usb::ch9::k_descriptor_debug;
using usb::ch9::k_descriptor_device;
using usb::ch9::k_descriptor_device_capability;
using usb::ch9::k_descriptor_device_qualifier;
using usb::ch9::k_descriptor_endpoint;
using usb::ch9::k_descriptor_interface;
using usb::ch9::k_descriptor_interface_association;
using usb::ch9::k_descriptor_interface_power;
using usb::ch9::k_descriptor_otg;
using usb::ch9::k_descriptor_other_speed_configuration;
using usb::ch9::k_descriptor_string;
using usb::ch9::k_feature_device_remote_wakeup;
using usb::ch9::k_feature_endpoint_halt;
using usb::ch9::k_feature_test_mode;
using usb::ch9::k_iad_device_class;
using usb::ch9::k_iad_device_protocol;
using usb::ch9::k_iad_device_sub_class;
using usb::ch9::k_request_clear_feature;
using usb::ch9::k_request_get_configuration;
using usb::ch9::k_request_get_descriptor;
using usb::ch9::k_request_get_interface;
using usb::ch9::k_request_get_status;
using usb::ch9::k_request_set_address;
using usb::ch9::k_request_set_configuration;
using usb::ch9::k_request_set_descriptor;
using usb::ch9::k_request_set_feature;
using usb::ch9::k_request_set_interface;
using usb::ch9::k_request_synch_frame;
using usb::ch9::k_status_device_remote_wakeup;
using usb::ch9::k_status_device_self_powered;
using usb::ch9::k_status_endpoint_halt;
using usb::ch9::k_status_interface;
using usb::ch9::k_test_force_enable;
using usb::ch9::k_test_j;
using usb::ch9::k_test_k;
using usb::ch9::k_test_otg_eh_06;
using usb::ch9::k_test_otg_eh_07;
using usb::ch9::k_test_packet;
using usb::ch9::k_test_se0_nak;

// ── bmRequestType (Table 9-2, p.248; Table 9-3, p.250) ──────

/// @brief bmRequestType D4..0: Device recipient (Table 9-2).
inline constexpr uint8_t k_recipient_device = 0x00U;
/// @brief Interface recipient.
inline constexpr uint8_t k_recipient_interface = 0x01U;
/// @brief Endpoint recipient.
inline constexpr uint8_t k_recipient_endpoint = 0x02U;

/// @brief bmRequestType bits that remain meaningful when wLength is zero (§9.3.1: the direction
///        bit is ignored without a Data stage).
inline constexpr uint8_t k_request_type_without_direction = 0x7FU;

// ── bRequest aliases matching the prior private names (Table 9-4, p.251) ─

/// @brief GET_STATUS.
inline constexpr uint8_t k_get_status = k_request_get_status;
/// @brief CLEAR_FEATURE.
inline constexpr uint8_t k_clear_feature = k_request_clear_feature;
/// @brief SET_FEATURE.
inline constexpr uint8_t k_set_feature = k_request_set_feature;
/// @brief SET_ADDRESS.
inline constexpr uint8_t k_set_address = k_request_set_address;
/// @brief GET_DESCRIPTOR.
inline constexpr uint8_t k_get_descriptor = k_request_get_descriptor;
/// @brief SET_DESCRIPTOR.
inline constexpr uint8_t k_set_descriptor = k_request_set_descriptor;
/// @brief GET_CONFIGURATION.
inline constexpr uint8_t k_get_configuration = k_request_get_configuration;
/// @brief SET_CONFIGURATION.
inline constexpr uint8_t k_set_configuration = k_request_set_configuration;
/// @brief GET_INTERFACE.
inline constexpr uint8_t k_get_interface = k_request_get_interface;
/// @brief SET_INTERFACE.
inline constexpr uint8_t k_set_interface = k_request_set_interface;
/// @brief SYNCH_FRAME.
inline constexpr uint8_t k_synch_frame = k_request_synch_frame;

// ── test mode selectors (Table 9-7, p.259) ──────────────────

/// @brief Test_J, the first standard selector.
inline constexpr uint8_t k_test_mode_first_standard = k_test_j;
/// @brief Test_Force_Enable, the last standard selector.
inline constexpr uint8_t k_test_mode_last_standard = k_test_force_enable;
/// @brief First selector reserved for vendor-specific test modes (C0H-FFH).
inline constexpr uint8_t k_test_mode_first_vendor = 0xC0U;

// ── status words (Figures 9-4 and 9-6, p.255-256) ───────────

/// @brief GET_STATUS(device) D0: Self Powered.
inline constexpr uint8_t k_status_self_powered = k_status_device_self_powered;
/// @brief GET_STATUS(device) D1: Remote Wakeup.
inline constexpr uint8_t k_status_remote_wakeup = k_status_device_remote_wakeup;
/// @brief GET_STATUS(endpoint) D0: Halt.
inline constexpr uint8_t k_status_halt = k_status_endpoint_halt;
/// @brief Length of every GET_STATUS reply (Table 9-3: wLength Two).
inline constexpr uint16_t k_status_length = 2U;

// ── wIndex layouts (Figures 9-2 and 9-3, p.249) ─────────────

/// @brief Bits that must be zero when wIndex names an endpoint (D15..8 and D6..4).
inline constexpr uint16_t k_endpoint_index_reserved = 0xFF70U;
/// @brief Bits that must be zero when wIndex names an interface (D15..8).
inline constexpr uint16_t k_interface_index_reserved = 0xFF00U;
/// @brief The low byte of wIndex: interface number or endpoint address.
inline constexpr uint16_t k_index_low_byte = 0x00FFU;

// ── device descriptor (Table 9-8, p.262-263) ────────────────

/// @brief Offset of bcdUSB.
inline constexpr size_t k_device_bcd_usb_offset = 2U;
/// @brief Offset of bMaxPacketSize0.
inline constexpr size_t k_device_max_packet_size0_offset = 7U;
/// @brief bcdUSB 2.00; lower versions must reject other_speed requests (§9.2.6.6, p.247).
inline constexpr uint16_t k_bcd_usb_2_0 = 0x0200U;

// ── addressing (§9.4.6, p.256) ──────────────────────────────

/// @brief Highest valid SET_ADDRESS value.
inline constexpr uint16_t k_max_address = usb::k_max_device_address;

} // namespace iris::device::detail::ch9
