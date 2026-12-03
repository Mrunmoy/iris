// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file boot_protocol.cpp
/// @brief Boot keyboard/mouse report codecs and Appendix B descriptors.

#include "iris/class/hid/boot_protocol.hpp"

namespace iris::hid
{
namespace
{

// ── file-local ───────────────────────────────────────────────

// Appendix B.1 Boot keyboard Report Descriptor (short-item encoding).
constexpr uint8_t k_boot_keyboard_desc[] = {
    0x05, 0x01,       // Usage Page (Generic Desktop)
    0x09, 0x06,       // Usage (Keyboard)
    0xA1, 0x01,       // Collection (Application)
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0xE0,       //   Usage Minimum (224)
    0x29, 0xE7,       //   Usage Maximum (231)
    0x15, 0x00,       //   Logical Minimum (0)
    0x25, 0x01,       //   Logical Maximum (1)
    0x75, 0x01,       //   Report Size (1)
    0x95, 0x08,       //   Report Count (8)
    0x81, 0x02,       //   Input (Data,Var,Abs) ; modifier
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x08,       //   Report Size (8)
    0x81, 0x01,       //   Input (Const) ; reserved
    0x95, 0x05,       //   Report Count (5)
    0x75, 0x01,       //   Report Size (1)
    0x05, 0x08,       //   Usage Page (LEDs)
    0x19, 0x01,       //   Usage Minimum (1)
    0x29, 0x05,       //   Usage Maximum (5)
    0x91, 0x02,       //   Output (Data,Var,Abs) ; LEDs
    0x95, 0x01,       //   Report Count (1)
    0x75, 0x03,       //   Report Size (3)
    0x91, 0x01,       //   Output (Const) ; LED pad
    0x95, 0x06,       //   Report Count (6)
    0x75, 0x08,       //   Report Size (8)
    0x15, 0x00,       //   Logical Minimum (0)
    0x26, 0xFF, 0x00, //   Logical Maximum (255): 2-byte item, 1-byte 0xFF would be -1
    0x05, 0x07,       //   Usage Page (Key Codes)
    0x19, 0x00,       //   Usage Minimum (0)
    0x29, 0xFF,       //   Usage Maximum (255)
    0x81, 0x00,       //   Input (Data,Array)
    0xC0,             // End Collection
};

// Appendix B.2 Boot mouse Report Descriptor.
constexpr uint8_t k_boot_mouse_desc[] = {
    0x05, 0x01, // Usage Page (Generic Desktop)
    0x09, 0x02, // Usage (Mouse)
    0xA1, 0x01, // Collection (Application)
    0x09, 0x01, //   Usage (Pointer)
    0xA1, 0x00, //   Collection (Physical)
    0x05, 0x09, //     Usage Page (Buttons)
    0x19, 0x01, //     Usage Minimum (1)
    0x29, 0x03, //     Usage Maximum (3)
    0x15, 0x00, //     Logical Minimum (0)
    0x25, 0x01, //     Logical Maximum (1)
    0x95, 0x03, //     Report Count (3)
    0x75, 0x01, //     Report Size (1)
    0x81, 0x02, //     Input (Data,Var,Abs)
    0x95, 0x01, //     Report Count (1)
    0x75, 0x05, //     Report Size (5)
    0x81, 0x01, //     Input (Const)
    0x05, 0x01, //     Usage Page (Generic Desktop)
    0x09, 0x30, //     Usage (X)
    0x09, 0x31, //     Usage (Y)
    0x15, 0x81, //     Logical Minimum (-127)
    0x25, 0x7F, //     Logical Maximum (127)
    0x75, 0x08, //     Report Size (8)
    0x95, 0x02, //     Report Count (2)
    0x81, 0x06, //     Input (Data,Var,Rel)
    0xC0,       //   End Collection
    0xC0,       // End Collection
};

} // namespace

// ── report codecs ────────────────────────────────────────────

core::error boot_keyboard_report::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = modifiers;
    out[1] = reserved;
    for (size_t i = 0U; i < keycodes.size(); ++i)
    {
        out[2U + i] = keycodes[i];
    }
    return core::error::ok;
}

core::result<boot_keyboard_report>
boot_keyboard_report::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes.size() > k_boot_max_report_size)
    {
        return core::error::malformed;
    }
    boot_keyboard_report out{};
    out.modifiers = bytes[0];
    out.reserved = bytes[1];
    for (size_t i = 0U; i < out.keycodes.size(); ++i)
    {
        out.keycodes[i] = bytes[2U + i];
    }
    return out;
}

core::error boot_keyboard_leds::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = leds;
    return core::error::ok;
}

core::result<boot_keyboard_leds>
boot_keyboard_leds::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.empty())
    {
        return core::error::invalid_length;
    }
    boot_keyboard_leds out{};
    out.leds = bytes[0];
    return out;
}

core::error boot_mouse_report::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[0] = buttons;
    out[1] = static_cast<uint8_t>(x);
    out[2] = static_cast<uint8_t>(y);
    return core::error::ok;
}

core::result<boot_mouse_report>
boot_mouse_report::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (bytes.size() > k_boot_max_report_size)
    {
        return core::error::malformed;
    }
    boot_mouse_report out{};
    out.buttons = bytes[0];
    out.x = static_cast<int8_t>(bytes[1]);
    out.y = static_cast<int8_t>(bytes[2]);
    return out;
}

// ── descriptors ──────────────────────────────────────────────

std::span<const uint8_t> boot_keyboard_report_descriptor() noexcept
{
    return std::span<const uint8_t>(k_boot_keyboard_desc, sizeof(k_boot_keyboard_desc));
}

std::span<const uint8_t> boot_mouse_report_descriptor() noexcept
{
    return std::span<const uint8_t>(k_boot_mouse_desc, sizeof(k_boot_mouse_desc));
}

} // namespace iris::hid
