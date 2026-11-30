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
    /// @brief Bring the logical link up (emit NETWORK_CONNECTION / media connect as applicable).
    [[nodiscard]] virtual core::error link_up() noexcept = 0;

    /// @brief Bring the logical link down.
    [[nodiscard]] virtual core::error link_down() noexcept = 0;

    /// @brief Transmit one Ethernet frame (DA through end of data field; no FCS).
    /// @param frame Caller-owned frame bytes.
    [[nodiscard]] virtual core::error send_frame(std::span<const uint8_t> frame) noexcept = 0;

    /// @brief Poll for one received frame into a caller-owned buffer.
    /// @param buffer Destination for a complete frame (excluding FCS).
    /// @return Byte count written, @ref core::error::would_block if none available, or an error.
    [[nodiscard]] virtual core::result<size_t> poll_rx(std::span<uint8_t> buffer) noexcept = 0;

    /// @brief Maximum frame payload size this interface accepts (excluding FCS).
    [[nodiscard]] virtual size_t mtu() const noexcept = 0;

    /// @brief Station EUI-48 in network byte order.
    [[nodiscard]] virtual const std::array<uint8_t, 6U>& mac_address() const noexcept = 0;

protected:
    ~network_interface() noexcept = default;
};

} // namespace iris::bridge
