// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file host_controller.hpp
/// @brief Host-side USB controller (HCD) abstraction.
/// @note Frozen M1 contract. Implemented by register-level drivers (EHCI-compatible ChipIdea,
///       Synopsys DWC2 host channels), the USB/IP client adapter, and test mocks.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::pal
{

/// @brief Opaque handle identifying a submitted host transfer.
struct hcd_transfer_handle
{
    uint16_t value{0U}; ///< Driver-defined slot identifier.

    /// @brief Equality on the slot identifier.
    [[nodiscard]] constexpr bool operator==(const hcd_transfer_handle&) const noexcept = default;
};

/// @brief Route to a full/low-speed device behind a high-speed hub (USB 2.0 §11.14).
struct hcd_split_route
{
    uint8_t hub_address{0U}; ///< Address of the high-speed hub owning the TT; 0 = no split.
    uint8_t hub_port{0U};    ///< Downstream port number on that hub.
};

/// @brief One transfer request handed to the host controller.
/// @note @ref setup and @ref buffer are caller-owned and must remain valid until completion.
struct hcd_transfer_request
{
    uint8_t device_address{0U};                           ///< 0..127.
    usb::endpoint_address endpoint{};                     ///< Endpoint number and direction.
    usb::transfer_type type{usb::transfer_type::control}; ///< Transfer type.
    usb::speed device_speed{usb::speed::full};            ///< Speed of the target device.
    uint16_t max_packet_size{0U};                         ///< wMaxPacketSize bits 10..0.
    uint8_t transactions_per_microframe{1U}; ///< 1..3, high-speed periodic only (Table 9-14).
    uint8_t root_port{0U};                   ///< 1-based root port the device sits behind.
    uint8_t interval{0U};                    ///< Periodic polling interval (bInterval).
    hcd_split_route split{};                 ///< Transaction-translator route, if any.
    const usb::setup_packet* setup{nullptr}; ///< Control transfers only; else nullptr.
    std::span<uint8_t> buffer{};             ///< Data stage / payload.
};

/// @brief Final status of a completed host transfer.
enum class hcd_transfer_status : uint8_t
{
    completed,         ///< Finished; a short IN packet also completes.
    stalled,           ///< Endpoint returned STALL.
    cancelled,         ///< Cancelled by @ref host_controller::cancel_transfer or disconnect.
    timeout,           ///< No response within the controller's retry budget.
    crc_error,         ///< CRC failure after retries.
    babble,            ///< Device sent more data than expected.
    data_toggle_error, ///< DATA0/DATA1 mismatch after retries.
    failed,            ///< Other controller error.
};

/// @brief Kinds of asynchronous event reported by a host controller.
enum class hcd_event_type : uint8_t
{
    port_connected,      ///< Device attach detected on a root port.
    port_disconnected,   ///< Device detach on a root port.
    port_reset_complete, ///< Port reset finished; @ref hcd_event::device_speed valid.
    port_overcurrent,    ///< Over-current condition on a root port.
    transfer_complete,   ///< A submitted transfer finished.
};

/// @brief One asynchronous event delivered by @ref host_controller::poll_event.
struct hcd_event
{
    hcd_event_type type{hcd_event_type::port_connected};        ///< Event kind.
    uint8_t port{0U};                                           ///< 1-based root port number.
    usb::speed device_speed{usb::speed::full};                  ///< Valid for port_reset_complete.
    hcd_transfer_handle handle{};                               ///< Valid for transfer_complete.
    hcd_transfer_status status{hcd_transfer_status::completed}; ///< Valid for transfer_complete.
    uint32_t actual_length{0U}; ///< Data-stage bytes moved; valid for transfer_complete.
};

/// @brief Capabilities reported by a host controller.
struct hcd_capabilities
{
    usb::speed max_speed{usb::speed::full}; ///< Fastest root-port speed.
    uint8_t root_port_count{0U};            ///< Number of root ports.
    uint16_t max_pending_transfers{0U};     ///< Concurrent transfer slots.
    bool split_transactions{false};         ///< Can address devices behind a TT.
};

/// @brief Host-side USB controller contract.
/// @note Threading: every method is called from the single stack context; drivers queue
///       interrupt-sourced work and return it from @ref poll_event.
/// @note Every pending transfer produces exactly one transfer_complete event, including when it
///       is cancelled or its root port disconnects (status cancelled). Drivers must never drop a
///       completion, because it is what returns buffer ownership to the caller.
class host_controller
{
public:
    // ── lifecycle ────────────────────────────────────────────

    /// @brief Reset and initialise the controller with root ports unpowered.
    /// @return @ref core::error::ok or @ref core::error::io_error.
    [[nodiscard]] virtual core::error init() noexcept = 0;

    /// @brief Report static capabilities.
    [[nodiscard]] virtual hcd_capabilities capabilities() const noexcept = 0;

    // ── root ports ───────────────────────────────────────────

    /// @brief Switch VBUS power on a root port.
    /// @param port 1-based root port number.
    /// @param on true to power the port.
    /// @return @ref core::error::ok, @ref core::error::not_found, or @ref core::error::io_error.
    [[nodiscard]] virtual core::error set_port_power(uint8_t port, bool on) noexcept = 0;

    /// @brief Start driving reset on a root port (USB 2.0 §7.1.7.5). Completion is reported by a
    ///        port_reset_complete event carrying the negotiated speed.
    /// @param port 1-based root port number.
    /// @return @ref core::error::ok, @ref core::error::not_found, or
    ///         @ref core::error::disconnected.
    [[nodiscard]] virtual core::error reset_port(uint8_t port) noexcept = 0;

    // ── transfers ────────────────────────────────────────────

    /// @brief Queue a transfer.
    /// @param request Transfer description; referenced memory must outlive completion.
    /// @return A handle, or @ref core::error::no_buffer, @ref core::error::invalid_argument,
    ///         @ref core::error::bandwidth_exceeded, or @ref core::error::invalid_state before
    ///         @ref init.
    /// @note Several transfers may be queued on one endpoint; they complete in submission
    ///       order. Drivers that cannot queue return @ref core::error::busy.
    [[nodiscard]] virtual core::result<hcd_transfer_handle>
    submit_transfer(const hcd_transfer_request& request) noexcept = 0;

    /// @brief Cancel a pending transfer; it completes with status cancelled.
    /// @param handle Handle returned by @ref submit_transfer.
    /// @return @ref core::error::ok or @ref core::error::not_found.
    [[nodiscard]] virtual core::error cancel_transfer(hcd_transfer_handle handle) noexcept = 0;

    /// @brief Return the current (micro)frame number for scheduling.
    [[nodiscard]] virtual uint16_t frame_number() const noexcept = 0;

    // ── events ───────────────────────────────────────────────

    /// @brief Non-blocking retrieval of the next controller event.
    /// @param[out] event Filled when an event is available.
    /// @return true if @p event was written, false if no event is pending.
    [[nodiscard]] virtual bool poll_event(hcd_event& event) noexcept = 0;

protected:
    ~host_controller() noexcept = default;
};

} // namespace iris::pal
