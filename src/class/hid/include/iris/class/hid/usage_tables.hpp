// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file usage_tables.hpp
/// @brief Normative HID Usage Table constants for the commonly used pages (USB-HID-004).
/// @note Spec: USB-HUT-1.7 §3 Table 3.1 (page IDs), §4 Table 4.1 (Generic Desktop),
///       §10 Table 10.1 (Keyboard/Keypad), §11 Table 11.1 (LED), §12 (Button),
///       §15 Table 15.1 (Consumer).

#pragma once

#include <cstdint>

namespace iris::hid::usage
{

// ── usage pages (HUT 1.7 Table 3.1) ─────────────────────────

/// @brief Usage Page identifiers (16-bit Usage Page field).
namespace page
{
inline constexpr uint16_t k_generic_desktop = 0x0001U; ///< Generic Desktop Page.
inline constexpr uint16_t k_simulation = 0x0002U;      ///< Simulation Controls Page.
inline constexpr uint16_t k_keyboard = 0x0007U;        ///< Keyboard/Keypad Page.
inline constexpr uint16_t k_led = 0x0008U;             ///< LED Page.
inline constexpr uint16_t k_button = 0x0009U;          ///< Button Page.
inline constexpr uint16_t k_consumer = 0x000CU;        ///< Consumer Page.
inline constexpr uint16_t k_digitizer = 0x000DU;       ///< Digitizers Page.
} // namespace page

// ── generic desktop page 0x01 (HUT 1.7 Table 4.1) ───────────

/// @brief Generic Desktop usages.
namespace generic_desktop
{
inline constexpr uint16_t k_undefined = 0x00U;      ///< Undefined.
inline constexpr uint16_t k_pointer = 0x01U;        ///< Pointer (CP).
inline constexpr uint16_t k_mouse = 0x02U;          ///< Mouse (CA).
inline constexpr uint16_t k_joystick = 0x04U;       ///< Joystick (CA).
inline constexpr uint16_t k_gamepad = 0x05U;        ///< Gamepad (CA).
inline constexpr uint16_t k_keyboard = 0x06U;       ///< Keyboard (CA).
inline constexpr uint16_t k_keypad = 0x07U;         ///< Keypad (CA).
inline constexpr uint16_t k_x = 0x30U;              ///< X (DV).
inline constexpr uint16_t k_y = 0x31U;              ///< Y (DV).
inline constexpr uint16_t k_z = 0x32U;              ///< Z (DV).
inline constexpr uint16_t k_wheel = 0x38U;          ///< Wheel (DV).
inline constexpr uint16_t k_system_control = 0x80U; ///< System Control (CA).
} // namespace generic_desktop

// ── keyboard/keypad page 0x07 (HUT 1.7 Table 10.1) ──────────

/// @brief Keyboard/Keypad usages (boot keyboard keycodes).
namespace keyboard
{
inline constexpr uint8_t k_no_event = 0x00U;        ///< Reserved (no event indicated).
inline constexpr uint8_t k_error_roll_over = 0x01U; ///< ErrorRollOver (phantom state).
inline constexpr uint8_t k_post_fail = 0x02U;       ///< POSTFail.
inline constexpr uint8_t k_error_undefined = 0x03U; ///< ErrorUndefined.
inline constexpr uint8_t k_a = 0x04U;               ///< a and A.
inline constexpr uint8_t k_z = 0x1DU;               ///< z and Z.
inline constexpr uint8_t k_1 = 0x1EU;               ///< 1 and !.
inline constexpr uint8_t k_0 = 0x27U;               ///< 0 and ).
inline constexpr uint8_t k_return = 0x28U;          ///< Return (ENTER).
inline constexpr uint8_t k_escape = 0x29U;          ///< ESCAPE.
inline constexpr uint8_t k_backspace = 0x2AU;       ///< DELETE (Backspace).
inline constexpr uint8_t k_tab = 0x2BU;             ///< Tab.
inline constexpr uint8_t k_spacebar = 0x2CU;        ///< Spacebar.
inline constexpr uint8_t k_caps_lock = 0x39U;       ///< Caps Lock.
inline constexpr uint8_t k_f1 = 0x3AU;              ///< F1.
inline constexpr uint8_t k_f12 = 0x45U;             ///< F12.
inline constexpr uint8_t k_scroll_lock = 0x47U;     ///< Scroll Lock.
inline constexpr uint8_t k_right_arrow = 0x4FU;     ///< RightArrow.
inline constexpr uint8_t k_left_arrow = 0x50U;      ///< LeftArrow.
inline constexpr uint8_t k_down_arrow = 0x51U;      ///< DownArrow.
inline constexpr uint8_t k_up_arrow = 0x52U;        ///< UpArrow.
inline constexpr uint8_t k_keypad_num_lock = 0x53U; ///< Keypad Num Lock and Clear.
inline constexpr uint8_t k_left_control = 0xE0U;    ///< LeftControl (modifier bit 0).
inline constexpr uint8_t k_left_shift = 0xE1U;      ///< LeftShift (modifier bit 1).
inline constexpr uint8_t k_left_alt = 0xE2U;        ///< LeftAlt (modifier bit 2).
inline constexpr uint8_t k_left_gui = 0xE3U;        ///< Left GUI (modifier bit 3).
inline constexpr uint8_t k_right_control = 0xE4U;   ///< RightControl (modifier bit 4).
inline constexpr uint8_t k_right_shift = 0xE5U;     ///< RightShift (modifier bit 5).
inline constexpr uint8_t k_right_alt = 0xE6U;       ///< RightAlt (modifier bit 6).
inline constexpr uint8_t k_right_gui = 0xE7U;       ///< Right GUI (modifier bit 7).
inline constexpr uint8_t k_modifier_first = 0xE0U;  ///< First modifier usage.
inline constexpr uint8_t k_modifier_last = 0xE7U;   ///< Last modifier usage.
} // namespace keyboard

// ── led page 0x08 (HUT 1.7 Table 11.1) ──────────────────────

/// @brief LED usages (boot keyboard Output report bits 0..4 map to 0x01..0x05).
namespace led
{
inline constexpr uint16_t k_num_lock = 0x01U;    ///< Num Lock.
inline constexpr uint16_t k_caps_lock = 0x02U;   ///< Caps Lock.
inline constexpr uint16_t k_scroll_lock = 0x03U; ///< Scroll Lock.
inline constexpr uint16_t k_compose = 0x04U;     ///< Compose.
inline constexpr uint16_t k_kana = 0x05U;        ///< Kana.
} // namespace led

// ── button page 0x09 (HUT 1.7 §12) ──────────────────────────

/// @brief Button usages: usage N is Button N; 0 means no button pressed.
namespace button
{
inline constexpr uint16_t k_no_button = 0x00U; ///< No button pressed.
inline constexpr uint16_t k_primary = 0x01U;   ///< Button 1 (primary/trigger).
inline constexpr uint16_t k_secondary = 0x02U; ///< Button 2 (secondary).
inline constexpr uint16_t k_tertiary = 0x03U;  ///< Button 3 (tertiary).

/// @brief Usage ID of Button @p n.
/// @param n One-based button ordinal.
/// @return Usage ID on the Button page (equal to @p n).
[[nodiscard]] constexpr uint16_t button_n(const uint16_t n) noexcept
{
    return n;
}
} // namespace button

// ── consumer page 0x0C (HUT 1.7 Table 15.1) ─────────────────

/// @brief Consumer usages for media/volume controls.
namespace consumer
{
inline constexpr uint16_t k_consumer_control = 0x0001U; ///< Consumer Control (CA).
inline constexpr uint16_t k_play = 0x00B0U;             ///< Play (OOC).
inline constexpr uint16_t k_pause = 0x00B1U;            ///< Pause (OOC).
inline constexpr uint16_t k_scan_next_track = 0x00B5U;  ///< Scan Next Track (OSC).
inline constexpr uint16_t k_scan_prev_track = 0x00B6U;  ///< Scan Previous Track (OSC).
inline constexpr uint16_t k_stop = 0x00B7U;             ///< Stop (OSC).
inline constexpr uint16_t k_play_pause = 0x00CDU;       ///< Play/Pause (OSC).
inline constexpr uint16_t k_mute = 0x00E2U;             ///< Mute (OOC).
inline constexpr uint16_t k_volume_increment = 0x00E9U; ///< Volume Increment (RTC).
inline constexpr uint16_t k_volume_decrement = 0x00EAU; ///< Volume Decrement (RTC).
} // namespace consumer

// ── extended usages (HID 1.11 §6.2.2.8) ─────────────────────

/// @brief Combine a Usage Page and Usage ID into a 32-bit extended usage.
/// @param usage_page Usage Page (high 16 bits).
/// @param usage_id Usage ID (low 16 bits).
/// @return Extended usage value as carried by a 4-byte Usage local item.
[[nodiscard]] constexpr uint32_t extended(const uint16_t usage_page,
                                          const uint16_t usage_id) noexcept
{
    return (static_cast<uint32_t>(usage_page) << 16U) | usage_id;
}

} // namespace iris::hid::usage
