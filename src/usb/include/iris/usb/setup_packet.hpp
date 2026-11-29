// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file setup_packet.hpp
/// @brief SETUP data wire codec and bmRequestType field helpers (USB 2.0 §9.3, Table 9-2).

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>
#include <span>

namespace iris::usb
{

// ── bmRequestType ────────────────────────────────────────────

/// @brief Request type, bmRequestType D6..5 (USB 2.0 Table 9-2).
enum class request_type : uint8_t
{
    standard = 0, ///< 0 = Standard.
    class_ = 1,   ///< 1 = Class.
    vendor = 2,   ///< 2 = Vendor.
    reserved = 3, ///< 3 = Reserved.
};

/// @brief Request recipient, bmRequestType D4..0 (USB 2.0 Table 9-2).
enum class recipient : uint8_t
{
    device = 0,    ///< 0 = Device.
    interface = 1, ///< 1 = Interface.
    endpoint = 2,  ///< 2 = Endpoint.
    other = 3,     ///< 3 = Other.
    reserved = 4,  ///< 4..31 = Reserved (every reserved encoding maps here).
};

/// @brief bmRequestType D7, the data transfer direction.
inline constexpr uint8_t k_request_direction_bit = 0x80U;

/// @brief bmRequestType D6..5, the request type.
inline constexpr uint8_t k_request_type_mask = 0x60U;

/// @brief Bit position of the request type field.
inline constexpr uint8_t k_request_type_shift = 5U;

/// @brief bmRequestType D4..0, the recipient.
inline constexpr uint8_t k_request_recipient_mask = 0x1FU;

/// @brief Decode the data transfer direction of a bmRequestType value.
/// @param bm_request_type Raw bmRequestType byte.
/// @return @ref direction::in when D7 is set (device-to-host), else @ref direction::out.
/// @note USB 2.0 §9.3.1: the direction is ignored when wLength is zero.
[[nodiscard]] constexpr direction request_direction(const uint8_t bm_request_type) noexcept
{
    return (bm_request_type & k_request_direction_bit) != 0U ? direction::in : direction::out;
}

/// @brief Decode the data transfer direction of a SETUP packet.
/// @param setup Decoded SETUP data.
/// @return Direction encoded in bmRequestType D7.
[[nodiscard]] constexpr direction request_direction(const setup_packet& setup) noexcept
{
    return request_direction(setup.bm_request_type);
}

/// @brief Decode the request type of a bmRequestType value.
/// @param bm_request_type Raw bmRequestType byte.
/// @return Request type encoded in D6..5.
[[nodiscard]] constexpr request_type request_kind(const uint8_t bm_request_type) noexcept
{
    return static_cast<request_type>((bm_request_type & k_request_type_mask) >>
                                     k_request_type_shift);
}

/// @brief Decode the request type of a SETUP packet.
/// @param setup Decoded SETUP data.
/// @return Request type encoded in bmRequestType D6..5.
[[nodiscard]] constexpr request_type request_kind(const setup_packet& setup) noexcept
{
    return request_kind(setup.bm_request_type);
}

/// @brief Decode the recipient of a bmRequestType value.
/// @param bm_request_type Raw bmRequestType byte.
/// @return Recipient encoded in D4..0; values 4..31 all return @ref recipient::reserved.
[[nodiscard]] constexpr recipient request_recipient(const uint8_t bm_request_type) noexcept
{
    const auto value = static_cast<uint8_t>(bm_request_type & k_request_recipient_mask);
    return value < static_cast<uint8_t>(recipient::reserved) ? static_cast<recipient>(value)
                                                             : recipient::reserved;
}

/// @brief Decode the recipient of a SETUP packet.
/// @param setup Decoded SETUP data.
/// @return Recipient encoded in bmRequestType D4..0.
[[nodiscard]] constexpr recipient request_recipient(const setup_packet& setup) noexcept
{
    return request_recipient(setup.bm_request_type);
}

// ── codec ────────────────────────────────────────────────────

/// @brief Decode 8 bytes of SETUP data (little-endian multi-byte fields).
/// @param wire SETUP data exactly as received; must be exactly @ref k_setup_packet_size bytes.
/// @return The decoded packet, or @ref core::error::invalid_length for any other size.
/// @note Reserved bmRequestType values are decoded, not rejected; request validation belongs
///       to the Chapter 9 layer.
[[nodiscard]] core::result<setup_packet> decode_setup(std::span<const uint8_t> wire) noexcept;

/// @brief Encode SETUP data into its 8-byte wire form (little-endian multi-byte fields).
/// @param setup Packet to encode.
/// @param out Destination; at least @ref k_setup_packet_size bytes. Only the first 8 bytes are
///        written.
/// @return @ref core::error::ok, or @ref core::error::invalid_length (nothing written) when
///         @p out is too small.
[[nodiscard]] core::error encode_setup(const setup_packet& setup, std::span<uint8_t> out) noexcept;

} // namespace iris::usb
