// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
/// @file packet.hpp
/// @brief USB-2.0 packet identifiers, tokens and HS flow control.
#pragma once
#include "iris/core/result.hpp"

#include <cstdint>
#include <span>
namespace iris::usb
{
// ── packet identifiers ──────────────────────────────────────
/// @brief Four-bit USB-2.0 Table 8-1 identifiers, without check nibble.
enum class pid : uint8_t
{
    out = 0x1,
    in = 0x9,
    sof = 0x5,
    setup = 0xD,
    data0 = 0x3,
    data1 = 0xB,
    data2 = 0x7,
    mdata = 0xF,
    ack = 0x2,
    nak = 0xA,
    stall = 0xE,
    nyet = 0x6,
    pre_err = 0xC,
    split = 0x8,
    ping = 0x4
};
/// @brief Append the complemented check nibble.
/// @param value Four-bit PID. @return Eight-bit wire PID.
[[nodiscard]] constexpr uint8_t encode_pid_byte(pid value) noexcept
{
    const uint8_t p = static_cast<uint8_t>(value);
    return static_cast<uint8_t>(p | ((~p & 0x0F) << 4));
}
/// @brief Validate a wire PID.
/// @param byte Wire byte. @return Known PID or malformed.
[[nodiscard]] core::result<pid> decode_pid_byte(uint8_t byte) noexcept;
// ── tokens ──────────────────────────────────────────────────
/// @brief Addressed token fields.
struct token_packet
{
    pid type{pid::out};
    uint8_t address{0};
    uint8_t endpoint{0};
};
/// @brief Encode an addressed token.
/// @param token Fields to encode. @param out Three-byte destination.
/// @return ok or a field/length error.
[[nodiscard]] core::error encode_token(token_packet token, std::span<uint8_t> out) noexcept;
/// @brief Decode and validate an addressed token.
/// @param bytes Three wire bytes. @return Token or validation error.
[[nodiscard]] core::result<token_packet> decode_token(std::span<const uint8_t> bytes) noexcept;
/// @brief Encode a start-of-frame packet.
/// @param frame Eleven-bit frame. @param out Three-byte destination.
/// @return ok or a field/length error.
[[nodiscard]] core::error encode_sof(uint16_t frame, std::span<uint8_t> out) noexcept;
/// @brief Decode and validate a start-of-frame packet.
/// @param bytes Three wire bytes. @return Frame or validation error.
[[nodiscard]] core::result<uint16_t> decode_sof(std::span<const uint8_t> bytes) noexcept;
// ── high-speed flow control ──────────────────────────────────
/// @brief USB-2.0 §8.5.1 PING protocol state for one endpoint.
struct hs_ping_state
{
    bool do_ping{false}; ///< Whether the next transaction must be PING.
    /// @brief Defer data until PING succeeds.
    void on_nyet() noexcept
    {
        do_ping = true;
    }
    /// @brief Permit the next data transaction.
    void on_ping_ack() noexcept
    {
        do_ping = false;
    }
    /// @brief Continue polling for space.
    void on_ping_nak() noexcept
    {
        do_ping = true;
    }
    /// @brief Continue sending data.
    void on_data_ack() noexcept
    {
        do_ping = false;
    }
    /// @brief Return to PING state after NAK on OUT/DATA (USB-2.0 §8.5.1.1).
    void on_data_nak() noexcept
    {
        do_ping = true;
    }
    /// @brief Return to PING state after handshake timeout on OUT/DATA (USB-2.0 §8.5.1.1).
    void on_data_timeout() noexcept
    {
        do_ping = true;
    }
    /// @brief Reset flow state on stall.
    void on_stall() noexcept
    {
        do_ping = false;
    }
};
} // namespace iris::usb
