// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file host_stack.hpp
/// @brief USB 2.0 host enumerator and device table.
/// @note Frozen M3 surface: @ref host_stack_core / @ref host_stack own capacities; workers may
///       add private helpers under src/host/ but must not change these declarations without a DD.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/core/time.hpp"
#include "iris/host/bandwidth_scheduler.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_listener.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/monotonic_clock.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::host
{

/// @brief One class-driver registration slot (match by interface class triple; 0xFF wildcards).
struct class_driver_slot
{
    class_driver* driver{nullptr};  ///< Driver; nullptr marks free.
    uint8_t match_class{0xFFU};     ///< Required bInterfaceClass, or 0xFF = any.
    uint8_t match_sub_class{0xFFU}; ///< Required subclass, or 0xFF = any.
    uint8_t match_protocol{0xFFU};  ///< Required protocol, or 0xFF = any.
};

/// @brief Capacity-independent host enumerator; use @ref host_stack to own storage.
/// @note Single context. Enumeration uses the wall clock for debounce (≥100 ms) and reset
///       recovery; the sim advances by stepping, so tests may inject time via the clock.
/// @note USB-HOST-001: debounce, ≥10 ms reset (controller), first 8 device-descriptor bytes for
///       bMaxPacketSize0, SET_ADDRESS 1..127, GET configuration, SET_CONFIGURATION.
class host_stack_core
{
public:
    static constexpr size_t k_max_class_transfers = 32U; ///< In-flight class requests.
    static constexpr size_t k_max_devices = 16U;         ///< Eight root and eight downstream slots.
    static constexpr size_t k_max_events_per_poll = 64U;
    static constexpr core::timestamp_us k_attach_debounce_us = 100'000U; ///< USB-2.0 §7.1.7.3.
    static constexpr core::timestamp_us k_reset_recovery_us = 10'000U;   ///< ≥10 ms recovery.

    static constexpr core::timestamp_us k_reset_timeout_us = 500'000U;      ///< Bounded reset wait.
    static constexpr core::timestamp_us k_set_address_recovery_us = 2'000U; ///< USB-2.0 §9.2.6.3.

    // ── construction ─────────────────────────────────────────

    /// @brief Bind collaborators and caller-owned tables.
    /// @param controller Host controller; must outlive the stack.
    /// @param clock Monotonic clock for debounce and recovery.
    /// @param drivers Class-driver registration table.
    host_stack_core(pal::host_controller& controller, pal::monotonic_clock& clock,
                    std::span<class_driver_slot> drivers) noexcept;

    host_stack_core(const host_stack_core&) = delete;
    host_stack_core& operator=(const host_stack_core&) = delete;

    // ── lifecycle ────────────────────────────────────────────

    /// @brief Initialise the controller and power every root port.
    [[nodiscard]] core::error start() noexcept;

    /// @brief Tear down: unbind drivers and leave ports unpowered.
    [[nodiscard]] core::error stop() noexcept;

    /// @brief Set the per-port configuration power limit before starting.
    /// @param budget_ma Maximum milliamps available to each device.
    /// @return ok, invalid_argument for zero, or invalid_state while running.
    [[nodiscard]] core::error set_port_power_budget(uint16_t budget_ma) noexcept
    {
        if (m_started)
        {
            return core::error::invalid_state;
        }
        if (budget_ma == 0U)
        {
            return core::error::invalid_argument;
        }
        m_port_power_budget_ma = budget_ma;
        return core::error::ok;
    }

    /// @brief Install or clear the application listener.
    void set_listener(host_listener* listener) noexcept;

    /// @brief Register a class driver matching an interface class triple.
    [[nodiscard]] core::error register_class_driver(uint8_t match_class, uint8_t match_sub_class,
                                                    uint8_t match_protocol,
                                                    class_driver& driver) noexcept;

    /// @brief Drain controller events and advance enumeration state machines.
    [[nodiscard]] core::error poll() noexcept;

    /// @brief Access the shared bandwidth scheduler.
    [[nodiscard]] bandwidth_scheduler& scheduler() noexcept
    {
        return m_scheduler;
    }

    /// @brief Address assigned on @p root_port, or 0 if none.
    [[nodiscard]] uint8_t address_on_port(uint8_t root_port) const noexcept;

    /// @brief Attach state for @p root_port.
    [[nodiscard]] device_attach_state state_on_port(uint8_t root_port) const noexcept;

    // ── class transfers and hub attachment ─────────────────────

    /// @brief Submit a request and route its completion to owner.
    /// @param owner Driver that must outlive completion.
    /// @param request Caller-owned setup and buffers, retained until completion.
    /// @return Controller handle or submission/capacity error.
    [[nodiscard]] core::result<pal::hcd_transfer_handle>
    submit_class_transfer(class_driver& owner, const pal::hcd_transfer_request& request) noexcept;
    /// @brief Cancel a class request; its completion still returns buffer ownership.
    /// @param handle Previously submitted handle.
    /// @return Controller result, or not_found.
    [[nodiscard]] core::error cancel_class_transfer(pal::hcd_transfer_handle handle) noexcept;
    /// @brief Enumerate a downstream device whose hub port has completed reset.
    /// @param root_port Physical root port.
    /// @param hub_address Parent hub address.
    /// @param hub_port One-based downstream port.
    /// @param speed Negotiated downstream speed.
    /// @return ok or validation/capacity error.
    [[nodiscard]] core::error attach_hub_device(uint8_t root_port, uint8_t hub_address,
                                                uint8_t hub_port, usb::speed speed) noexcept;
    /// @brief Detach a downstream device and cancel its requests.
    /// @param hub_address Parent hub address.
    /// @param hub_port One-based downstream port.
    /// @return ok if detached, not_found if absent.
    [[nodiscard]] core::error detach_hub_device(uint8_t hub_address, uint8_t hub_port) noexcept;
    /// @brief Return the address on a hub port, or zero if absent.
    /// @param hub_address Parent hub address.
    /// @param hub_port One-based downstream port.
    /// @return Assigned address, or zero.
    [[nodiscard]] uint8_t address_on_hub_port(uint8_t hub_address, uint8_t hub_port) const noexcept;

private:
    static constexpr size_t k_max_ports = 8U;
    static constexpr size_t k_ep0_scratch = 512U;

    enum class enum_phase : uint8_t
    {
        idle,
        debounce,
        resetting,
        reset_recovery,
        get_device_partial,
        set_address,
        set_address_recovery,
        draining,
        get_device_full,
        get_config,
        set_config,
        configured,
    };

    struct bound_driver
    {
        class_driver* driver{nullptr};
        interface_binding binding{};
    };

    struct port_slot
    {
        enum_phase phase{enum_phase::idle};
        device_attach_state state{device_attach_state::detached};
        usb::speed speed{usb::speed::full};
        uint8_t address{0U};
        uint8_t root_port{0U};
        uint8_t hub_address{0U};
        uint8_t hub_port{0U};
        pal::hcd_split_route split{};
        uint8_t ep0_mps{8U};
        uint8_t configuration_value{0U};
        core::timestamp_us phase_deadline{0U};
        pal::hcd_transfer_handle pending{};
        bool transfer_inflight{false};
        bool reconnect_pending{false};
        usb::setup_packet setup{};
        std::array<uint8_t, k_ep0_scratch> buffer{};
        uint16_t config_total_length{0U};
        uint8_t next_iface{0U};
        uint8_t iface_count{0U};
        std::array<bound_driver, 16U> bindings{};
        size_t binding_count{0U};
    };

    void on_port_event(const pal::hcd_event& event) noexcept;
    void on_transfer_event(const pal::hcd_event& event) noexcept;
    void advance_port(uint8_t port_index) noexcept;
    [[nodiscard]] core::error submit_control(port_slot& slot, uint8_t port, bool in,
                                             std::span<uint8_t> data) noexcept;
    void submit_or_fail(port_slot& slot, uint8_t port, bool in, std::span<uint8_t> data) noexcept;
    void fail_port(uint8_t port_index, core::error reason) noexcept;
    void notify(uint8_t port, uint8_t address, device_attach_state state,
                usb::speed speed) noexcept;
    [[nodiscard]] uint8_t allocate_address() noexcept;
    void unbind_port(port_slot& slot) noexcept;
    [[nodiscard]] static uint8_t port_index(uint8_t root_port) noexcept;

    pal::host_controller& m_controller;
    pal::monotonic_clock& m_clock;
    std::span<class_driver_slot> m_drivers;
    host_listener* m_listener{nullptr};
    bandwidth_scheduler m_scheduler{};
    struct class_transfer
    {
        class_driver* owner{nullptr};
        pal::hcd_transfer_handle handle{};
        uint8_t address{0U};
    };
    std::array<class_transfer, k_max_class_transfers> m_class_transfers{};
    std::array<port_slot, k_max_devices> m_ports{};
    std::array<bool, 128> m_address_used{};
    uint8_t m_addr0_port{0U};
    bool m_stopping{false};
    core::error m_error{core::error::ok};
    uint16_t m_port_power_budget_ma{500U};
    bool m_started{false};
    uint8_t m_root_ports{0U};
};

/// @brief Host stack owning class-driver table storage.
template <size_t MaxClassDrivers = 8U>
class host_stack : public host_stack_core
{
public:
    host_stack(pal::host_controller& controller, pal::monotonic_clock& clock) noexcept
        : host_stack_core(controller, clock, m_driver_storage)
    {
    }

    using host_stack_core::address_on_hub_port;
    using host_stack_core::address_on_port;
    using host_stack_core::attach_hub_device;
    using host_stack_core::cancel_class_transfer;
    using host_stack_core::detach_hub_device;
    using host_stack_core::poll;
    using host_stack_core::register_class_driver;
    using host_stack_core::scheduler;
    using host_stack_core::set_listener;
    using host_stack_core::set_port_power_budget;
    using host_stack_core::start;
    using host_stack_core::state_on_port;
    using host_stack_core::stop;
    using host_stack_core::submit_class_transfer;

private:
    std::array<class_driver_slot, MaxClassDrivers> m_driver_storage{};
};

} // namespace iris::host
