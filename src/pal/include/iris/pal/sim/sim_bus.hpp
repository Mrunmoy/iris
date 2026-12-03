// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file sim_bus.hpp
/// @brief Deterministic, allocation-free, transfer-level USB bus and its controllers.

#pragma once

#include "iris/core/ring_buffer.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/setup_packet.hpp"

#include <algorithm>
#include <array>
#include <cassert>
#include <limits>

namespace iris::pal::sim
{

/// @brief One root port wired to one device; progress requires explicit stepping.
/// @tparam EndpointCapacity Endpoint numbers including EP0, in both directions (1..16).
/// @tparam TransferCapacity Maximum simultaneous host requests (1..65534).
/// @tparam EventCapacity Power-of-two capacity of each controller event FIFO.
/// @note Single-context use only. Buffers remain caller-owned until completion is polled.
///       One packet (one frame payload for isochronous) per active pipe per step.
///       Electrical timing, bandwidth accounting,
///       split transactions and high-bandwidth interrupt pipes are omitted.
///       A busy pipe refuses additional host requests (DD-006). Event backpressure is explicit.
template <size_t EndpointCapacity = 16U, size_t TransferCapacity = 16U, size_t EventCapacity = 64U>
class sim_bus
{
private:
    enum class stage : uint8_t
    {
        setup,
        data,
        status
    };
    struct endpoint
    {
        dcd_endpoint_config config{};
        std::span<uint8_t> buffer{};
        size_t actual{0U};
        bool open{false};
        bool pending{false};
        bool halted{false};
        bool device_toggle{false};
        bool host_toggle{false};
    };
    struct transfer
    {
        hcd_transfer_request request{};
        hcd_transfer_handle handle{};
        size_t actual{0U};
        size_t retries{0U};
        stage phase{stage::setup};
        bool pending{false};
        bool corrupt{false};
    };

public:
    /// @brief Device controller owned by its enclosing bus; use through device().
    class sim_device_controller final : public device_controller
    {
    public:
        // ── lifecycle ────────────────────────────────────────────
        /// @brief Initialise detached with both EP0 directions open; cancel pending buffers.
        /// @return ok. Existing completion events are retained.
        [[nodiscard]] core::error init() noexcept override
        {
            m_bus.cancel_device();
            m_bus.m_endpoints = {};
            for (size_t i = 0U; i < 2U; ++i)
            {
                endpoint& ep = m_bus.m_endpoints[i];
                ep.open = true;
                ep.config.address =
                    usb::endpoint_address{0U, i == 0U ? usb::direction::out : usb::direction::in};
                ep.config.type = usb::transfer_type::control;
                ep.config.max_packet_size = m_bus.m_device_speed == usb::speed::low ? 8U : 64U;
            }
            m_bus.m_address = 0U;
            m_bus.m_address_pending = false;
            m_bus.m_connected = false;
            m_bus.m_device_initialised = true;
            return core::error::ok;
        }
        /// @brief Request attachment; visible to the host on the next step with power enabled.
        /// @return ok or invalid_state before init or when already connected.
        [[nodiscard]] core::error connect() noexcept override
        {
            if (!m_bus.m_device_initialised || m_bus.m_connected)
            {
                return core::error::invalid_state;
            }
            m_bus.m_connected = true;
            return core::error::ok;
        }
        /// @brief Detach and cancel device buffers; host observes detach on the next step.
        /// @return ok or invalid_state before init or when detached.
        [[nodiscard]] core::error disconnect() noexcept override
        {
            if (!m_bus.m_device_initialised || !m_bus.m_connected)
            {
                return core::error::invalid_state;
            }
            m_bus.cancel_device();
            m_bus.m_address_pending = false;
            m_bus.m_connected = false;
            return core::error::ok;
        }
        /// @brief Return configured speed and endpoint capacity; remote wakeup is unsupported.
        /// @return Controller capabilities, available before init.
        [[nodiscard]] dcd_capabilities capabilities() const noexcept override
        {
            return {m_bus.m_device_speed, static_cast<uint8_t>(EndpointCapacity), false, false};
        }
        // ── addressing ───────────────────────────────────────────
        /// @brief Defer address programming until a successful control status stage.
        /// @param address New address (0..127).
        /// @return ok, invalid_state before init, or invalid_argument.
        [[nodiscard]] core::error set_address(uint8_t address) noexcept override
        {
            if (!m_bus.m_device_initialised)
            {
                return core::error::invalid_state;
            }
            if (address > usb::k_max_device_address)
            {
                return core::error::invalid_argument;
            }
            m_bus.m_next_address = address;
            m_bus.m_address_pending = true;
            return core::error::ok;
        }
        /// @brief Inspect the currently effective address.
        /// @return Address, initially zero.
        [[nodiscard]] uint8_t address() const noexcept
        {
            return m_bus.m_address;
        }
        // ── endpoints ────────────────────────────────────────────
        /// @brief Open a bulk or single-transaction interrupt endpoint, with DATA0 toggles.
        /// @param config Endpoint configuration; EP0 is already open after init.
        /// @return ok, invalid_state, invalid_argument, unsupported, or already_exists.
        [[nodiscard]] core::error open_endpoint(const dcd_endpoint_config& config) noexcept override
        {
            if (!m_bus.m_device_initialised)
            {
                return core::error::invalid_state;
            }
            if (!m_bus.valid(config.address) || config.max_packet_size == 0U ||
                config.max_packet_size > 1024U)
            {
                return core::error::invalid_argument;
            }
            endpoint& ep = m_bus.m_endpoints[index(config.address)];
            if (ep.open)
            {
                return core::error::already_exists;
            }
            if (config.type == usb::transfer_type::control)
            {
                return core::error::invalid_argument;
            }
            if (config.type != usb::transfer_type::bulk &&
                config.type != usb::transfer_type::interrupt &&
                config.type != usb::transfer_type::isochronous)
            {
                return core::error::unsupported;
            }
            if (config.type == usb::transfer_type::isochronous &&
                !valid_iso(m_bus.negotiated_speed(), config.max_packet_size,
                           config.transactions_per_microframe))
            {
                return core::error::invalid_argument;
            }
            if (config.type != usb::transfer_type::isochronous &&
                config.transactions_per_microframe != 1U)
            {
                return core::error::unsupported;
            }
            ep = {};
            ep.config = config;
            ep.open = true;
            return core::error::ok;
        }
        /// @brief Close a nonzero endpoint and cancel its pending buffer.
        /// @param address Endpoint to close.
        /// @return ok, invalid_state, not_found, or invalid_argument for EP0.
        [[nodiscard]] core::error close_endpoint(usb::endpoint_address address) noexcept override
        {
            const core::error err = m_bus.check_endpoint(address);
            if (err != core::error::ok)
            {
                return err;
            }
            if (address.number() == 0U)
            {
                return core::error::invalid_argument;
            }
            endpoint& ep = m_bus.m_endpoints[index(address)];
            m_bus.finish_device(ep, transfer_status::cancelled);
            ep = {};
            return core::error::ok;
        }
        /// @brief Reserve one completion and prime a caller-owned endpoint buffer.
        /// @param address Open endpoint and direction.
        /// @param buffer Data to send or receive space; empty spans represent zero-length packets.
        /// @return ok, invalid_state, not_found, stall, invalid_length, or busy (DD-010).
        [[nodiscard]] core::error submit_transfer(usb::endpoint_address address,
                                                  std::span<uint8_t> buffer) noexcept override
        {
            const core::error err = m_bus.check_endpoint(address);
            if (err != core::error::ok)
            {
                return err;
            }
            endpoint& ep = m_bus.m_endpoints[index(address)];
            if (ep.halted && ep.config.type != usb::transfer_type::isochronous)
            {
                return core::error::stall;
            }
            if (ep.pending || !m_bus.device_room())
            {
                return core::error::busy;
            }
            if (buffer.size() > std::numeric_limits<uint32_t>::max())
            {
                return core::error::invalid_length;
            }
            ep.buffer = buffer;
            ep.actual = 0U;
            ep.pending = true;
            return core::error::ok;
        }
        /// @brief Halt an endpoint; a pending host request sees stalled on its next step.
        /// @param address Open endpoint.
        /// @return ok, invalid_state, or not_found.
        [[nodiscard]] core::error stall_endpoint(usb::endpoint_address address) noexcept override
        {
            const core::error err = m_bus.check_endpoint(address);
            if (err != core::error::ok)
            {
                return err;
            }
            m_bus.m_endpoints[index(address)].halted = true;
            return core::error::ok;
        }
        /// @brief Clear halt and synchronise both simulated pipe toggles to DATA0.
        /// @param address Open endpoint.
        /// @return ok, invalid_state, or not_found.
        /// @note Models the host's matching clear-halt action because HCD has no toggle API.
        [[nodiscard]] core::error clear_stall(usb::endpoint_address address) noexcept override
        {
            const core::error err = m_bus.check_endpoint(address);
            if (err != core::error::ok)
            {
                return err;
            }
            endpoint& ep = m_bus.m_endpoints[index(address)];
            ep.halted = false;
            ep.device_toggle = false;
            ep.host_toggle = false;
            return core::error::ok;
        }
        /// @brief Inspect device DATA0/DATA1 state.
        /// @param address Endpoint to inspect.
        /// @return Next toggle, false for an invalid endpoint.
        [[nodiscard]] bool data_toggle(usb::endpoint_address address) const noexcept
        {
            return m_bus.valid(address) && m_bus.m_endpoints[index(address)].device_toggle;
        }
        // ── power and events ─────────────────────────────────────
        /// @brief Remote wakeup is not simulated.
        /// @return invalid_state before init, otherwise unsupported.
        [[nodiscard]] core::error remote_wakeup() noexcept override
        {
            return m_bus.m_device_initialised ? core::error::unsupported
                                              : core::error::invalid_state;
        }
        /// @brief Retrieve the oldest device event without advancing time.
        /// @param[out] event Destination, untouched when empty.
        /// @return Whether an event was retrieved.
        [[nodiscard]] bool poll_event(dcd_event& event) noexcept override
        {
            return m_bus.m_device_events.pop(event);
        }

