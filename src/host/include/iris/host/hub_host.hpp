// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file hub_host.hpp
/// @brief Bounded USB 2.0 hub class driver (USB-HUB-002).
#pragma once

#include "iris/host/host_stack.hpp"
#include "iris/host/hub.hpp"

#include <array>

namespace iris::host
{
/// @brief One hub instance; register for interface class 0x09.
/// @note Single stack context. Must outlive cancellation completion after unbinding.
class hub_host final : public class_driver
{
public:
    // ── construction ─────────────────────────────────────────

    /// @brief Bind to the host that dispatches this driver's completions.
    explicit hub_host(host_stack_core& host) noexcept
        : m_host(host)
    {
    }

    // ── class callbacks ──────────────────────────────────────

    /// @brief Discover the status endpoint and start hub descriptor/power requests.
    /// @param binding Hub interface and temporary configuration descriptor.
    /// @return ok or descriptor/submission error; one hub per driver instance.
    [[nodiscard]] core::error on_bound(const interface_binding& binding) noexcept override;
    /// @brief Cancel the outstanding request and detach all downstream devices.
    /// @param binding Interface being removed.
    void on_unbound(const interface_binding& binding) noexcept override;
    /// @brief Advance the hub request state machine after a transfer completes.
    /// @param handle Completed request.
    /// @param status Controller completion status.
    /// @param actual_length Bytes returned by the hub.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;
    /// @brief Last asynchronous failure, or ok.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_error;
    }

private:
    enum class phase : uint8_t
    {
        descriptor,
        power,
        poll,
        status,
        clear_connection,
        clear_reset,
        reset
    };
    [[nodiscard]] core::error control(usb::setup_packet setup, phase next) noexcept;
    [[nodiscard]] core::error submit(bool interrupt) noexcept;
    void next_change() noexcept;
    void handle_status() noexcept;
    void record(core::error error) noexcept;

    host_stack_core& m_host;
    interface_binding m_binding{};
    usb::endpoint_address m_endpoint{};
    uint16_t m_mps{0U};
    uint8_t m_interval{0U};
    uint8_t m_ports{0U};
    uint8_t m_port{0U};
    uint32_t m_changes{0U};
    port_status m_status{};
    usb::setup_packet m_setup{};
    std::array<uint8_t, 64U> m_buffer{};
    pal::hcd_transfer_handle m_pending{};
    phase m_phase{phase::descriptor};
    core::error m_error{core::error::ok};
    bool m_bound{false};
    bool m_inflight{false};
};
} // namespace iris::host
