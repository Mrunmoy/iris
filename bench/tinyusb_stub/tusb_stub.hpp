// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file tusb_stub.hpp
/// @brief Minimal unvalidated reference parser baseline; not TinyUSB code.
/// @note Requires complete, valid inputs. No bounds or semantic validation.

#pragma once

#include <cstdint>

namespace reference_baseline
{

struct tusb_setup_packet
{
    uint8_t bmRequestType;
    uint8_t bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
};

/// @brief Read a little-endian field from a complete input.
[[nodiscard]] inline uint16_t read_le16(const uint8_t* wire) noexcept
{
    return static_cast<uint16_t>(static_cast<uint16_t>(wire[0]) |
                                 (static_cast<uint16_t>(wire[1]) << 8U));
}
/// @brief Parse eight bytes without validation.
inline void parse_setup(const uint8_t* wire, tusb_setup_packet* out) noexcept
{
    out->bmRequestType = wire[0];
    out->bRequest = wire[1];
    out->wValue = read_le16(wire + 2);
    out->wIndex = read_le16(wire + 4);
    out->wLength = read_le16(wire + 6);
}

struct tusb_desc_device
{
    uint8_t bLength;
    uint8_t bDescriptorType;
    uint16_t bcdUSB;
    uint8_t bDeviceClass;
    uint8_t bDeviceSubClass;
    uint8_t bDeviceProtocol;
    uint8_t bMaxPacketSize0;
    uint16_t idVendor;
    uint16_t idProduct;
    uint16_t bcdDevice;
    uint8_t iManufacturer;
    uint8_t iProduct;
    uint8_t iSerialNumber;
    uint8_t bNumConfigurations;
};

inline void parse_device(const uint8_t* wire, tusb_desc_device* out) noexcept
{
    out->bLength = wire[0];
    out->bDescriptorType = wire[1];
    out->bcdUSB = read_le16(wire + 2);
    out->bDeviceClass = wire[4];
    out->bDeviceSubClass = wire[5];
    out->bDeviceProtocol = wire[6];
    out->bMaxPacketSize0 = wire[7];
    out->idVendor = read_le16(wire + 8);
    out->idProduct = read_le16(wire + 10);
    out->bcdDevice = read_le16(wire + 12);
    out->iManufacturer = wire[14];
    out->iProduct = wire[15];
    out->iSerialNumber = wire[16];
    out->bNumConfigurations = wire[17];
}

} // namespace reference_baseline
