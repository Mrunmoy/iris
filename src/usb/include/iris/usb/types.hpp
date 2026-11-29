// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file types.hpp
/// @brief USB 2.0 vocabulary types shared by every iris layer.
/// @note Frozen M1 contract. Field encodings cite USB 2.0
/// (references/specs/core/usb-2_0/.../usb_20.pdf).

#pragma once

#include <cstdint>

namespace iris::usb
{

/// @brief Bus speed of a device or port.
enum class speed : uint8_t
{
    low,  ///< 1.5 Mb/s (USB 2.0 §7.1.1).
    full, ///< 12 Mb/s.
    high, ///< 480 Mb/s.
};

/// @brief Endpoint transfer type, encoded as bmAttributes bits 1..0 (USB 2.0 Table 9-13).
enum class transfer_type : uint8_t
{
    control = 0,     ///< 00 = Control.
    isochronous = 1, ///< 01 = Isochronous.
    bulk = 2,        ///< 10 = Bulk.
    interrupt = 3,   ///< 11 = Interrupt.
};

/// @brief Data direction relative to the host, encoded as bEndpointAddress bit 7 and
///        bmRequestType D7 (USB 2.0 Table 9-2, Table 9-13).
enum class direction : uint8_t
{
    out = 0, ///< Host-to-device.
    in = 1,  ///< Device-to-host.
};

/// @brief Endpoint address as carried in bEndpointAddress (USB 2.0 Table 9-13).
/// @note Bits 3..0 endpoint number, bits 6..4 reserved (zero), bit 7 direction.
class endpoint_address
{
public:
    // ── construction ─────────────────────────────────────────

    /// @brief Construct the default control endpoint address (EP0 OUT, 0x00).
    constexpr endpoint_address() noexcept = default;

    /// @brief Construct from a raw bEndpointAddress byte (not validated; see @ref is_valid).
    /// @param raw Raw bEndpointAddress value.
    constexpr explicit endpoint_address(const uint8_t raw) noexcept
        : m_raw(raw)
    {
    }

    /// @brief Construct from an endpoint number (0..15) and direction.
    /// @param number Endpoint number; bits above 3 are discarded.
    /// @param dir Endpoint direction.
    constexpr endpoint_address(const uint8_t number, const direction dir) noexcept
        : m_raw(static_cast<uint8_t>((number & k_number_mask) |
                                     (dir == direction::in ? k_direction_bit : 0U)))
    {
    }

    // ── observers ────────────────────────────────────────────

    /// @brief Return the raw bEndpointAddress byte.
    [[nodiscard]] constexpr uint8_t raw() const noexcept
    {
        return m_raw;
    }

    /// @brief Return the endpoint number (bits 3..0).
    [[nodiscard]] constexpr uint8_t number() const noexcept
    {
        return static_cast<uint8_t>(m_raw & k_number_mask);
    }

    /// @brief Return the direction encoded in bit 7.
    [[nodiscard]] constexpr direction dir() const noexcept
    {
        return (m_raw & k_direction_bit) != 0U ? direction::in : direction::out;
    }

    /// @brief Return true when the reserved bits 6..4 are zero.
    [[nodiscard]] constexpr bool is_valid() const noexcept
    {
        return (m_raw & k_reserved_mask) == 0U;
    }

    /// @brief Equality on the raw byte.
    [[nodiscard]] constexpr bool operator==(const endpoint_address&) const noexcept = default;

    static constexpr uint8_t k_number_mask = 0x0FU;   ///< Bits 3..0.
    static constexpr uint8_t k_reserved_mask = 0x70U; ///< Bits 6..4.
    static constexpr uint8_t k_direction_bit = 0x80U; ///< Bit 7.

private:
    uint8_t m_raw{0U};
};

/// @brief Decoded 8-byte SETUP data (USB 2.0 §9.3, Table 9-2). Multi-byte fields are host order.
/// @note Wire encoding/decoding lives in iris/usb/setup_packet.hpp; never memcpy this struct.
struct setup_packet
{
    uint8_t bm_request_type{0U}; ///< Direction (D7), type (D6..5), recipient (D4..0).
    uint8_t b_request{0U};       ///< Request code (Table 9-3 for standard requests).
    uint16_t w_value{0U};        ///< Request-specific parameter.
    uint16_t w_index{0U};        ///< Request-specific index or offset.
    uint16_t w_length{0U};       ///< Number of bytes in the Data stage.

    /// @brief Equality on all fields.
    [[nodiscard]] constexpr bool operator==(const setup_packet&) const noexcept = default;
};

/// @brief Size of SETUP data on the wire (USB 2.0 §9.3).
inline constexpr uint8_t k_setup_packet_size = 8U;

/// @brief Highest assignable device address (USB 2.0 §9.4.6: 7-bit address, 0 is default).
inline constexpr uint8_t k_max_device_address = 127U;

/// @brief Highest endpoint number (USB 2.0 Table 9-13, bits 3..0).
inline constexpr uint8_t k_max_endpoint_number = 15U;

} // namespace iris::usb
