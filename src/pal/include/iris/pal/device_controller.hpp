// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file device_controller.hpp
/// @brief Device-side USB controller (DCD) abstraction.
/// @note Frozen M1 contract. Implemented by register-level drivers (ChipIdea CI13xxx, Synopsys
///       DWC2), the USB/IP device adapter, and test mocks. The device stack above it is
///       hardware independent and never touches registers.

#pragma once

#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::pal
{

/// @brief Static description of one endpoint to open on the device controller.
struct dcd_endpoint_config
{
    usb::endpoint_address address{};                   ///< Endpoint number and direction.
    usb::transfer_type type{usb::transfer_type::bulk}; ///< Transfer type.
    uint16_t max_packet_size{0U};                      ///< wMaxPacketSize bits 10..0.
    uint8_t transactions_per_microframe{1U}; ///< 1..3, high-speed periodic only (Table 9-14).
    uint8_t interval{0U};                    ///< bInterval for periodic endpoints.
};

/// @brief Final status of a completed device-side transfer.
enum class transfer_status : uint8_t
{
    completed, ///< All requested bytes moved, or a short packet ended an OUT transfer.
    stalled,   ///< Endpoint halted during the transfer.
    cancelled, ///< Cancelled by close, flush, or bus reset.
    failed,    ///< Controller reported a bus or DMA error.
};

/// @brief Kinds of asynchronous event reported by a device controller.
enum class dcd_event_type : uint8_t
{
    bus_reset,         ///< Host drove reset; @ref dcd_event::bus_speed holds the negotiated speed.
    setup_received,    ///< SETUP data arrived on EP0; @ref dcd_event::setup holds it.
    transfer_complete, ///< A submitted transfer finished; see endpoint, status, actual_length.
    suspend,           ///< Bus idle for 3 ms (USB 2.0 §7.1.7.6).
    resume,            ///< Resume signalling detected.
    sof,               ///< Start of frame; @ref dcd_event::frame_number valid. Optional.
    vbus_changed,      ///< VBUS session changed; @ref dcd_event::vbus_present valid.
};

/// @brief One asynchronous event delivered by @ref device_controller::poll_event.
struct dcd_event
{
    dcd_event_type type{dcd_event_type::bus_reset};     ///< Event kind.
    usb::speed bus_speed{usb::speed::full};             ///< Valid for bus_reset.
    usb::setup_packet setup{};                          ///< Valid for setup_received.
    usb::endpoint_address endpoint{};                   ///< Valid for transfer_complete.
    transfer_status status{transfer_status::completed}; ///< Valid for transfer_complete.
    uint32_t actual_length{0U}; ///< Bytes moved; valid for transfer_complete.
    uint16_t frame_number{0U};  ///< Valid for sof.
    bool vbus_present{false};   ///< Valid for vbus_changed.
};

/// @brief Capabilities reported by a device controller.
struct dcd_capabilities
{
    usb::speed max_speed{usb::speed::full}; ///< Fastest speed the controller can negotiate.
    uint8_t endpoint_count{0U};             ///< Endpoint numbers supported, including EP0.
    bool remote_wakeup{false};              ///< Controller can signal remote wakeup.
    bool lpm{false};                        ///< Controller supports USB 2.0 LPM (L1).
};

/// @brief Device-side USB controller contract.
/// @note Threading: every method is called from the single stack context. Drivers that service
///       interrupts must queue events internally and return them from @ref poll_event; no
///       method here is ISR safe unless a driver documents otherwise.
/// @note Buffers passed to @ref submit_transfer are caller-owned and must stay valid and
///       unmodified until the matching transfer_complete event (or @ref close_endpoint).
/// @note Every submitted transfer produces exactly one transfer_complete event, including when it
///       is cancelled. Drivers must never drop a completion, because it returns buffer ownership.
/// @note A new SETUP aborts any pending EP0 Data or Status stage (USB 2.0 §5.5.5); the driver
///       completes those stages as cancelled before reporting setup_received.
/// @note Every method other than @ref init and @ref capabilities returns
///       @ref core::error::invalid_state when called before @ref init.
/// @note On bus reset the driver completes every pending transfer as cancelled, clears the
///       device address and all endpoint halts, and then reports bus_reset. Non-zero endpoints
///       stay open; the device stack closes them when it returns to the Default state
///       (USB 2.0 §9.1.1).
class device_controller
{
public:
    // ── lifecycle ────────────────────────────────────────────

    /// @brief Reset and initialise the controller with the bus detached.
    /// @return @ref core::error::ok or @ref core::error::io_error.
    [[nodiscard]] virtual core::error init() noexcept = 0;

    /// @brief Attach to the bus (enable the D+ / D- pull-up).
    /// @return @ref core::error::ok, @ref core::error::invalid_state if not initialised.
    [[nodiscard]] virtual core::error connect() noexcept = 0;

    /// @brief Detach from the bus. Pending transfers complete as cancelled.
    /// @return @ref core::error::ok or @ref core::error::invalid_state.
    [[nodiscard]] virtual core::error disconnect() noexcept = 0;

    /// @brief Report static capabilities.
    [[nodiscard]] virtual dcd_capabilities capabilities() const noexcept = 0;

    // ── addressing ───────────────────────────────────────────

    /// @brief Program the device address for a SET_ADDRESS request.
    /// @param address New address, 0..127.
    /// @return @ref core::error::ok or @ref core::error::invalid_argument.
    /// @note Called when SET_ADDRESS is received, before the status stage is submitted. The
    ///       driver must keep answering at the old address until that status stage completes
    ///       (USB 2.0 §9.4.6), by hardware deferral or by applying it on completion.
    [[nodiscard]] virtual core::error set_address(uint8_t address) noexcept = 0;

    // ── endpoints ────────────────────────────────────────────

    /// @brief Open (enable) a non-control endpoint. EP0 is always open after @ref init.
    /// @param config Endpoint description.
    /// @return @ref core::error::ok, @ref core::error::invalid_argument,
    ///         @ref core::error::table_full, or @ref core::error::already_exists.
    [[nodiscard]] virtual core::error open_endpoint(const dcd_endpoint_config& config) noexcept = 0;

    /// @brief Close an endpoint; any pending transfer completes as cancelled.
    /// @param address Endpoint to close.
    /// @return @ref core::error::ok or @ref core::error::not_found.
    [[nodiscard]] virtual core::error close_endpoint(usb::endpoint_address address) noexcept = 0;

    /// @brief Queue one transfer on an endpoint. At most one transfer per endpoint is pending.
    /// @param address Endpoint. Direction selects send (IN) or receive (OUT).
    /// @param buffer IN: bytes to send (may be empty for a zero-length packet).
    ///               OUT: receive space; the transfer ends when it is full or on a short packet.
    /// @return @ref core::error::ok, @ref core::error::busy, @ref core::error::not_found,
    ///         @ref core::error::stall, or @ref core::error::invalid_argument.
    [[nodiscard]] virtual core::error submit_transfer(usb::endpoint_address address,
                                                      std::span<uint8_t> buffer) noexcept = 0;

    /// @brief Set the halt feature on an endpoint (protocol STALL on EP0).
    /// @param address Endpoint to stall.
    /// @return @ref core::error::ok or @ref core::error::not_found.
    /// @note EP0 protocol stall clears automatically on the next SETUP (USB 2.0 §8.5.3.4).
    [[nodiscard]] virtual core::error stall_endpoint(usb::endpoint_address address) noexcept = 0;

    /// @brief Clear the halt feature and reset the data toggle to DATA0 (USB 2.0 §9.4.5).
    /// @param address Endpoint to clear.
    /// @return @ref core::error::ok or @ref core::error::not_found.
    [[nodiscard]] virtual core::error clear_stall(usb::endpoint_address address) noexcept = 0;

    // ── power ────────────────────────────────────────────────

    /// @brief Drive remote-wakeup resume signalling (USB 2.0 §7.1.7.7).
    /// @return @ref core::error::ok, @ref core::error::unsupported, or
    ///         @ref core::error::invalid_state when the bus is not suspended.
    [[nodiscard]] virtual core::error remote_wakeup() noexcept = 0;

    // ── test mode ────────────────────────────────────────────

    /// @brief Enter a high-speed test mode after SET_FEATURE(TEST_MODE) Status (USB 2.0 §9.4.9).
    /// @param selector Test selector (Table 9-7 / TEST_MODE ECN), from wIndex[15:8].
    /// @return @ref core::error::ok, @ref core::error::unsupported, or
    ///         @ref core::error::invalid_argument for an unknown selector.
    /// @note Default returns unsupported so mocks and simulators stay valid (DD-011). Controllers
    ///       that implement Test_J/K/SE0_NAK/Packet override this.
    [[nodiscard]] virtual core::error enter_test_mode(uint8_t /*selector*/) noexcept
    {
        return core::error::unsupported;
    }

    // ── events ───────────────────────────────────────────────

    /// @brief Non-blocking retrieval of the next controller event.
    /// @param[out] event Filled when an event is available.
    /// @return true if @p event was written, false if no event is pending.
    [[nodiscard]] virtual bool poll_event(dcd_event& event) noexcept = 0;

protected:
    ~device_controller() noexcept = default;
};

} // namespace iris::pal