    private:
        friend class sim_bus;
        explicit sim_device_controller(sim_bus& bus) noexcept
            : m_bus(bus)
        {
        }
        sim_bus& m_bus;
    };

    /// @brief Host controller owned by its enclosing bus; use through host().
    class sim_host_controller final : public host_controller
    {
    public:
        // ── lifecycle ────────────────────────────────────────────
        /// @brief Initialise with root port unpowered and cancel pending host buffers.
        /// @return ok; existing events are retained.
        [[nodiscard]] core::error init() noexcept override
        {
            m_bus.cancel_host();
            m_bus.m_powered = false;
            m_bus.m_reset = false;
            m_bus.m_enabled = false;
            m_bus.m_host_initialised = true;
            return core::error::ok;
        }
        /// @brief Return speed, one root port, and fixed transfer capacity.
        /// @return Controller capabilities, available before init.
        [[nodiscard]] hcd_capabilities capabilities() const noexcept override
        {
            return {m_bus.m_host_speed, 1U, static_cast<uint16_t>(TransferCapacity), false};
        }
        // ── root ports ───────────────────────────────────────────
        /// @brief Set root-port power; topology events are generated by step().
        /// @param port Root port (1).
        /// @param on Requested power state.
        /// @return ok, invalid_state, or not_found.
        [[nodiscard]] core::error set_port_power(uint8_t port, bool on) noexcept override
        {
            if (!m_bus.m_host_initialised)
            {
                return core::error::invalid_state;
            }
            if (port != 1U)
            {
                return core::error::not_found;
            }
            m_bus.m_powered = on;
            return core::error::ok;
        }
        /// @brief Schedule a reset with completion on the next step that has event room.
        /// @param port Root port (1).
        /// @return ok, invalid_state, not_found, or disconnected.
        [[nodiscard]] core::error reset_port(uint8_t port) noexcept override
        {
            if (!m_bus.m_host_initialised)
            {
                return core::error::invalid_state;
            }
            if (port != 1U)
            {
                return core::error::not_found;
            }
            if (!m_bus.attached())
            {
                return core::error::disconnected;
            }
            m_bus.m_reset = true;
            return core::error::ok;
        }
        // ── transfers ────────────────────────────────────────────
        /// @brief Reserve a host slot and its eventual completion event.
        /// @param request Transfer description; buffers/setup must outlive completion.
        /// @return Handle, invalid_state, invalid_argument, unsupported, busy, or no_buffer.
        /// @note One request per pipe; control uses setup direction and wLength.
        [[nodiscard]] core::result<hcd_transfer_handle>
        submit_transfer(const hcd_transfer_request& request) noexcept override
        {
            return m_bus.submit_host(request);
        }
        /// @brief Cancel one host transfer, returning its buffer through an event.
        /// @param handle Handle returned by submit_transfer.
        /// @return ok, invalid_state, or not_found (including completed/stale handles).
        [[nodiscard]] core::error cancel_transfer(hcd_transfer_handle handle) noexcept override
        {
            if (!m_bus.m_host_initialised)
            {
                return core::error::invalid_state;
            }
            for (transfer& t : m_bus.m_transfers)
            {
                if (t.pending && t.handle == handle)
                {
                    m_bus.finish_host(t, hcd_transfer_status::cancelled);
                    return core::error::ok;
                }
            }
            return core::error::not_found;
        }
        /// @brief Return the step counter modulo 65536 (microframes at high speed).
        /// @return Current deterministic scheduling tick.
        [[nodiscard]] uint16_t frame_number() const noexcept override
        {
            return m_bus.m_frame;
        }
        /// @brief Inspect host DATA0/DATA1 state.
        /// @param address Endpoint to inspect.
        /// @return Next toggle, false for an invalid endpoint.
        [[nodiscard]] bool data_toggle(usb::endpoint_address address) const noexcept
        {
            return m_bus.valid(address) && m_bus.m_endpoints[index(address)].host_toggle;
        }
        /// @brief Retrieve the oldest host event without advancing time.
        /// @param[out] event Destination, untouched when empty.
        /// @return Whether an event was retrieved.
        [[nodiscard]] bool poll_event(hcd_event& event) noexcept override
        {
            return m_bus.m_host_events.pop(event);
        }

