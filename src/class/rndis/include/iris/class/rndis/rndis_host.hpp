// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rndis_host.hpp
/// @brief Bounded asynchronous RNDIS Ethernet host.
#pragma once

#include "iris/class/cdc/host_transport.hpp"
#include "iris/class/rndis/rndis.hpp"

namespace iris::rndis
{
/// @brief One RNDIS function connected directly to a network interface.
/// @note Single host polling context; collaborators and driver survive cancellation completion.
class rndis_host final : public host::class_driver
{
public:
    // ── construction ─────────────────────────────────────────
    /// @brief Wire the host dispatcher and Ethernet bridge.
    /// @param host Dispatcher that outlives this instance.
    /// @param net Frame source/sink that outlives this instance.
    rndis_host(host::host_stack_core& host, bridge::network_interface& net) noexcept
        : m_io(host, *this)
        , m_net(net)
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
    // ── ethernet operations ──────────────────────────────────
    /// @brief Whether bring-up has completed and the bridge link is up.
    [[nodiscard]] bool ready() const noexcept
    {
        return m_ready;
    }
    /// @brief Pull one bridge frame and submit it; busy leaves the bridge queue untouched.
    /// @return ok, busy, would_block, invalid_state, or bridge/submission error.
    [[nodiscard]] core::error poll_tx() noexcept;
    /// @brief Copy and submit one Ethernet frame (14..min(max_frame_bytes, 1514)).
    /// @param frame Frame without FCS; storage may be reused on return.
    /// @return ok, busy, invalid_state, invalid_length, or submission error.
    [[nodiscard]] core::error send_frame(std::span<const uint8_t> frame) noexcept;
    /// @brief Device station address obtained from OID_802_3_CURRENT_ADDRESS.
    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept
    {
        return m_mac;
    }
    /// @brief Maximum transfer advertised in INITIALIZE_CMPLT.
    [[nodiscard]] uint32_t max_transfer_size() const noexcept
    {
        return m_max_transfer;
    }

private:
    [[nodiscard]] core::error advance(uint32_t length) noexcept;
    [[nodiscard]] core::error receive(std::span<const uint8_t> bytes) noexcept;
    cdc::detail::host_transport m_io;
    bridge::network_interface& m_net;
    std::array<uint8_t, 1514U> m_frame{};
    uint8_t m_phase{0U};
    bool m_ready{false};
    std::array<uint8_t, 6U> m_mac{};
    uint32_t m_max_transfer{0U};
    uint32_t m_request_id{0U};
};
} // namespace iris::rndis
