// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file device_stack.hpp
/// @brief USB 2.0 device stack: Chapter 9 state machine, control pipe, and request dispatch.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/ring_buffer.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/control_pipe.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_state.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::device
{

/// @brief Optional application hook for events the Chapter 9 layer does not consume itself.
/// @note Every method has a no-op default. Called from @ref device_stack_core::poll, and also
///       from @ref device_stack_core::start / @ref device_stack_core::stop for state changes.
/// @note DD-011: TEST_MODE policy veto and optional application notification live here;
///       hardware entry is `device_controller::enter_test_mode`. DD-012: non-EP0 completions
///       and halt-cleared notifications go to the owning @ref control_handler first; this
///       listener remains a compatibility fallback.
class device_listener
{
public:
    // ── notifications ────────────────────────────────────────

    /// @brief The visible device state changed (USB 2.0 §9.1.1).
    /// @param state New state.
    virtual void on_state_changed(device_state /*state*/) noexcept {}

    /// @brief A transfer on a non-zero endpoint completed; returns buffer ownership (DD-009).
    /// @param event The transfer_complete event as reported by the controller.
    /// @note Compatibility fallback after the owning @ref control_handler (DD-012).
    virtual void on_transfer_complete(const pal::dcd_event& /*event*/) noexcept {}

    /// @brief Start of frame.
    /// @param frame_number Frame number reported by the controller.
    virtual void on_sof(uint16_t /*frame_number*/) noexcept {}

    /// @brief CLEAR_FEATURE(ENDPOINT_HALT) reset an endpoint's halt and data toggle (§9.4.5).
    /// @param address Endpoint whose halt was cleared.
    /// @note Compatibility fallback after the owning @ref control_handler (DD-012).
    virtual void on_endpoint_halt_cleared(usb::endpoint_address /*address*/) noexcept {}

    // ── test mode ────────────────────────────────────────────

    /// @brief Report whether SET_FEATURE(TEST_MODE) with @p selector can be honoured.
    /// @param selector Test selector (Table 9-7 / TEST_MODE ECN), from wIndex[15:8].
    /// @return true to accept the request; false makes the stack STALL it.
    /// @note Policy veto only; hardware entry is `device_controller::enter_test_mode` (DD-011).
    [[nodiscard]] virtual bool test_mode_supported(uint8_t /*selector*/) const noexcept
    {
        return false;
    }

    /// @brief Put the upstream port into test mode; called after the Status stage (§9.4.9).
    /// @param selector Accepted test selector.
    /// @note Optional application notification after controller entry (DD-011).
    virtual void enter_test_mode(uint8_t /*selector*/) noexcept {}

protected:
    ~device_listener() noexcept = default;
};

/// @brief One entry of the interface handler table.
struct interface_handler_slot
{
    control_handler* handler{nullptr}; ///< Owning handler; nullptr marks a free slot.
    uint8_t interface_number{0U};      ///< bInterfaceNumber served by @ref handler.
};

/// @brief Capacity-independent device stack engine; use @ref device_stack to own storage.
/// @note Single context: every method, including @ref poll, must be called from the same
///       thread or loop. Nothing here is ISR safe.
/// @note Policy where USB 2.0 leaves behaviour "not specified" (§9.4.x): the Default state
///       answers like the Address state for GET_STATUS, GET_CONFIGURATION, CLEAR_FEATURE, and
///       SET_FEATURE; SET_CONFIGURATION, GET/SET_INTERFACE, and SYNCH_FRAME STALL in the Default
///       state; SET_ADDRESS STALLs in the Configured state; and any request whose fields do not
///       match Table 9-3 STALLs.
class device_stack_core
{
public:
    static constexpr size_t k_endpoint_slots = 32U;      ///< 16 endpoint numbers x 2 directions.
    static constexpr size_t k_max_events_per_poll = 64U; ///< Bound on events drained per poll.
    static constexpr uint16_t k_default_ep0_max_packet_size = 64U; ///< Used when unreadable.

    // ── construction ─────────────────────────────────────────

    /// @brief Bind the engine to its collaborators and caller-owned storage.
    /// @param controller Device controller; must outlive the stack.
    /// @param descriptors Descriptor source; must outlive the stack.
    /// @param handler_slots Interface handler table storage.
    /// @param alternate_settings One byte per supported interface number.
    /// @param ep0_buffer EP0 data stage buffer.
    device_stack_core(pal::device_controller& controller, const descriptor_provider& descriptors,
                      std::span<interface_handler_slot> handler_slots,
                      std::span<uint8_t> alternate_settings,
                      std::span<uint8_t> ep0_buffer) noexcept;

    device_stack_core(const device_stack_core&) = delete;
    device_stack_core& operator=(const device_stack_core&) = delete;
    device_stack_core(device_stack_core&&) = delete;
    device_stack_core& operator=(device_stack_core&&) = delete;

    // ── lifecycle ────────────────────────────────────────────

    /// @brief Initialise the controller and attach to the bus (enter Attached).
    /// @return @ref core::error::ok, @ref core::error::invalid_state when already started, or
    ///         the controller's error.
    [[nodiscard]] core::error start() noexcept;

    /// @brief Close every non-zero endpoint and detach from the bus (enter Detached).
    /// @return @ref core::error::ok, @ref core::error::invalid_state when not started, or the
    ///         first controller error.
    /// @note Pending EP0 completions are still consumed by later @ref poll calls.
    [[nodiscard]] core::error stop() noexcept;

    // ── registration ─────────────────────────────────────────

    /// @brief Route class, vendor, and unhandled standard requests for an interface.
    /// @param interface_number bInterfaceNumber (wIndex[7:0] of interface requests).
    /// @param handler Handler; must outlive the stack. May own several interfaces.
    /// @return @ref core::error::ok, @ref core::error::already_exists, or
    ///         @ref core::error::table_full.
    [[nodiscard]] core::error register_interface_handler(uint8_t interface_number,
                                                         control_handler& handler) noexcept;

    /// @brief Route class and vendor requests whose recipient is the device.
    /// @param handler Handler; must outlive the stack.
    /// @return @ref core::error::ok or @ref core::error::already_exists.
    [[nodiscard]] core::error register_device_handler(control_handler& handler) noexcept;

    /// @brief Install or remove (nullptr) the application listener.
    /// @param listener Listener; must outlive the stack or be removed first.
    void set_listener(device_listener* listener) noexcept;

    struct queued_event
    {
        pal::dcd_event event{};
        control_handler* owner{nullptr};
        device_listener* listener{nullptr};
        bool completion{false};
    };
    core::ring_buffer<queued_event, 512U> m_closed_events{};
    bool m_close_barrier{false};
    void capture_close_events() noexcept;

    // ── events ───────────────────────────────────────────────

    /// @brief Drain up to @ref k_max_events_per_poll controller events and act on them.
    /// @return @ref core::error::ok, or the first controller error raised while reacting.
    ///         Request Errors are answered with STALL and are not errors here.
    [[nodiscard]] core::error poll() noexcept;

    // ── power ────────────────────────────────────────────────

    /// @brief Signal remote wakeup from the Suspended state (§9.1.1.6, §7.1.7.7).
    /// @return @ref core::error::ok, @ref core::error::invalid_state when not suspended,
    ///         @ref core::error::unsupported when the host has not enabled
    ///         DEVICE_REMOTE_WAKEUP, or the controller's error.
    [[nodiscard]] core::error request_remote_wakeup() noexcept;

    // ── endpoints ────────────────────────────────────────────

    /// @brief Set the Halt feature on an open non-zero endpoint (functional stall).
    /// @param address Endpoint opened by the current configuration.
    /// @return @ref core::error::ok, @ref core::error::not_found, or the controller's error.
    /// @note Class drivers halt endpoints here, not on the controller, so GET_STATUS reports it.
    [[nodiscard]] core::error halt_endpoint(usb::endpoint_address address) noexcept;

    /// @brief Clear the Halt feature and reset the data toggle on an open non-zero endpoint.
    /// @param address Endpoint opened by the current configuration.
    /// @return @ref core::error::ok, @ref core::error::not_found, or the controller's error.
    [[nodiscard]] core::error clear_endpoint_halt(usb::endpoint_address address) noexcept;

    /// @brief Report the Halt feature of an open non-zero endpoint.
    /// @param address Endpoint to query.
    /// @return The halt state, or @ref core::error::not_found.
    [[nodiscard]] core::result<bool> endpoint_halted(usb::endpoint_address address) const noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Return the visible device state.
    [[nodiscard]] device_state state() const noexcept;

    /// @brief Return the address committed by the last completed SET_ADDRESS (0 by default).
    [[nodiscard]] uint8_t address() const noexcept
    {
        return m_address;
    }

    /// @brief Return the current bConfigurationValue (0 when not configured).
    [[nodiscard]] uint8_t configuration() const noexcept
    {
        return m_configuration;
    }

    /// @brief Return the speed negotiated at the last bus reset.
    [[nodiscard]] usb::speed bus_speed() const noexcept
    {
        return m_speed;
    }

    /// @brief Return true when the host enabled DEVICE_REMOTE_WAKEUP.
    [[nodiscard]] bool remote_wakeup_enabled() const noexcept
    {
        return m_remote_wakeup_enabled;
    }

    /// @brief Return bMaxPacketSize0 in use since the last bus reset.
    [[nodiscard]] uint16_t ep0_max_packet_size() const noexcept
    {
        return m_ep0_max_packet_size;
    }

    /// @brief Return the selected alternate setting of an interface.
    /// @param interface_number bInterfaceNumber.
    /// @return The alternate setting, or @ref core::error::not_configured /
    ///         @ref core::error::not_found.
    [[nodiscard]] core::result<uint8_t> alternate_setting(uint8_t interface_number) const noexcept;

    /// @brief Return the control pipe (for inspection).
    [[nodiscard]] const control_pipe& pipe() const noexcept
    {
        return m_pipe;
    }

protected:
    ~device_stack_core() noexcept = default;

private:
    enum class post_status_action : uint8_t
    {
        none,
        set_address,
        test_mode,
    };

    struct endpoint_slot
    {
        bool open{false};
        bool halted{false};
        bool quarantined{false};
        uint8_t interface_number{0U};
    };

    // ── events ───────────────────────────────────────────────
    void handle_event(const pal::dcd_event& event) noexcept;
    void on_bus_reset(usb::speed bus_speed) noexcept;
    void on_vbus_changed(bool present) noexcept;
    void on_suspend() noexcept;
    void on_resume() noexcept;
    void on_transfer_complete(const pal::dcd_event& event) noexcept;
    void on_setup(const usb::setup_packet& setup) noexcept;
    void on_write_data(std::span<uint8_t> data) noexcept;
    void on_status_complete() noexcept;
    void stall_pipe() noexcept;

    // ── state ────────────────────────────────────────────────
    void set_state(device_state state) noexcept;
    void set_suspended(bool suspended) noexcept;
    void notify_state(device_state before) noexcept;
    void deconfigure(device_state next) noexcept;
    void drop_configuration(bool notify_handlers) noexcept;
    void notify_configuration(uint8_t configuration_value) noexcept;
    [[nodiscard]] size_t
    interface_handler_owner_count(const control_handler* handler) const noexcept;
    [[nodiscard]] uint16_t read_ep0_max_packet_size() const noexcept;
    void note(core::error err) noexcept;

    // ── endpoint table ───────────────────────────────────────
    [[nodiscard]] static size_t slot_index(usb::endpoint_address address) noexcept;
    [[nodiscard]] endpoint_slot* open_slot(usb::endpoint_address address) noexcept;
    [[nodiscard]] const endpoint_slot* open_slot(usb::endpoint_address address) const noexcept;
    [[nodiscard]] core::error open_interface(uint8_t interface_number,
                                             uint8_t alternate_setting) noexcept;
    void close_interface(uint8_t interface_number) noexcept;
    void close_all_endpoints() noexcept;
    void close_slot(size_t index) noexcept;

    // ── routing (ch9_handler.cpp) ────────────────────────────
    [[nodiscard]] core::result<size_t> dispatch(const usb::setup_packet& setup,
                                                std::span<uint8_t> data) noexcept;
    [[nodiscard]] bool routes_to_handler(const usb::setup_packet& setup) const noexcept;
    [[nodiscard]] control_handler* find_handler(const usb::setup_packet& setup) const noexcept;
    [[nodiscard]] control_handler* interface_handler(uint8_t interface_number) const noexcept;
    [[nodiscard]] bool interface_exists(uint16_t w_index) const noexcept;

    // ── standard requests (ch9_handler.cpp) ──────────────────
    [[nodiscard]] core::result<size_t> standard_request(const usb::setup_packet& setup,
                                                        std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> get_status(const usb::setup_packet& setup,
                                                  std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::error change_feature(const usb::setup_packet& setup, bool set) noexcept;
    [[nodiscard]] core::error change_device_feature(const usb::setup_packet& setup,
                                                    bool set) noexcept;
    [[nodiscard]] core::error change_endpoint_feature(const usb::setup_packet& setup,
                                                      bool set) noexcept;
    [[nodiscard]] core::error set_address(const usb::setup_packet& setup) noexcept;
    [[nodiscard]] core::result<size_t> get_descriptor(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> get_configuration(const usb::setup_packet& setup,
                                                         std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::error set_configuration(const usb::setup_packet& setup) noexcept;
    [[nodiscard]] core::result<size_t> get_interface(const usb::setup_packet& setup,
                                                     std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::error set_interface(const usb::setup_packet& setup) noexcept;
    [[nodiscard]] bool other_speed_allowed() const noexcept;
    [[nodiscard]] bool endpoint_exists(usb::endpoint_address address) const noexcept;

    pal::device_controller& m_controller;
    const descriptor_provider& m_descriptors;
    std::span<interface_handler_slot> m_handler_slots;
    std::span<uint8_t> m_alternate_settings;
    control_pipe m_pipe;
    std::array<endpoint_slot, k_endpoint_slots> m_endpoints{};
    control_handler* m_device_handler{nullptr};
    control_handler* m_write_handler{nullptr};
    device_listener* m_listener{nullptr};
    usb::setup_packet m_setup{};
    core::error m_poll_error{core::error::ok};
    device_state m_state{device_state::detached};
    usb::speed m_speed{usb::speed::full};
    post_status_action m_post_status{post_status_action::none};
    uint16_t m_ep0_max_packet_size{k_default_ep0_max_packet_size};
    uint8_t m_post_status_value{0U};
    uint8_t m_address{0U};
    uint8_t m_configuration{0U};
    uint8_t m_interface_count{0U};
    bool m_suspended{false};
    bool m_remote_wakeup_enabled{false};
};

namespace detail
{

/// @brief Fixed storage for @ref device_stack, constructed before the engine that uses it.
/// @tparam MaxInterfaceHandlers Interface handler table entries.
/// @tparam MaxInterfaces Highest interface count per configuration.
/// @tparam Ep0BufferSize EP0 Data stage capacity in bytes.
template <size_t MaxInterfaceHandlers, size_t MaxInterfaces, size_t Ep0BufferSize>
struct device_stack_storage
{
    std::array<interface_handler_slot, MaxInterfaceHandlers> handler_slots{}; ///< Handlers.
    std::array<uint8_t, MaxInterfaces> alternate_settings{}; ///< Alternate per interface.
    std::array<uint8_t, Ep0BufferSize> ep0_buffer{};         ///< EP0 Data stage buffer.
};

} // namespace detail

/// @brief Caller-owned USB device stack with compile-time capacities and no heap.
/// @tparam MaxInterfaceHandlers Interface handler registrations (1..255).
/// @tparam MaxInterfaces Interfaces a configuration may declare (1..256); larger
///         configurations are refused with a STALL.
/// @tparam Ep0BufferSize EP0 buffer in bytes (64..65535). Control writes longer than this, and
///         control reads whose answer would be cut by it, are refused with a STALL.
template <size_t MaxInterfaceHandlers = 8U, size_t MaxInterfaces = 8U, size_t Ep0BufferSize = 256U>
class device_stack final
    : private detail::device_stack_storage<MaxInterfaceHandlers, MaxInterfaces, Ep0BufferSize>,
      public device_stack_core
{
public:
    static_assert(MaxInterfaceHandlers >= 1U && MaxInterfaceHandlers <= 255U,
                  "MaxInterfaceHandlers must be 1..255");
    static_assert(MaxInterfaces >= 1U && MaxInterfaces <= 256U,
                  "MaxInterfaces must be 1..256 (bInterfaceNumber is one byte)");
    // USB 2.0 §5.5.3: EP0 packets reach 64 bytes; wLength is 16 bits (Table 9-2).
    static_assert(Ep0BufferSize >= 64U && Ep0BufferSize <= 65535U,
                  "Ep0BufferSize must be 64..65535");

    static constexpr size_t k_max_interface_handlers = MaxInterfaceHandlers; ///< Handlers.
    static constexpr size_t k_max_interfaces = MaxInterfaces;                ///< Interfaces.
    static constexpr size_t k_ep0_buffer_size = Ep0BufferSize;               ///< EP0 bytes.

    // ── construction ─────────────────────────────────────────

    /// @brief Create a stopped stack.
    /// @param controller Device controller; must outlive the stack.
    /// @param descriptors Descriptor source; must outlive the stack.
    device_stack(pal::device_controller& controller,
                 const descriptor_provider& descriptors) noexcept
        : storage()
        , device_stack_core(controller, descriptors, this->handler_slots, this->alternate_settings,
                            this->ep0_buffer)
    {
    }

    ~device_stack() noexcept = default;

    device_stack(const device_stack&) = delete;
    device_stack& operator=(const device_stack&) = delete;
    device_stack(device_stack&&) = delete;
    device_stack& operator=(device_stack&&) = delete;

private:
    using storage =
        detail::device_stack_storage<MaxInterfaceHandlers, MaxInterfaces, Ep0BufferSize>;
};

} // namespace iris::device
