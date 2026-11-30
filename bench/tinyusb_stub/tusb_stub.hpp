// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file tusb_stub.hpp
/// @brief Minimal offline stand-in for TinyUSB SETUP / device-descriptor field layout.
/// @note Used when TinyUSB cannot be FetchContent'd. Not a TinyUSB port.

#pragma once

#include <cstdint>
#include <cstring>

namespace tinyusb_stub
{

struct tusb_setup_packet
{
    uint8_t bmRequestType;
    uint8_t bRequest;
    uint16_t wValue;
    uint16_t wIndex;
    uint16_t wLength;
};

inline void parse_setup(const uint8_t* wire, tusb_setup_packet* out) noexcept
{
    out->bmRequestType = wire[0];
    out->bRequest = wire[1];
    std::memcpy(&out->wValue, wire + 2, sizeof(uint16_t));
    std::memcpy(&out->wIndex, wire + 4, sizeof(uint16_t));
    std::memcpy(&out->wLength, wire + 6, sizeof(uint16_t));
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
    std::memcpy(out, wire, sizeof(tusb_desc_device));
}

} // namespace tinyusb_stub
