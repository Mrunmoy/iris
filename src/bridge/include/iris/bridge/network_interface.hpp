// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file network_interface.hpp
/// @brief Charon-shaped no-heap Ethernet frame sink/source for CDC/RNDIS classes.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::bridge
{

/// @brief Abstract Ethernet MAC attached to a CDC ECM/NCM/EEM or RNDIS function.
/// @note Frames exclude the IEEE 802.3 FCS. Caller owns all buffers. No heap.
class network_interface
{
public:
    // ── constants ────────────────────────────────────────────

    /// @brief Ethernet MAC header: destination, source, EtherType (IEEE 802.3 §3.1.1).
    static constexpr size_t k_ethernet_header_bytes = 14U;

    /// @brief Default maximum frame (1500-byte payload plus MAC header, FCS excluded).
    static constexpr size_t k_default_max_frame_bytes = 1514U;

    // ── link control ─────────────────────────────────────────

    /// @brief Bring the logical link up (emit NETWORK_CONNECTION / media connect as applicable).
    /// @return @ref core::error::ok on success, or an implementation-defined error.
    [[nodiscard]] virtual core::error link_up() noexcept = 0;

    /// @brief Bring the logical link down.
    /// @return @ref core::error::ok on success, or an implementation-defined error.
    [[nodiscard]] virtual core::error link_down() noexcept = 0;

    // ── data plane ───────────────────────────────────────────

    /// @brief Transmit one Ethernet frame (DA through end of data field; no FCS).
    /// @param frame Caller-owned frame bytes, at most @ref max_frame_bytes long.
    /// @return @ref core::error::ok when accepted, or an implementation-defined error.
    [[nodiscard]] virtual core::error send_frame(std::span<const uint8_t> frame) noexcept = 0;

    /// @brief Poll for one received frame into a caller-owned buffer.
    /// @param buffer Destination for a complete frame (excluding FCS).
    /// @return Byte count written, @ref core::error::would_block if none available, or an error.
    [[nodiscard]] virtual core::result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept = 0;

    // ── frame sizing ─────────────────────────────────────────

    /// @brief Largest Ethernet frame accepted or produced, in bytes.
    /// @return Destination address through end of data field (14-byte MAC header plus payload),
    ///         excluding the 4-byte IEEE 802.3 FCS. Defaults to @ref k_default_max_frame_bytes.
    /// @note CDC ECM/NCM/EEM and RNDIS functions validate every frame against this value; it is
    ///       the quantity reported as ECM wMaxSegmentSize (ECM120 Table 3) and RNDIS
    ///       OID_GEN_MAXIMUM_TOTAL_SIZE.
    [[nodiscard]] virtual size_t max_frame_bytes() const noexcept
    {
        return k_default_max_frame_bytes;
    }

    /// @brief Maximum layer-3 payload (IP MTU) carried in one frame.
    /// @return @ref max_frame_bytes minus the 14-byte Ethernet MAC header (1500 by default).
    /// @note Reported as RNDIS OID_GEN_MAXIMUM_FRAME_SIZE. Never used for frame validation.
    [[nodiscard]] virtual size_t mtu() const noexcept
    {
        const size_t frame = max_frame_bytes();
        return frame > k_ethernet_header_bytes ? frame - k_ethernet_header_bytes : 0U;
    }

    // ── identity ─────────────────────────────────────────────

    /// @brief Station EUI-48 in network byte order.
    /// @return Reference to the six-byte MAC address, valid for the object lifetime.
    [[nodiscard]] virtual const std::array<uint8_t, 6U>& mac_address() const noexcept = 0;

protected:
    ~network_interface() noexcept = default;
};

} // namespace iris::bridge
