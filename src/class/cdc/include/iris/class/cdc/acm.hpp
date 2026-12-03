// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file acm.hpp
/// @brief CDC Abstract Control Model requests and SERIAL_STATE (USB-ACM-001).
/// @note Spec: USB-CDC-1.2-PACKAGE PSTN120 §§5.3.2, 6.3.10–6.3.13, 6.5.4; Tables 17, 31.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/ring_buffer.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

// ── constants ────────────────────────────────────────────────

inline constexpr uint8_t k_request_set_line_coding = 0x20U;        ///< PSTN120 Table 13.
inline constexpr uint8_t k_request_get_line_coding = 0x21U;        ///< PSTN120 Table 13.
inline constexpr uint8_t k_request_set_control_line_state = 0x22U; ///< PSTN120 Table 13.
inline constexpr uint8_t k_request_send_break = 0x23U;             ///< PSTN120 Table 13.
inline constexpr uint8_t k_notification_serial_state = 0x20U;      ///< PSTN120 Table 30.

inline constexpr uint8_t k_acm_cap_comm_feature = 0x01U;       ///< bmCapabilities D0.
inline constexpr uint8_t k_acm_cap_line = 0x02U;               ///< bmCapabilities D1.
inline constexpr uint8_t k_acm_cap_send_break = 0x04U;         ///< bmCapabilities D2.
inline constexpr uint8_t k_acm_cap_network_connection = 0x08U; ///< bmCapabilities D3.

inline constexpr uint16_t k_control_line_dtr = 0x0001U;  ///< SET_CONTROL_LINE_STATE D0.
inline constexpr uint16_t k_control_line_rts = 0x0002U;  ///< SET_CONTROL_LINE_STATE D1.
inline constexpr uint16_t k_control_line_mask = 0x0003U; ///< D15..D2 are reserved.

inline constexpr uint16_t k_serial_state_rx_carrier = 0x0001U;  ///< bRxCarrier (DCD).
inline constexpr uint16_t k_serial_state_tx_carrier = 0x0002U;  ///< bTxCarrier (DSR).
inline constexpr uint16_t k_serial_state_break = 0x0004U;       ///< bBreak (one-shot).
inline constexpr uint16_t k_serial_state_ring_signal = 0x0008U; ///< bRingSignal (one-shot).
inline constexpr uint16_t k_serial_state_framing = 0x0010U;     ///< bFraming (one-shot).
inline constexpr uint16_t k_serial_state_parity = 0x0020U;      ///< bParity (one-shot).
inline constexpr uint16_t k_serial_state_overrun = 0x0040U;     ///< bOverRun (one-shot).
inline constexpr uint16_t k_serial_state_mask = 0x007FU;        ///< D15..D7 are reserved.

/// @brief Bits that report an event rather than a level; cleared once the notification is sent.
inline constexpr uint16_t k_serial_state_one_shot_mask =
    k_serial_state_break | k_serial_state_ring_signal | k_serial_state_framing |
    k_serial_state_parity | k_serial_state_overrun;

// ── line coding ──────────────────────────────────────────────

/// @brief Line Coding Structure (PSTN120 Table 17).
struct line_coding
{
    static constexpr size_t k_size = 7U; ///< Structure size on the wire.
    uint32_t dw_dte_rate{115200U};       ///< Data terminal rate in bits per second.
    uint8_t b_char_format{0U};           ///< 0: 1 stop bit, 1: 1.5, 2: 2.
    uint8_t b_parity_type{0U};           ///< 0 none, 1 odd, 2 even, 3 mark, 4 space.
    uint8_t b_data_bits{8U};             ///< 5, 6, 7, 8 or 16.

    /// @brief Check every field against the ranges of PSTN120 Table 17.
    /// @return true if bCharFormat, bParityType and bDataBits hold defined values.
    [[nodiscard]] bool is_valid() const noexcept;

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes (no range validation; see @ref is_valid).
    /// @param bytes At least @ref k_size bytes.
    /// @return Decoded structure, or invalid_length if truncated.
    [[nodiscard]] static core::result<line_coding> decode(std::span<const uint8_t> bytes) noexcept;
};

