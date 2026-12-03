// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file isoc.hpp
/// @brief Isochronous transfer helpers beyond descriptor validation (USB-XFER-006).
/// @note Spec: USB-2.0 §5.6.4, §5.9.2, §8.5.5 — no handshake/retry; HS high-bandwidth PIDs.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>

namespace iris::usb
{

/// @brief Abstract sequence indices (not wire PID codes) used by isochronous transactions (USB-2.0
/// Table 8-1).
enum class isoc_data_pid : uint8_t
{
    data0 = 0U,
    data1 = 1U,
    data2 = 2U,
    mdata = 3U,
};

// ── wire conversion ─────────────────────────────────────────
/// @brief Convert an abstract sequence index to USB-2.0 Table 8-1 PID bits.
/// @param value Abstract data PID. @return Four-bit wire PID, zero for an invalid index.
[[nodiscard]] constexpr uint8_t to_wire_pid(isoc_data_pid value) noexcept
{
    switch (value)
    {
        case isoc_data_pid::data0: return 0x3U;
        case isoc_data_pid::data1: return 0xBU;
        case isoc_data_pid::data2: return 0x7U;
        case isoc_data_pid::mdata: return 0xFU;
    }
    return 0U;
}

/// @brief Isochronous transfers never use handshake packets and never retry.
/// @return false.
[[nodiscard]] constexpr bool isoc_uses_handshake() noexcept
{
    return false;
}

/// @brief Isochronous transfers must not be retried on error.
/// @return false.
[[nodiscard]] constexpr bool isoc_allows_retry() noexcept
{
    return false;
}

/// @brief Select the DATA PID for one transaction of a high-speed high-bandwidth IN transfer.
/// @param transactions_per_microframe 1..3 (USB-2.0 Table 9-14 / §8.5.5).
/// @param transaction_index Zero-based index within the microframe (0 = first on the wire).
/// @return Abstract PID or invalid_argument.
[[nodiscard]] core::result<isoc_data_pid> isoc_hs_in_data_pid(uint8_t transactions_per_microframe,
                                                              uint8_t transaction_index) noexcept;

/// @brief Select the DATA PID for one transaction of a high-speed high-bandwidth OUT transfer.
/// @param transactions_per_microframe Transaction count (1..3).
/// @param transaction_index Zero-based transaction index.
/// @return Abstract PID or invalid_argument.
[[nodiscard]] core::result<isoc_data_pid> isoc_hs_out_data_pid(uint8_t transactions_per_microframe,
                                                               uint8_t transaction_index) noexcept;

/// @brief Full-speed / single-transaction isochronous endpoints always use DATA0.
/// @return Abstract DATA0 index.
[[nodiscard]] constexpr isoc_data_pid isoc_fs_data_pid() noexcept
{
    return isoc_data_pid::data0;
}

/// @brief Result reported when an isochronous packet completes (no ACK/NAK/STALL handshake).
struct isoc_completion
{
    transfer_type type{transfer_type::isochronous};
    isoc_data_pid pid{isoc_data_pid::data0};
    uint32_t actual_length{0U};
    bool success{true}; ///< false on CRC/bit-stuff/babble; still no retry.
};

/// @brief Build a completion record for a finished isochronous packet.
/// @param pid Abstract data PID. @param actual_length Transferred bytes.
/// @param success Whether the packet succeeded. @return Completion record.
[[nodiscard]] constexpr isoc_completion make_isoc_completion(const isoc_data_pid pid,
                                                             const uint32_t actual_length,
                                                             const bool success) noexcept
{
    return isoc_completion{transfer_type::isochronous, pid, actual_length, success};
}

/// @brief Reject Low-Speed isochronous endpoints (USB-2.0 §5.6.4 MUST NOT).
/// @param bus_speed Negotiated speed. @return Whether isochronous transfers are allowed.
[[nodiscard]] constexpr bool isoc_allowed_on_speed(const speed bus_speed) noexcept
{
    return bus_speed != speed::low;
}

} // namespace iris::usb
