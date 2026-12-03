// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file host_transport.hpp
/// @brief Bounded transport shared by CDC-derived host functions.
#pragma once

#include "iris/host/host_stack.hpp"

#include <array>

namespace iris::cdc::detail
{
/// @brief One function's control and bulk pipes; single host polling context.
/// @note Owner and storage must survive cancellation completions. Noncopyable.
class host_transport
{
public:
    /// @brief Transfer slots, with none denoting an unrelated completion.
    enum class pipe : uint8_t
    {
        control,
        rx,
        tx,
        none
    };
    /// @brief Construct for the dispatching stack and concrete class owner.
    host_transport(host::host_stack_core& host, host::class_driver& owner) noexcept
        : m_host(host)
        , m_owner(owner)
    {
    }
    host_transport(const host_transport&) = delete;
    host_transport& operator=(const host_transport&) = delete;
    // ── lifecycle ────────────────────────────────────────────
    /// @brief Discover the Union-associated data alternate and endpoints.
    /// @param binding Temporary descriptor context and permanent bus identity.
    /// @param adjacent_data Permit legacy RNDIS adjacency when Union is absent.
    /// @return ok, busy, or malformed descriptors.
    [[nodiscard]] core::error bind(const host::interface_binding& binding,
                                   bool adjacent_data = false) noexcept;
    /// @brief Disable resubmission and cancel all owned transfers.
    void unbind() noexcept;
    /// @brief Submit a control request using ctl storage.
    [[nodiscard]] core::error control(usb::setup_packet setup) noexcept;
    /// @brief Submit the RX buffer or the first length TX bytes.
    [[nodiscard]] core::error bulk(pipe which, size_t length) noexcept;
    /// @brief Release a matching completion slot; validate status and size.
    [[nodiscard]] pipe complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                                uint32_t length) noexcept;
    /// @brief Whether a slot still owns its buffer.
    [[nodiscard]] bool busy(pipe which) const noexcept
    {
        const size_t index = static_cast<size_t>(which);
        return index < m_active.size() && m_active[index];
    }
    /// @brief Preserve an asynchronous error for callers.
    void record(core::error value) noexcept
    {
        if (value != core::error::ok)
        {
            error = value;
        }
    }
    std::array<uint8_t, 256U> ctl{};      ///< Control storage.
    std::array<uint8_t, 16384U> rx{};     ///< Bounded bulk receive storage.
    std::array<uint8_t, 16384U> tx{};     ///< Bounded bulk transmit storage.
    host::interface_binding binding{};    ///< Copied identity; descriptor view cleared.
    uint8_t data_interface{0U};           ///< Union subordinate interface.
    uint8_t alternate{0U};                ///< Alternate containing both bulk pipes.
    usb::endpoint_address notification{}; ///< Optional interrupt IN endpoint.
    core::error error{core::error::ok};   ///< Last asynchronous failure.
    bool bound{false};                    ///< Accepts submissions.
private:
    [[nodiscard]] core::error submit(pipe which, size_t length) noexcept;
    host::host_stack_core& m_host;
    host::class_driver& m_owner;
    usb::setup_packet m_setup{};
    std::array<usb::endpoint_address, 3U> m_endpoints{};
    std::array<uint16_t, 3U> m_mps{};
    std::array<pal::hcd_transfer_handle, 3U> m_handles{};
    std::array<bool, 3U> m_active{};
    std::array<size_t, 3U> m_lengths{};
    bool m_tx_zlp{false};
};
} // namespace iris::cdc::detail
