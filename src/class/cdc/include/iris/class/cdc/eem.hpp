// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file eem.hpp
/// @brief CDC Ethernet Emulation Model packet headers (USB-EEM-001).
/// @note Spec: USB-CDC-EEM-1.0 §§5.1.1–5.1.2.2.2.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

inline constexpr uint32_t k_eem_sentinel_crc = 0xDEADBEEFU;

enum class eem_packet_kind : uint8_t
{
    data = 0U,
    command = 1U,
};

enum class eem_command : uint8_t
{
    echo = 0U,
    echo_response = 1U,
    suspend_hint = 2U,
    response_hint = 3U,
    response_complete_hint = 4U,
    tickle = 5U,
};

struct eem_header
{
    eem_packet_kind type{eem_packet_kind::data};
    bool crc_calculated{false};   ///< Data: bmCRC. Ignored for commands.
    uint16_t length_or_param{0U}; ///< Data: 14-bit length; command: 11-bit param.
    eem_command command{eem_command::echo};

    [[nodiscard]] uint16_t encode_raw() const noexcept;
    [[nodiscard]] static core::result<eem_header> decode_raw(uint16_t raw) noexcept;
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<eem_header> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Build an Echo Response header+payload identical to a received Echo.
[[nodiscard]] core::result<size_t>
eem_build_echo_response(std::span<uint8_t> out, std::span<const uint8_t> echo_payload) noexcept;

/// @brief EEM function that can forward data frames through a network_interface.
class eem_device
{
public:
    explicit eem_device(bridge::network_interface& net) noexcept;

    /// @brief Parse one EEM packet from @p packet; data frames go to the bridge.
    /// @param packet Complete EEM packet (2-byte header + payload).
    /// @param response_out Buffer for Echo Response packets (header+payload).
    /// @return Bytes written to @p response_out (0 if none), or an error.
    [[nodiscard]] core::result<size_t> handle_packet(std::span<const uint8_t> packet,
                                                     std::span<uint8_t> response_out) noexcept;

private:
    bridge::network_interface& m_net;
};

} // namespace iris::cdc
