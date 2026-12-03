// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file acm_host.hpp
/// @brief Nonblocking CDC ACM host with bounded serial buffers.
#pragma once

#include "iris/class/cdc/acm.hpp"
#include "iris/class/cdc/host_transport.hpp"

namespace iris::cdc
{
/// @brief Register for class 02/subclass 02; one serial function per instance.
/// @note Single polling context; must outlive all cancellation completions.
class acm_host final : public host::class_driver
{
public:
    // ── construction ─────────────────────────────────────────
    /// @brief Attach to the host dispatcher.
    /// @param host Dispatcher that outlives this instance.
    explicit acm_host(host::host_stack_core& host) noexcept
        : m_io(host, *this)
    {
    }
    // ── class callbacks ──────────────────────────────────────
    /// @brief Discover endpoints and start asynchronous bring-up.
    /// @param binding Interface identity and temporary configuration descriptor.
    /// @return ok, busy if already bound/draining, or a descriptor/submission error.
    [[nodiscard]] core::error on_bound(const host::interface_binding& binding) noexcept override;
    /// @brief Cancel transfers; buffers remain owned until their completions arrive.
    /// @param binding Identity of the function being removed.
    void on_unbound(const host::interface_binding& binding) noexcept override;
    /// @brief Dispatch control and data completions in the host polling context.
    /// @param handle Submitted transfer handle.
    /// @param status Controller completion status.
    /// @param actual_length Bytes transferred.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;
    /// @brief Last asynchronous transfer, protocol, or bridge error.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_io.error;
    }
    // ── serial operations ────────────────────────────────────
    /// @brief Submit SET_LINE_CODING; busy while another control request owns storage.
    /// @param coding Valid line settings, copied before return.
    /// @return ok or validation/submission error.
    [[nodiscard]] core::error set_line_coding(const line_coding& coding) noexcept;
    /// @brief Submit GET_LINE_CODING; inspect last_line_coding after completion.
    /// @return ok or submission error.
    [[nodiscard]] core::error get_line_coding() noexcept;
    /// @brief Submit DTR and RTS control state.
    /// @param dtr Assert Data Terminal Ready.
    /// @param rts Assert Request To Send.
    /// @return ok or submission error.
    [[nodiscard]] core::error set_control_line_state(bool dtr, bool rts) noexcept;
    /// @brief Copy bytes into bounded TX storage and submit Bulk OUT.
    /// @param bytes Up to 16 KiB; storage may be reused on return.
    /// @return ok, busy, invalid_length, invalid_state, or submission error.
    [[nodiscard]] core::error send_data(std::span<const uint8_t> bytes) noexcept;
    /// @brief Consume received bytes; partial reads are supported.
    /// @param bytes Nonempty destination.
    /// @return Count, would_block when RX is empty, or invalid_state/invalid_length.
    [[nodiscard]] core::result<size_t> poll_rx(std::span<uint8_t> bytes) noexcept;
    /// @brief Last successfully decoded GET_LINE_CODING response.
    [[nodiscard]] const line_coding& last_line_coding() const noexcept
    {
        return m_coding;
    }

private:
    detail::host_transport m_io;
    line_coding m_coding{};
    size_t m_received{0U};
    size_t m_offset{0U};
    bool m_get{false};
};
} // namespace iris::cdc
