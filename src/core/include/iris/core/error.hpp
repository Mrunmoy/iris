// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file error.hpp
/// @brief Strongly typed error codes for the iris USB stack.

#pragma once

#include <cstdint>
#include <string_view>

namespace iris::core
{

/// @brief Error codes returned by all fallible iris operations.
/// @note Frozen M1 contract. Append new values only; never renumber.
enum class error : uint8_t
{
    ok = 0,               ///< Operation succeeded.
    invalid_argument,     ///< Caller passed an invalid argument.
    invalid_length,       ///< Buffer, descriptor, or transfer length is invalid or truncated.
    malformed,            ///< Wire data or descriptor violates its specification.
    unsupported,          ///< Request, descriptor type, or feature is not supported.
    no_buffer,            ///< Static buffer or object pool is exhausted.
    queue_full,           ///< Bounded queue or event buffer is full.
    table_full,           ///< Static table (devices, endpoints, interfaces) is full.
    timer_full,           ///< Static timer scheduler has no free slots.
    not_found,            ///< Requested entry, handle, endpoint, or device was not found.
    already_exists,       ///< Duplicate registration.
    busy,                 ///< Resource already has an operation in flight.
    would_block,          ///< Non-blocking operation cannot complete immediately.
    timeout,              ///< Operation or protocol timer expired.
    stall,                ///< Endpoint returned or is in the STALL (halted) condition.
    crc_error,            ///< Packet failed CRC5 or CRC16 verification.
    babble,               ///< Device transmitted beyond the expected packet length.
    data_toggle_mismatch, ///< DATA0/DATA1 sequence error.
    transaction_error,    ///< Bus transaction error (no response, bit stuff, PID check).
    overflow,             ///< Arithmetic or capacity overflow detected.
    io_error,             ///< Underlying controller driver reported an I/O error.
    invalid_state,        ///< Operation is not permitted in the current state.
    not_configured,       ///< Device or interface is not in the configured state.
    disconnected,         ///< Device or port was detached.
    cancelled,            ///< Transfer was cancelled before completion.
    bandwidth_exceeded,   ///< Periodic schedule cannot admit the request.
};

// ── diagnostics ──────────────────────────────────────────────

/// @brief Convert an error code to a human-readable static string.
/// @param err Error code to format.
/// @return Non-owning string view naming the error.
[[nodiscard]] constexpr std::string_view to_string(const error err) noexcept
{
    switch (err)
    {
        case error::ok: return "ok";
        case error::invalid_argument: return "invalid_argument";
        case error::invalid_length: return "invalid_length";
        case error::malformed: return "malformed";
        case error::unsupported: return "unsupported";
        case error::no_buffer: return "no_buffer";
        case error::queue_full: return "queue_full";
        case error::table_full: return "table_full";
        case error::timer_full: return "timer_full";
        case error::not_found: return "not_found";
        case error::already_exists: return "already_exists";
        case error::busy: return "busy";
        case error::would_block: return "would_block";
        case error::timeout: return "timeout";
        case error::stall: return "stall";
        case error::crc_error: return "crc_error";
        case error::babble: return "babble";
        case error::data_toggle_mismatch: return "data_toggle_mismatch";
        case error::transaction_error: return "transaction_error";
        case error::overflow: return "overflow";
        case error::io_error: return "io_error";
        case error::invalid_state: return "invalid_state";
        case error::not_configured: return "not_configured";
        case error::disconnected: return "disconnected";
        case error::cancelled: return "cancelled";
        case error::bandwidth_exceeded: return "bandwidth_exceeded";
    }
    return "unknown";
}

} // namespace iris::core
