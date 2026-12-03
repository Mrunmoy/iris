// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file eem.hpp
/// @brief CDC Ethernet Emulation Model packet codec and transfer handler (USB-EEM-001).
/// @note Spec: USB-CDC-EEM-1.0 §§5.1–5.2, Tables 5–15, Figures 11–15.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

// ── constants ────────────────────────────────────────────────

/// @brief Value replacing the CRC when bmCRC = 0 (Table 7), sent as bytes DE AD BE EF.
inline constexpr uint32_t k_eem_sentinel_crc = 0xDEADBEEFU;
inline constexpr size_t k_eem_header_size = 2U;              ///< bmEEMDataHdr / bmEEMCommandHdr.
inline constexpr size_t k_eem_crc_size = 4U;                 ///< Trailing CRC or sentinel.
inline constexpr uint16_t k_eem_zle = 0x0000U;               ///< Zero Length EEM (§5.1.2.3.1).
inline constexpr uint16_t k_eem_max_data_length = 0x3FFFU;   ///< D13..D0 of a data header.
inline constexpr uint16_t k_eem_max_command_param = 0x07FFU; ///< D10..D0 of a command header.

/// @brief bmType (Table 5).
enum class eem_packet_kind : uint8_t
{
    data = 0U,    ///< Ethernet frame payload.
    command = 1U, ///< Link management command.
};

/// @brief bmEEMCmd (Table 9); codes 6 and 7 are reserved.
enum class eem_command : uint8_t
{
    echo = 0U,                   ///< Echo request.
    echo_response = 1U,          ///< Echo response.
    suspend_hint = 2U,           ///< Device may be suspended.
    response_hint = 3U,          ///< Suggested polling interval (ms).
    response_complete_hint = 4U, ///< Nothing more to send (timeout in s).
    tickle = 5U,                 ///< Host timeout after ResponseCompleteHint.
};

// ── header ───────────────────────────────────────────────────

/// @brief Decoded EEM packet header (Tables 6, 8–15).
struct eem_header
{
    eem_packet_kind type{eem_packet_kind::data}; ///< bmType.
    bool crc_calculated{false};                  ///< Data: bmCRC. Ignored for commands.
    uint16_t length_or_param{0U}; ///< Data: 14-bit length incl. CRC; command: 11-bit param.
    eem_command command{eem_command::echo}; ///< Command code (command packets only).

    /// @brief Pack into the 16-bit header word.
    /// @return Header word (bmReserved always 0 for commands).
    [[nodiscard]] uint16_t encode_raw() const noexcept;

    /// @brief Unpack a 16-bit header word.
    /// @param raw Header word.
    /// @return Header, or malformed for a command with bmReserved set or a reserved command code.
    [[nodiscard]] static core::result<eem_header> decode_raw(uint16_t raw) noexcept;

    /// @brief Serialise little-endian into @p out.
    /// @param out Destination; must hold 2 bytes.
    /// @return ok, or invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse the little-endian header at the start of @p bytes.
    /// @param bytes At least 2 bytes.
    /// @return Header, invalid_length if truncated, or the errors of @ref decode_raw.
    [[nodiscard]] static core::result<eem_header> decode(std::span<const uint8_t> bytes) noexcept;
};

// ── packet builders ──────────────────────────────────────────

/// @brief Build an Echo Response header+payload identical to a received Echo.
/// @param out Destination.
/// @param echo_payload Payload of the received Echo.
/// @return Bytes written, or invalid_length if the payload exceeds 2047 bytes or @p out is
///         too small.
[[nodiscard]] core::result<size_t>
eem_build_echo_response(std::span<uint8_t> out, std::span<const uint8_t> echo_payload) noexcept;

/// @brief Build an EEM data packet: header, frame, then CRC-32 or the 0xDEADBEEF sentinel.
/// @param out Destination; may alias @p frame only if the frame starts at out[2].
/// @param frame Ethernet frame (>= 14 bytes, FCS excluded).
/// @param with_crc true: bmCRC = 1 and an IEEE 802.3 CRC-32 (LSB first);
///        false: bmCRC = 0 and the sentinel.
/// @return Packet length, or invalid_length on a short/oversized frame or small @p out.
[[nodiscard]] core::result<size_t>
build_data_packet(std::span<uint8_t> out, std::span<const uint8_t> frame, bool with_crc) noexcept;

// ── device ───────────────────────────────────────────────────

/// @brief Outcome of processing one bulk OUT transfer.
struct eem_transfer_result
{
    size_t packets{0U};        ///< EEM packets consumed, ZLEs included.
    size_t frames{0U};         ///< Data packets forwarded to the bridge.
    size_t response_bytes{0U}; ///< Echo Response bytes written to the response buffer.
};

/// @brief EEM function that exchanges frames with a network_interface.
class eem_device
{
public:
    /// @brief Create an EEM function.
    /// @param net Bridge receiving host frames and supplying device frames.
    explicit eem_device(bridge::network_interface& net) noexcept;

    // ── receive ──────────────────────────────────────────────

    /// @brief Process every EEM packet in one bulk OUT transfer, in order.
    /// @param transfer Complete USB transfer (packets are never split across transfers).
    /// @param response_out Buffer receiving concatenated Echo Response packets.
    /// @return Counters, or the first error: invalid_length (truncated packet, bad frame
    ///         size), malformed (reserved command bits/codes), crc_error (CRC or sentinel
    ///         mismatch), no_buffer (response buffer full), or the bridge send error.
    /// @note Packets before the failing one have already been processed.
    [[nodiscard]] core::result<eem_transfer_result>
    handle_transfer(std::span<const uint8_t> transfer, std::span<uint8_t> response_out) noexcept;

    /// @brief Process the single EEM packet at the start of @p packet.
    /// @param packet EEM packet (header + payload).
    /// @param response_out Buffer for an Echo Response.
    /// @return Bytes written to @p response_out (0 if none), or the errors of
    ///         @ref handle_transfer.
    [[nodiscard]] core::result<size_t> handle_packet(std::span<const uint8_t> packet,
                                                     std::span<uint8_t> response_out) noexcept;

    // ── transmit ─────────────────────────────────────────────

    /// @brief Poll one frame from the bridge and wrap it in an EEM data packet.
    /// @param out Bulk IN buffer.
    /// @param with_crc Compute a CRC-32 instead of using the sentinel.
    /// @return Packet length, no_buffer if @p out cannot hold a maximum frame, or the bridge
    ///         error (would_block when idle).
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out,
                                                    bool with_crc = false) noexcept;

private:
    struct packet_outcome
    {
        size_t consumed{0U};
        size_t response{0U};
        bool frame{false};
    };

    [[nodiscard]] core::result<packet_outcome> process_one(std::span<const uint8_t> bytes,
                                                           std::span<uint8_t> response) noexcept;
    [[nodiscard]] core::error forward_data(std::span<const uint8_t> payload, bool crc) noexcept;

    bridge::network_interface& m_net;
};

} // namespace iris::cdc