// ── serial state ─────────────────────────────────────────────

/// @brief SERIAL_STATE notification (PSTN120 §6.5.4).
struct serial_state_notification
{
    static constexpr size_t k_size = 10U; ///< 8-byte header + 2-byte UART state bitmap.
    uint8_t interface_number{0U};         ///< wIndex: communications interface.
    uint16_t uart_state{0U};              ///< UART state bitmap (Table 31).

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes At least @ref k_size bytes.
    /// @return Decoded notification, invalid_length if truncated, malformed if the header,
    ///         wValue (must be 0) or wLength (must be 2) are wrong.
    [[nodiscard]] static core::result<serial_state_notification>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── device ───────────────────────────────────────────────────

/// @brief ACM communications-interface request handler with a bounded notification queue.
class acm_device final : public device::control_handler
{
public:
    static constexpr size_t k_notification_queue_depth = 4U; ///< Pending SERIAL_STATE bound.

    /// @brief Create an ACM function.
    /// @param interface_number Communications interface number (matched against wIndex).
    /// @param bm_capabilities ACM Functional Descriptor bmCapabilities.
    explicit acm_device(uint8_t interface_number = 0U,
                        uint8_t bm_capabilities = k_acm_cap_line | k_acm_cap_send_break) noexcept;

    // ── requests ─────────────────────────────────────────────

    /// @brief Serve SET/GET_LINE_CODING, SET_CONTROL_LINE_STATE and SEND_BREAK.
    /// @param setup SETUP packet addressed to this interface.
    /// @param data EP0 data buffer (see @ref device::control_handler::handle_request).
    /// @return Bytes produced for IN requests, 0 for OUT requests, unsupported for unknown
    ///         requests, or stall for malformed requests (bad wLength or line coding).
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    // ── notifications ────────────────────────────────────────

    /// @brief Latch a new UART state and queue a SERIAL_STATE notification for it.
    /// @param state UART state bitmap; reserved bits D15..D7 are discarded.
    /// @return ok, or queue_full when @ref k_notification_queue_depth notifications are pending.
    [[nodiscard]] core::error queue_serial_state(uint16_t state) noexcept;

    /// @brief Whether a notification is waiting for the interrupt IN endpoint.
    /// @return true if @ref pop_notification would produce bytes.
    [[nodiscard]] bool has_pending_notification() const noexcept
    {
        return !m_pending.empty();
    }

    /// @brief Dequeue the oldest SERIAL_STATE notification.
    /// @param out Destination; must hold @ref serial_state_notification::k_size bytes.
    /// @return Bytes written, would_block if nothing is queued, invalid_length if @p out is too
    ///         small (the notification stays queued).
    /// @note Clears the one-shot bits (break, ring, framing, parity, overrun) of the latched
    ///       state once they have been reported (PSTN120 §6.5.4).
    [[nodiscard]] core::result<size_t> pop_notification(std::span<uint8_t> out) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current line coding.
    /// @return Last accepted SET_LINE_CODING value.
    [[nodiscard]] const line_coding& coding() const noexcept
    {
        return m_coding;
    }

    /// @brief Current DTR/RTS state (reserved bits masked off).
    /// @return Control line bitmap.
    [[nodiscard]] uint16_t control_line_state() const noexcept
    {
        return m_control_lines;
    }

    /// @brief Last SEND_BREAK duration.
    /// @return Duration in ms (0xFFFF = until cleared, 0 = stop).
    [[nodiscard]] uint16_t break_duration_ms() const noexcept
    {
        return m_break_ms;
    }

    /// @brief Latched UART state (one-shot bits clear after they are dequeued).
    /// @return UART state bitmap.
    [[nodiscard]] uint16_t uart_state() const noexcept
    {
        return m_uart_state;
    }

private:
    uint8_t m_interface{0U};
    uint8_t m_capabilities{0U};
    line_coding m_coding{};
    uint16_t m_control_lines{0U};
    uint16_t m_break_ms{0U};
    uint16_t m_uart_state{0U};
    core::ring_buffer<uint16_t, k_notification_queue_depth> m_pending{};
};

} // namespace iris::cdc