    private:
        friend class sim_bus;
        explicit sim_host_controller(sim_bus& bus) noexcept
            : m_bus(bus)
        {
        }
        sim_bus& m_bus;
    };

    static_assert(EndpointCapacity > 0U && EndpointCapacity <= 16U);
    static_assert(TransferCapacity > 0U && TransferCapacity < 65535U);

    // ── construction ─────────────────────────────────────────
    /// @brief Construct two uninitialised controllers wired to root port one.
    /// @param host_speed Fastest host speed.
    /// @param device_speed Fastest device speed; reset negotiates the lesser speed.
    explicit sim_bus(usb::speed host_speed = usb::speed::full,
                     usb::speed device_speed = usb::speed::full) noexcept
        : m_host_speed(host_speed)
        , m_device_speed(device_speed)
        , m_device(*this)
        , m_host(*this)
    {
    }
    /// @brief Disabled: controllers retain references to their bus.
    sim_bus(const sim_bus&) = delete;
    /// @brief Disabled: controllers retain references to their bus.
    sim_bus& operator=(const sim_bus&) = delete;
    /// @brief Disabled: controllers retain references to their bus.
    sim_bus(sim_bus&&) = delete;
    /// @brief Disabled: controllers retain references to their bus.
    sim_bus& operator=(sim_bus&&) = delete;

