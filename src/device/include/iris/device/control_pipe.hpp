// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file control_pipe.hpp
/// @brief Default Control Pipe stage sequencing over EP0 (USB 2.0 §5.5, §8.5.3).

#pragma once

#include "iris/core/error.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::device
{

/// @brief Drives the Data and Status stages of one control transfer at a time on EP0.
/// @note The pipe never interprets requests. Its owner decodes the SETUP, then starts a control
///       read, a control write, or a no-data status stage, and feeds every EP0
///       transfer_complete event back through @ref on_transfer_complete.
/// @note The buffer is caller-owned and is lent to the controller while a stage is pending;
///       its contents must not change until the stage completes (DD-009).
class control_pipe
{
public:
    /// @brief Position within the current control transfer.
    enum class stage : uint8_t
    {
        idle,       ///< No transfer in progress (waiting for SETUP).
        data_in,    ///< Control read: Data stage IN pending (status OUT primed).
        data_out,   ///< Control write: Data stage OUT pending.
        status_in,  ///< Status stage IN (zero-length packet) pending.
        status_out, ///< Control read: data sent, waiting for the host's status OUT.
        stalled,    ///< Protocol STALL until the next SETUP (USB 2.0 §8.5.3.4).
    };

    /// @brief What a completion meant for the transfer.
    enum class outcome : uint8_t
    {
        none,          ///< Nothing for the owner to do.
        data_received, ///< Control write: all wLength bytes arrived; see @ref received.
        completed,     ///< Status stage finished successfully.
        aborted,       ///< The transfer ended without success (cancelled, stalled, failed).
    };

    /// @brief Result of @ref on_transfer_complete.
    struct completion
    {
        outcome result{outcome::none};      ///< Meaning for the owner.
        core::error error{core::error::ok}; ///< First controller error raised while reacting.
    };

    static constexpr usb::endpoint_address k_ep0_out{0x00U}; ///< EP0 OUT.
    static constexpr usb::endpoint_address k_ep0_in{0x80U};  ///< EP0 IN.

    // ── construction ─────────────────────────────────────────

    /// @brief Bind the pipe to a controller and an EP0 buffer.
    /// @param controller Controller whose EP0 is driven; must outlive the pipe.
    /// @param buffer EP0 data buffer; must outlive the pipe.
    control_pipe(pal::device_controller& controller, std::span<uint8_t> buffer) noexcept;

    control_pipe(const control_pipe&) = delete;
    control_pipe& operator=(const control_pipe&) = delete;
    control_pipe(control_pipe&&) = delete;
    control_pipe& operator=(control_pipe&&) = delete;
    ~control_pipe() noexcept = default;

    // ── transfer control ─────────────────────────────────────

    /// @brief Forget the current transfer because a SETUP or bus reset ended it (§5.5.5).
    /// @note Transfers still owned by the controller stay tracked until their completion.
    void abort() noexcept;

    /// @brief Start a control read of the first @p length bytes of @ref buffer.
    /// @param length Bytes to send; at most wLength and at most the buffer size.
    /// @param requested_length wLength of the SETUP.
    /// @param max_packet_size bMaxPacketSize0; decides whether a zero-length packet must end
    ///        the Data stage (USB 2.0 §5.5.3, §8.5.3.2).
    /// @return @ref core::error::ok, @ref core::error::invalid_argument, @ref core::error::busy
    ///         when a previous stage is still owned by the controller, or a controller error.
    /// @note The Status stage OUT is primed together with the Data stage.
    [[nodiscard]] core::error start_read(size_t length, uint16_t requested_length,
                                         uint16_t max_packet_size) noexcept;

    /// @brief Start a control write receiving exactly @p length bytes into @ref buffer.
    /// @param length wLength; at most the buffer size.
    /// @return @ref core::error::ok, @ref core::error::no_buffer, @ref core::error::busy, or a
    ///         controller error.
    [[nodiscard]] core::error start_write(uint16_t length) noexcept;

    /// @brief Start the Status stage IN (zero-length packet) of a no-data or write transfer.
    /// @return @ref core::error::ok, @ref core::error::busy, or a controller error.
    [[nodiscard]] core::error start_status_in() noexcept;

    /// @brief Return a protocol STALL on both EP0 directions until the next SETUP.
    /// @return @ref core::error::ok or the first controller error.
    [[nodiscard]] core::error stall() noexcept;

    /// @brief React to a transfer_complete event on EP0 IN or EP0 OUT.
    /// @param event The completion; events for other endpoints are ignored.
    /// @return What the completion meant, plus any controller error raised in reaction.
    [[nodiscard]] completion on_transfer_complete(const pal::dcd_event& event) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Return the whole EP0 buffer.
    [[nodiscard]] std::span<uint8_t> buffer() const noexcept
    {
        return m_buffer;
    }

    /// @brief Return the bytes of the last completed control write Data stage.
    [[nodiscard]] std::span<uint8_t> received() const noexcept
    {
        return m_buffer.first(m_received);
    }

    /// @brief Return the current stage.
    [[nodiscard]] stage current_stage() const noexcept
    {
        return m_stage;
    }

    /// @brief Return true while the controller owns an EP0 IN transfer.
    [[nodiscard]] bool in_pending() const noexcept
    {
        return m_in_pending;
    }

    /// @brief Return true while the controller owns an EP0 OUT transfer.
    [[nodiscard]] bool out_pending() const noexcept
    {
        return m_out_pending;
    }

private:
    [[nodiscard]] core::error submit(usb::endpoint_address address,
                                     std::span<uint8_t> data) noexcept;
    [[nodiscard]] completion on_in_complete(const pal::dcd_event& event) noexcept;
    [[nodiscard]] completion on_out_complete(const pal::dcd_event& event) noexcept;
    [[nodiscard]] completion fail(pal::transfer_status status) noexcept;

    pal::device_controller& m_controller;
    std::span<uint8_t> m_buffer;
    size_t m_expected{0U};
    size_t m_received{0U};
    stage m_stage{stage::idle};
    bool m_zlp_pending{false};
    bool m_in_pending{false};
    bool m_out_pending{false};
};

} // namespace iris::device
