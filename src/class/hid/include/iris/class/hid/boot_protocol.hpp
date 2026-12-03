// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file boot_protocol.hpp
/// @brief Boot Interface keyboard and mouse report layouts (USB-HID-003).
/// @note Spec: USB-HID-1.11 §§4.2–4.3, Appendix B.1–B.2.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::hid
{

// ── constants ────────────────────────────────────────────────

inline constexpr size_t k_boot_keyboard_report_size = 8U;
inline constexpr size_t k_boot_mouse_report_size = 3U;
inline constexpr size_t k_boot_keyboard_led_report_size = 1U;
inline constexpr size_t k_boot_max_report_size = 8U; ///< BIOS limit (Appendix B).

inline constexpr uint8_t k_led_num_lock = 0x01U;
inline constexpr uint8_t k_led_caps_lock = 0x02U;
inline constexpr uint8_t k_led_scroll_lock = 0x04U;
inline constexpr uint8_t k_led_compose = 0x08U;
inline constexpr uint8_t k_led_kana = 0x10U;

inline constexpr uint8_t k_mod_left_ctrl = 0x01U;
inline constexpr uint8_t k_mod_left_shift = 0x02U;
inline constexpr uint8_t k_mod_left_alt = 0x04U;
inline constexpr uint8_t k_mod_left_gui = 0x08U;
inline constexpr uint8_t k_mod_right_ctrl = 0x10U;
inline constexpr uint8_t k_mod_right_shift = 0x20U;
inline constexpr uint8_t k_mod_right_alt = 0x40U;
inline constexpr uint8_t k_mod_right_gui = 0x80U;

inline constexpr uint8_t k_mouse_button_1 = 0x01U;
inline constexpr uint8_t k_mouse_button_2 = 0x02U;
inline constexpr uint8_t k_mouse_button_3 = 0x04U;

// ── report codecs ────────────────────────────────────────────

/// @brief Boot keyboard Input report (Appendix B.1): 8 bytes.
struct boot_keyboard_report
{
    static constexpr size_t k_size = k_boot_keyboard_report_size;
    uint8_t modifiers{0U};
    uint8_t reserved{0U};
    std::array<uint8_t, 6U> keycodes{};

    /// @brief Encode the report.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too short.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode the report.
    /// @param bytes Report bytes.
    /// @return Decoded report, invalid_length if short, or malformed above the boot limit.
    [[nodiscard]] static core::result<boot_keyboard_report>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Boot keyboard Output (LED) report (Appendix B.1): 1 byte.
struct boot_keyboard_leds
{
    static constexpr size_t k_size = k_boot_keyboard_led_report_size;
    uint8_t leds{0U};

    /// @brief Encode the report.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too short.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode the report.
    /// @param bytes Report bytes.
    /// @return Decoded report, invalid_length if short, or malformed above the boot limit.
    [[nodiscard]] static core::result<boot_keyboard_leds>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Boot mouse Input report (Appendix B.2): first 3 bytes mandatory.
struct boot_mouse_report
{
    static constexpr size_t k_size = k_boot_mouse_report_size;
    uint8_t buttons{0U};
    int8_t x{0};
    int8_t y{0};

    /// @brief Encode the report.
    /// @param out Destination, at least @ref k_size bytes.
    /// @return ok, or invalid_length when @p out is too short.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode the report.
    /// @param bytes Report bytes.
    /// @return Decoded report, invalid_length if short, or malformed above the boot limit.
    [[nodiscard]] static core::result<boot_mouse_report>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── descriptors ──────────────────────────────────────────────

/// @brief Canonical Boot keyboard Report Descriptor bytes (Appendix B.1).
/// @return View of static storage (Logical Maximum 255 encoded as the 2-byte item 26 FF 00).
[[nodiscard]] std::span<const uint8_t> boot_keyboard_report_descriptor() noexcept;

/// @brief Canonical Boot mouse Report Descriptor bytes (Appendix B.2).
/// @return View of static storage.
[[nodiscard]] std::span<const uint8_t> boot_mouse_report_descriptor() noexcept;

} // namespace iris::hid