    // ── controllers ──────────────────────────────────────────
    /// @brief Access the owned device controller.
    /// @return Controller reference valid for the bus lifetime.
    [[nodiscard]] sim_device_controller& device() noexcept
    {
        return m_device;
    }
    /// @brief Access the owned host controller.
    /// @return Controller reference valid for the bus lifetime.
    [[nodiscard]] sim_host_controller& host() noexcept
    {
        return m_host;
    }

    // ── scheduling ───────────────────────────────────────────
    /// @brief Advance one frame/microframe and at most one packet on each pending pipe.
    /// @return ok, or queue_full if a topology/SETUP event needs polling space.
    /// @note Completion slots are reserved, so backpressure never loses a completion.
    [[nodiscard]] core::error step() noexcept
    {
        m_frame = static_cast<uint16_t>((m_frame + 1U) & 0x7FFU);
        if (m_disconnect_fault)
        {
            m_disconnect_fault = false;
            m_connected = false;
        }
        // VBUS is visible to the device independently of soft-connect. Power loss cancels
        // transfers and reports vbus_changed(false) so the stack can leave Configured/Address.
        if (m_device_initialised && m_powered != m_observed_powered)
        {
            const bool attach_changing = attached() != m_observed_connected;
            if (!device_room() || (attach_changing && !host_room()))
            {
                return core::error::queue_full;
            }
            if (!m_powered)
            {
                cancel_host();
                cancel_device();
                m_address_pending = false;
                m_enabled = false;
                m_reset = false;
            }
            m_observed_powered = m_powered;
            dcd_event vbus{};
            vbus.type = dcd_event_type::vbus_changed;
            vbus.vbus_present = m_powered;
            push_device(vbus);
            if (attach_changing)
            {
                m_observed_connected = attached();
                host_port_event(m_observed_connected ? hcd_event_type::port_connected
                                                     : hcd_event_type::port_disconnected);
            }
            return core::error::ok;
        }
        if (attached() != m_observed_connected)
        {
            const bool connected = attached();
            if (!connected)
            {
                cancel_host();
                cancel_device();
                m_address_pending = false;
                m_enabled = false;
                m_reset = false;
            }
            if (!host_room())
            {
                return core::error::queue_full;
            }
            m_observed_connected = connected;
            host_port_event(connected ? hcd_event_type::port_connected
                                      : hcd_event_type::port_disconnected);
            return core::error::ok;
        }
        if (m_reset && attached())
        {
            cancel_host();
            cancel_device();
            if (!host_room() || !device_room())
            {
                return core::error::queue_full;
            }
            m_address = 0U;
            m_address_pending = false;
            for (endpoint& ep : m_endpoints)
            {
                ep.halted = false;
                ep.host_toggle = false;
                ep.device_toggle = false;
            }
            dcd_event event{};
            event.type = dcd_event_type::bus_reset;
            event.bus_speed = negotiated_speed();
            push_device(event);
            host_port_event(hcd_event_type::port_reset_complete);
            m_reset = false;
            m_enabled = true;
            return core::error::ok;
        }
        for (transfer& t : m_transfers)
        {
            if (t.pending)
            {
                const core::error err = advance(t);
                if (err != core::error::ok)
                {
                    return err;
                }
            }
        }
        return core::error::ok;
    }
    /// @brief Step until no host requests or topology work remain, without polling events.
    /// @param max_steps Explicit bound, zero performs only the idle check.
    /// @return ok when idle, timeout at the bound, or queue_full requiring event polling.
    /// @note Device buffers awaiting a future host request do not make the bus active.
    [[nodiscard]] core::error run_until_idle(size_t max_steps) noexcept
    {
        for (size_t i = 0U; i < max_steps && !idle(); ++i)
        {
            const core::error err = step();
            if (err != core::error::ok)
            {
                return err;
            }
        }
        return idle() ? core::error::ok : core::error::timeout;
    }
    // ── fault injection ──────────────────────────────────────
    /// @brief Set allowed consecutive unsuccessful packet attempts; zero means no retries.
    /// @param limit Number of retries following the initial attempt (default 8).
    void set_retry_limit(size_t limit) noexcept
    {
        m_retry_limit = limit;
    }
    /// @brief NAK the next count packet attempts across pipes in slot order.
    /// @param count Number of attempts; zero clears the injection.
    void nak_next(size_t count) noexcept
    {
        m_naks = count;
    }
    /// @brief Corrupt the next packet and all its retries, ending in host crc_error.
    void corrupt_next_packet() noexcept
    {
        m_corrupt = true;
    }
    /// @brief Suppress responses until disabled; requests exhaust their timeout budget.
    /// @param enabled Whether responses are suppressed.
    void drop_responses(bool enabled) noexcept
    {
        m_drop = enabled;
    }
    /// @brief Make the next data/status packet exceed its bound; no bytes are copied.
    void babble_next_packet() noexcept
    {
        m_babble = true;
    }
    /// @brief Disconnect at the next step, cancelling both controllers' pending transfers.
    void disconnect_next_step() noexcept
    {
        m_disconnect_fault = true;
    }
    /// @brief Reset at the next attached step, cancelling transfers before reset events.
    void reset_next_step() noexcept
    {
        m_reset = true;
    }

private:
    [[nodiscard]] static size_t index(usb::endpoint_address address) noexcept
    {
        return size_t{address.number()} * 2U + (address.dir() == usb::direction::in ? 1U : 0U);
    }
    [[nodiscard]] bool valid(usb::endpoint_address address) const noexcept
    {
        return address.is_valid() && address.number() < EndpointCapacity;
    }
    [[nodiscard]] core::error check_endpoint(usb::endpoint_address address) const noexcept
    {
        if (!m_device_initialised)
        {
            return core::error::invalid_state;
        }
        return valid(address) && m_endpoints[index(address)].open ? core::error::ok
                                                                  : core::error::not_found;
    }
    [[nodiscard]] bool attached() const noexcept
    {
        return m_host_initialised && m_device_initialised && m_connected && m_powered;
    }
    [[nodiscard]] usb::speed negotiated_speed() const noexcept
    {
        return std::min(m_host_speed, m_device_speed);
    }
    [[nodiscard]] size_t host_pending() const noexcept
    {
        size_t count = 0U;
        for (const transfer& t : m_transfers)
        {
            if (t.pending)
            {
                ++count;
            }
        }
        return count;
    }
    [[nodiscard]] bool host_room() const noexcept
    {
        return m_host_events.size() + host_pending() < EventCapacity;
    }
    [[nodiscard]] bool device_room() const noexcept
    {
        size_t count = m_device_events.size();
        for (const endpoint& ep : m_endpoints)
        {
            if (ep.pending)
            {
                ++count;
            }
        }
        return count < EventCapacity;
    }
    [[nodiscard]] bool idle() const noexcept
    {
        return host_pending() == 0U && attached() == m_observed_connected && !m_disconnect_fault &&
               !(m_reset && attached());
    }
    void push_device(const dcd_event& event) noexcept
    {
        const core::error err = m_device_events.push(event);
        if (err != core::error::ok)
        {
            assert(false && "reserved device event slot missing");
        }
    }
    void push_host(const hcd_event& event) noexcept
    {
        const core::error err = m_host_events.push(event);
        if (err != core::error::ok)
        {
            assert(false && "reserved host event slot missing");
        }
    }
    void host_port_event(hcd_event_type type) noexcept
    {
        hcd_event event{};
        event.type = type;
        event.port = 1U;
        event.device_speed = negotiated_speed();
        push_host(event);
    }
    void finish_device(endpoint& ep, transfer_status status) noexcept
    {
        if (!ep.pending)
        {
            return;
        }
        dcd_event event{};
        event.type = dcd_event_type::transfer_complete;
        event.endpoint = ep.config.address;
        event.status = status;
        event.actual_length = static_cast<uint32_t>(ep.actual);
        ep.pending = false;
        ep.buffer = {};
        push_device(event);
    }
    void finish_host(transfer& t, hcd_transfer_status status) noexcept
    {
        hcd_event event{};
        event.type = hcd_event_type::transfer_complete;
        event.port = 1U;
        event.handle = t.handle;
        event.status = status;
        event.actual_length = static_cast<uint32_t>(t.actual);
        if (t.handle == m_control_owner && status != hcd_transfer_status::completed)
        {
            m_address_pending = false;
        }
        t.pending = false;
        push_host(event);
    }
    void cancel_device() noexcept
    {
        for (endpoint& ep : m_endpoints)
        {
            finish_device(ep, transfer_status::cancelled);
        }
    }
    void cancel_host() noexcept
    {
        for (transfer& t : m_transfers)
        {
            if (t.pending)
            {
                finish_host(t, hcd_transfer_status::cancelled);
            }
        }
    }
    [[nodiscard]] core::result<hcd_transfer_handle>
    submit_host(const hcd_transfer_request& r) noexcept
    {
        if (!m_host_initialised)
        {
            return core::error::invalid_state;
        }
        const bool control = r.type == usb::transfer_type::control;
        if (!r.endpoint.is_valid() || r.root_port != 1U ||
            r.device_address > usb::k_max_device_address || r.device_speed > usb::speed::high ||
            r.type > usb::transfer_type::interrupt || r.max_packet_size == 0U ||
            r.max_packet_size > 1024U || control != (r.setup != nullptr) ||
            (control && (r.endpoint.number() != 0U || r.buffer.size() < r.setup->w_length)) ||
            r.buffer.size() > std::numeric_limits<uint32_t>::max())
        {
            return core::error::invalid_argument;
        }
        if (r.type == usb::transfer_type::isochronous &&
            (!valid_iso(r.device_speed, r.max_packet_size, r.transactions_per_microframe) ||
             r.endpoint.number() == 0U))
        {
            return core::error::invalid_argument;
        }
        if ((r.type != usb::transfer_type::isochronous && r.transactions_per_microframe != 1U) ||
            r.split.hub_address != 0U)
        {
            return core::error::unsupported;
        }
        for (const transfer& t : m_transfers)
        {
            if (t.pending && t.request.device_address == r.device_address &&
                (t.request.endpoint == r.endpoint ||
                 (control && t.request.endpoint.number() == 0U)))
            {
                return core::error::busy;
            }
        }
        if (!host_room())
        {
            return core::error::no_buffer;
        }
        for (transfer& t : m_transfers)
        {
            if (!t.pending)
            {
                t = {};
                t.request = r;
                t.handle = allocate_handle();
                t.pending = true;
                t.phase = control ? stage::setup : stage::data;
                return t.handle;
            }
        }
        return core::error::no_buffer;
    }
    [[nodiscard]] hcd_transfer_handle allocate_handle() noexcept
    {
        for (size_t attempt = 0U; attempt <= TransferCapacity; ++attempt)
        {
            m_next_handle = static_cast<uint16_t>(m_next_handle + 1U);
            if (m_next_handle == 0U)
            {
                m_next_handle = 1U;
            }
            bool used = false;
            for (const transfer& t : m_transfers)
            {
                used = used || (t.pending && t.handle.value == m_next_handle);
            }
            if (!used)
            {
                break;
            }
        }
        return {m_next_handle};
    }
    [[nodiscard]] static bool valid_iso(usb::speed speed, uint16_t mps,
                                        uint8_t transactions) noexcept
    {
        return (speed == usb::speed::full && mps <= 1023U && transactions == 1U) ||
               (speed == usb::speed::high && mps <= 1024U && transactions >= 1U &&
                transactions <= 3U);
    }
    // USB-2.0 §5.6.4/§5.6.5: each request consumes exactly one frame, without handshakes.
    void advance_iso(transfer& t) noexcept
    {
        const hcd_transfer_request& r = t.request;
        if (attached() && m_enabled && r.device_address == m_address && valid(r.endpoint) &&
            !m_drop)
        {
            endpoint& ep = m_endpoints[index(r.endpoint)];
            if (ep.open && ep.pending && ep.config.type == usb::transfer_type::isochronous)
            {
                const size_t budget = std::min(
                    size_t{r.max_packet_size} * r.transactions_per_microframe,
                    size_t{ep.config.max_packet_size} * ep.config.transactions_per_microframe);
                const size_t length =
                    std::min({r.buffer.size() - t.actual, ep.buffer.size() - ep.actual, budget});
                for (size_t i = 0U; i < length; ++i)
                {
                    if (r.endpoint.dir() == usb::direction::in)
                    {
                        r.buffer[t.actual + i] = ep.buffer[ep.actual + i];
                    }
                    else
                    {
                        ep.buffer[ep.actual + i] = r.buffer[t.actual + i];
                    }
                }
                t.actual += length;
                ep.actual += length;
                finish_device(ep, transfer_status::completed);
            }
        }
        finish_host(t, hcd_transfer_status::completed);
    }
    void retry(transfer& t, hcd_transfer_status status) noexcept
    {
        if (t.retries >= m_retry_limit)
        {
            finish_host(t, status);
        }
        else
        {
            ++t.retries;
        }
    }
    [[nodiscard]] core::error advance(transfer& t) noexcept
    {
        const hcd_transfer_request& r = t.request;
        if (r.type == usb::transfer_type::isochronous)
        {
            advance_iso(t);
            return core::error::ok;
        }
        if (!attached() || !m_enabled || r.device_address != m_address || m_drop)
        {
            retry(t, hcd_transfer_status::timeout);
            return core::error::ok;
        }
        if (m_naks != 0U)
        {
            --m_naks;
            retry(t, hcd_transfer_status::timeout);
            return core::error::ok;
        }
        if (m_corrupt)
        {
            m_corrupt = false;
            t.corrupt = true;
        }
        if (t.corrupt)
        {
            retry(t, hcd_transfer_status::crc_error);
            return core::error::ok;
        }
        const bool control = r.type == usb::transfer_type::control;
        if (control && t.phase == stage::setup)
        {
            for (size_t i = 0U; i < 2U; ++i)
            {
                endpoint& ep = m_endpoints[i];
                finish_device(ep, transfer_status::cancelled);
                ep.halted = false;
                ep.host_toggle = true;
                ep.device_toggle = true;
            }
            m_address_pending = false;
            m_control_owner = t.handle;
            if (!device_room())
            {
                return core::error::queue_full;
            }
            dcd_event event{};
            event.type = dcd_event_type::setup_received;
            event.setup = *r.setup;
            push_device(event);
            t.phase = r.setup->w_length == 0U ? stage::status : stage::data;
            t.retries = 0U;
            return core::error::ok;
        }
        const bool status = control && t.phase == stage::status;
        const bool data_in = control ? usb::request_direction(*r.setup) == usb::direction::in
                                     : r.endpoint.dir() == usb::direction::in;
        const bool in = status ? (r.setup->w_length == 0U || !data_in) : data_in;
        const usb::endpoint_address address{r.endpoint.number(),
                                            in ? usb::direction::in : usb::direction::out};
        if (!valid(address) || !m_endpoints[index(address)].open)
        {
            retry(t, hcd_transfer_status::timeout);
            return core::error::ok;
        }
        endpoint& ep = m_endpoints[index(address)];
        if (ep.halted)
        {
            finish_device(ep, transfer_status::stalled);
            finish_host(t, hcd_transfer_status::stalled);
            return core::error::ok;
        }
        if (!ep.pending)
        {
            retry(t, hcd_transfer_status::timeout);
            return core::error::ok;
        }
        if (!control && ep.config.type != r.type)
        {
            finish_host(t, hcd_transfer_status::failed);
            return core::error::ok;
        }
        if (status)
        {
            ep.host_toggle = true;
            ep.device_toggle = true;
        }
        const size_t limit = status ? 0U : (control ? r.setup->w_length : r.buffer.size());
        const size_t host_left = limit - (status ? 0U : t.actual);
        const size_t device_left = ep.buffer.size() - ep.actual;
        const size_t packet_size = control ? r.max_packet_size : ep.config.max_packet_size;
        const size_t length =
            std::min(in ? device_left : host_left, in ? packet_size : size_t{r.max_packet_size});
        if (m_babble || length > packet_size || length > r.max_packet_size ||
            length > (in ? host_left : device_left) || (status && device_left != 0U))
        {
            m_babble = false;
            finish_device(ep, transfer_status::failed);
            finish_host(t, hcd_transfer_status::babble);
            return core::error::ok;
        }
        for (size_t i = 0U; i < length; ++i)
        {
            if (in)
            {
                r.buffer[t.actual + i] = ep.buffer[ep.actual + i];
            }
            else
            {
                ep.buffer[ep.actual + i] = r.buffer[t.actual + i];
            }
        }
        ep.actual += length;
        if (!status)
        {
            t.actual += length;
        }
        ep.host_toggle = !ep.host_toggle;
        ep.device_toggle = !ep.device_toggle;
        t.retries = 0U;
        const bool short_packet = length < packet_size;
        if (ep.actual == ep.buffer.size() || short_packet || status)
        {
            finish_device(ep, transfer_status::completed);
        }
        if (status)
        {
            if (m_address_pending)
            {
                m_address = m_next_address;
                m_address_pending = false;
            }
            finish_host(t, hcd_transfer_status::completed);
        }
        else if (t.actual == limit || short_packet)
        {
            if (control)
            {
                t.phase = stage::status;
            }
            else
            {
                finish_host(t, hcd_transfer_status::completed);
            }
        }
        return core::error::ok;
    }

    std::array<endpoint, EndpointCapacity * 2U> m_endpoints{};
    std::array<transfer, TransferCapacity> m_transfers{};
    core::ring_buffer<dcd_event, EventCapacity> m_device_events{};
    core::ring_buffer<hcd_event, EventCapacity> m_host_events{};
    usb::speed m_host_speed;
    usb::speed m_device_speed;
    sim_device_controller m_device;
    sim_host_controller m_host;
    size_t m_retry_limit{8U};
    size_t m_naks{0U};
    uint16_t m_frame{0U};
    uint16_t m_next_handle{0U};
    hcd_transfer_handle m_control_owner{};
    uint8_t m_address{0U};
    uint8_t m_next_address{0U};
    bool m_address_pending{false};
    bool m_host_initialised{false};
    bool m_device_initialised{false};
    bool m_connected{false};
    bool m_observed_connected{false};
    bool m_powered{false};
    bool m_observed_powered{false};
    bool m_enabled{false};
    bool m_reset{false};
    bool m_corrupt{false};
    bool m_drop{false};
    bool m_babble{false};
    bool m_disconnect_fault{false};
};

} // namespace iris::pal::sim
