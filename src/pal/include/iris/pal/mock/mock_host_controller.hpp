// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file mock_host_controller.hpp
/// @brief Scriptable @ref iris::pal::host_controller test double.
/// @note Enforces the frozen HCD contract rules so host-stack tests fail on misuse: every
///       operation before init() is invalid_state, ports are 1-based (not_found otherwise),
///       transfer slots are bounded (no_buffer), one pending transfer per device endpoint
///       (busy), unknown handles are not_found, transactions_per_microframe follows
///       USB-2.0 Table 9-14, and every accepted transfer yields exactly one transfer_complete
///       (DD-009), including when its root port disconnects.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/pal/mock/detail/bounded.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>

namespace iris::pal::mock
{

/// @brief Mutating @ref host_controller methods, used to script results and read the log.
enum class hcd_method : uint8_t
{
    init,            ///< @ref host_controller::init.
    set_port_power,  ///< @ref host_controller::set_port_power.
    reset_port,      ///< @ref host_controller::reset_port.
    submit_transfer, ///< @ref host_controller::submit_transfer.
    cancel_transfer, ///< @ref host_controller::cancel_transfer.
};

/// @brief Number of @ref hcd_method values.
inline constexpr size_t k_hcd_method_count = 5U;

/// @brief One recorded call on a @ref mock_host_controller.
/// @note Only the fields relevant to @ref method are meaningful.
struct hcd_call
{
    hcd_method method{hcd_method::init}; ///< Which method was called.
    core::error result{core::error::ok}; ///< Error returned (ok for a successful submit).
    uint8_t port{0U};                    ///< set_port_power / reset_port argument.
    bool power_on{false};                ///< set_port_power argument.
    hcd_transfer_handle handle{};        ///< cancel argument, or handle returned by submit.
    hcd_transfer_request request{};      ///< submit_transfer argument.
};

/// @brief Scriptable host controller with bounded call log, event queue, and transfer slots.
/// @tparam LogCapacity Calls retained in the log; later calls are counted as dropped.
/// @tparam EventCapacity Events that can be queued for @ref poll_event.
/// @tparam SlotCapacity Maximum concurrently pending transfers.
/// @tparam PortCapacity Maximum number of root ports.
/// @note Results: a method first applies a one-shot forced error (@ref fail_next), then a
///       sticky one (@ref set_result); a forced error returns before any state change.
///       Mutating calls are logged; const methods and @ref poll_event are not.
/// @note Port state is scripted with inject_connect / inject_disconnect /
///       complete_port_reset. A disconnect cancels every pending transfer whose root_port
///       matches (DD-008).
/// @note Completions are never dropped (DD-009): every accepted transfer reserves one event
///       slot until its transfer_complete is queued. @ref submit_transfer returns
///       @ref core::error::no_buffer when no slot can be reserved, and scripting helpers fail
///       with @ref core::error::queue_full, changing nothing, when they would need one.
template <size_t LogCapacity = 64U, size_t EventCapacity = 32U, size_t SlotCapacity = 8U,
          uint8_t PortCapacity = 4U>
class mock_host_controller final : public host_controller
{
public:
    static_assert(SlotCapacity > 0U && SlotCapacity < std::numeric_limits<uint16_t>::max(),
                  "slot count must fit the 16-bit handle space");
    static_assert(PortCapacity > 0U, "at least one root port is required");

    static constexpr size_t k_log_capacity = LogCapacity;     ///< Call log capacity.
    static constexpr size_t k_event_capacity = EventCapacity; ///< Event queue capacity.
    static constexpr size_t k_slot_capacity = SlotCapacity;   ///< Transfer slot capacity.
    static constexpr uint8_t k_port_capacity = PortCapacity;  ///< Root port capacity.

    /// @brief Capabilities used when none are given: high speed, all ports, all slots, TT.
    static constexpr hcd_capabilities k_default_capabilities{
        usb::speed::high, PortCapacity, static_cast<uint16_t>(SlotCapacity), true};

    // ── construction ─────────────────────────────────────────

    /// @brief Create an uninitialised mock.
    /// @param caps Capabilities to report; root_port_count and max_pending_transfers are
    ///        clamped to the template capacities.
    explicit mock_host_controller(const hcd_capabilities& caps = k_default_capabilities) noexcept
        : m_caps(caps)
    {
        if (m_caps.root_port_count > PortCapacity)
        {
            m_caps.root_port_count = PortCapacity;
        }
        if (m_caps.max_pending_transfers > SlotCapacity)
        {
            m_caps.max_pending_transfers = static_cast<uint16_t>(SlotCapacity);
        }
    }

    // ── lifecycle ────────────────────────────────────────────

    /// @brief Unpower and disconnect every port and cancel every pending transfer.
    /// @return @ref core::error::ok or a forced error.
    /// @note Pending transfers complete as cancelled into their reserved slots; queued events
    ///       and the call log are kept, since they belong to the test script.
    [[nodiscard]] core::error init() noexcept override
    {
        hcd_call call{};
        call.method = hcd_method::init;
        const core::error err = forced(hcd_method::init);
        if (err == core::error::ok)
        {
            for (slot& s : m_slots)
            {
                cancel_if_pending(s);
            }
            m_ports = {};
            m_initialised = true;
        }
        return finish(call, err);
    }

    /// @brief Report the capabilities given at construction (clamped).
    [[nodiscard]] hcd_capabilities capabilities() const noexcept override
    {
        return m_caps;
    }

    // ── root ports ───────────────────────────────────────────

    /// @brief Record port power.
    /// @param port 1-based root port.
    /// @param on Requested power state.
    /// @return @ref core::error::ok, @ref core::error::invalid_state, or
    ///         @ref core::error::not_found.
    [[nodiscard]] core::error set_port_power(const uint8_t port, const bool on) noexcept override
    {
        hcd_call call{};
        call.method = hcd_method::set_port_power;
        call.port = port;
        call.power_on = on;
        core::error err = forced(hcd_method::set_port_power);
        if (err == core::error::ok)
        {
            err = !m_initialised      ? core::error::invalid_state
                  : !valid_port(port) ? core::error::not_found
                                      : core::error::ok;
        }
        if (err == core::error::ok)
        {
            port_state_of(port).powered = on;
        }
        return finish(call, err);
    }

    /// @brief Begin a port reset; finish it with @ref complete_port_reset.
    /// @param port 1-based root port.
    /// @return @ref core::error::ok, @ref core::error::invalid_state,
    ///         @ref core::error::not_found, or @ref core::error::disconnected.
    [[nodiscard]] core::error reset_port(const uint8_t port) noexcept override
    {
        hcd_call call{};
        call.method = hcd_method::reset_port;
        call.port = port;
        core::error err = forced(hcd_method::reset_port);
        if (err == core::error::ok)
        {
            err = !m_initialised                   ? core::error::invalid_state
                  : !valid_port(port)              ? core::error::not_found
                  : !port_state_of(port).connected ? core::error::disconnected
                                                   : core::error::ok;
        }
        if (err == core::error::ok)
        {
            port_state_of(port).resetting = true;
            port_state_of(port).enabled = false;
        }
        return finish(call, err);
    }

    // ── transfers ────────────────────────────────────────────

    /// @brief Accept a transfer into a free slot.
    /// @param request Transfer description; copied, referenced memory is retained.
    /// @return A non-zero handle, or @ref core::error::invalid_state,
    ///         @ref core::error::invalid_argument (bad address, endpoint, root_port, packet
    ///         size, SETUP presence, or a transaction count Table 9-14 forbids),
    ///         @ref core::error::busy (endpoint already has a pending transfer), or
    ///         @ref core::error::no_buffer (slots exhausted, or no event slot left to reserve
    ///         for the completion).
    [[nodiscard]] core::result<hcd_transfer_handle>
    submit_transfer(const hcd_transfer_request& request) noexcept override
    {
        hcd_call call{};
        call.method = hcd_method::submit_transfer;
        call.request = request;
        core::error err = forced(hcd_method::submit_transfer);
        if (err == core::error::ok)
        {
            err = validate_submit(request);
        }
        size_t free_slot = SlotCapacity;
        if (err == core::error::ok)
        {
            free_slot = find_free_slot();
            err = free_slot == SlotCapacity || !has_unreserved_room(1U) ? core::error::no_buffer
                                                                        : core::error::ok;
        }
        if (err != core::error::ok)
        {
            return finish(call, err);
        }
        slot& target = m_slots[free_slot];
        target.in_use = true;
        target.handle = allocate_handle();
        target.request = request;
        call.handle = target.handle;
        log_call(call, core::error::ok);
        return target.handle;
    }

    /// @brief Cancel a pending transfer; it completes with status cancelled.
    /// @param handle Handle from @ref submit_transfer.
    /// @return @ref core::error::ok or @ref core::error::not_found.
    [[nodiscard]] core::error cancel_transfer(const hcd_transfer_handle handle) noexcept override
    {
        hcd_call call{};
        call.method = hcd_method::cancel_transfer;
        call.handle = handle;
        core::error err = forced(hcd_method::cancel_transfer);
        size_t index = SlotCapacity;
        if (err == core::error::ok)
        {
            index = find_slot(handle);
            err = index == SlotCapacity ? core::error::not_found : core::error::ok;
        }
        if (err == core::error::ok)
        {
            complete(m_slots[index], hcd_transfer_status::cancelled, 0U);
        }
        return finish(call, err);
    }

    /// @brief Return the scripted frame number.
    [[nodiscard]] uint16_t frame_number() const noexcept override
    {
        return m_frame_number;
    }

    // ── events ───────────────────────────────────────────────

    /// @brief Pop the oldest queued event.
    /// @param[out] event Written when an event is available.
    /// @return true if an event was written.
    [[nodiscard]] bool poll_event(hcd_event& event) noexcept override
    {
        return m_events.pop(event);
    }

    // ── scripting: results ───────────────────────────────────

    /// @brief Make every call of @p method return @p err until changed.
    /// @param method Method to override.
    /// @param err Error to return; @ref core::error::ok removes the override.
    void set_result(const hcd_method method, const core::error err) noexcept
    {
        m_sticky[static_cast<size_t>(method)] = err;
    }

    /// @brief Make the next call of @p method return @p err.
    /// @param method Method to override once.
    /// @param err Error to return; @ref core::error::ok cancels a pending one-shot.
    void fail_next(const hcd_method method, const core::error err) noexcept
    {
        m_one_shot[static_cast<size_t>(method)] = err;
    }

    /// @brief Remove every sticky and one-shot override.
    void clear_results() noexcept
    {
        m_sticky.fill(core::error::ok);
        m_one_shot.fill(core::error::ok);
    }

    // ── scripting: ports ─────────────────────────────────────

    /// @brief Attach a device to @p port and queue port_connected.
    /// @param port 1-based root port.
    /// @return @ref core::error::ok, @ref core::error::not_found, or
    ///         @ref core::error::queue_full (state unchanged).
    [[nodiscard]] core::error inject_connect(const uint8_t port) noexcept
    {
        const core::error err = inject_port_event(hcd_event_type::port_connected, port);
        if (err == core::error::ok)
        {
            port_state_of(port).connected = true;
        }
        return err;
    }

    /// @brief Detach the device on @p port: every pending transfer on that root port
    ///        completes as cancelled (queued first, in slot order), then port_disconnected.
    /// @param port 1-based root port.
    /// @return @ref core::error::ok, @ref core::error::not_found, or
    ///         @ref core::error::queue_full (nothing changed) when no unreserved slot is left
    ///         for port_disconnected.
    [[nodiscard]] core::error inject_disconnect(const uint8_t port) noexcept
    {
        if (!valid_port(port))
        {
            return core::error::not_found;
        }
        if (!has_unreserved_room(1U))
        {
            return core::error::queue_full;
        }
        for (slot& s : m_slots)
        {
            if (s.in_use && s.request.root_port == port)
            {
                cancel_if_pending(s);
            }
        }
        const bool powered = port_state_of(port).powered;
        port_state_of(port) = port_state{};
        port_state_of(port).powered = powered;
        return inject_port_event(hcd_event_type::port_disconnected, port);
    }

    /// @brief Queue port_overcurrent for @p port.
    /// @param port 1-based root port.
    /// @return @ref core::error::ok, @ref core::error::not_found, or
    ///         @ref core::error::queue_full.
    [[nodiscard]] core::error inject_overcurrent(const uint8_t port) noexcept
    {
        return inject_port_event(hcd_event_type::port_overcurrent, port);
    }

    /// @brief Finish a reset started by @ref reset_port and queue port_reset_complete.
    /// @param port 1-based root port.
    /// @param device_speed Negotiated speed to report.
    /// @return @ref core::error::ok, @ref core::error::not_found,
    ///         @ref core::error::invalid_state (no reset in progress), or
    ///         @ref core::error::queue_full (state unchanged).
    [[nodiscard]] core::error complete_port_reset(const uint8_t port,
                                                  const usb::speed device_speed) noexcept
    {
        if (!valid_port(port))
        {
            return core::error::not_found;
        }
        if (!port_state_of(port).resetting)
        {
            return core::error::invalid_state;
        }
        hcd_event event{};
        event.type = hcd_event_type::port_reset_complete;
        event.port = port;
        event.device_speed = device_speed;
        const core::error err = inject_event(event);
        if (err == core::error::ok)
        {
            port_state& state = port_state_of(port);
            state.resetting = false;
            state.enabled = true;
            state.speed = device_speed;
        }
        return err;
    }

    // ── scripting: transfers and events ──────────────────────

    /// @brief Queue an arbitrary event without side effects.
    /// @param event Event to deliver.
    /// @return @ref core::error::ok, or @ref core::error::queue_full when only slots reserved
    ///         for pending completions remain.
    [[nodiscard]] core::error inject_event(const hcd_event& event) noexcept
    {
        return has_unreserved_room(1U) && m_events.push(event) ? core::error::ok
                                                               : core::error::queue_full;
    }

    /// @brief Finish a pending transfer and queue its completion.
    /// @param handle Pending transfer.
    /// @param status Completion status to report.
    /// @param actual_length Data-stage bytes moved; at most the request buffer size.
    /// @return @ref core::error::ok, @ref core::error::not_found, or
    ///         @ref core::error::invalid_argument (length too large); on error the transfer
    ///         stays pending. The completion always fits in its reserved slot.
    [[nodiscard]] core::error complete_transfer(const hcd_transfer_handle handle,
                                                const hcd_transfer_status status,
                                                const uint32_t actual_length) noexcept
    {
        const size_t index = find_slot(handle);
        if (index == SlotCapacity)
        {
            return core::error::not_found;
        }
        if (actual_length > m_slots[index].request.buffer.size())
        {
            return core::error::invalid_argument;
        }
        complete(m_slots[index], status, actual_length);
        return core::error::ok;
    }

    /// @brief Deliver device IN data into a pending transfer's buffer and complete it.
    /// @param handle Pending IN transfer (for control: bmRequestType D7 set).
    /// @param data Bytes the device sent; copied to the start of the buffer.
    /// @return @ref core::error::ok, @ref core::error::not_found,
    ///         @ref core::error::invalid_argument (OUT transfer), or
    ///         @ref core::error::invalid_length (more data than buffer); on error nothing is
    ///         copied.
    [[nodiscard]] core::error complete_in_transfer(const hcd_transfer_handle handle,
                                                   const std::span<const uint8_t> data) noexcept
    {
        const size_t index = find_slot(handle);
        if (index == SlotCapacity)
        {
            return core::error::not_found;
        }
        slot& target = m_slots[index];
        if (data_direction(target.request) != usb::direction::in)
        {
            return core::error::invalid_argument;
        }
        if (data.size() > target.request.buffer.size())
        {
            return core::error::invalid_length;
        }
        for (size_t i = 0U; i < data.size(); ++i)
        {
            target.request.buffer[i] = data[i];
        }
        complete(target, hcd_transfer_status::completed, static_cast<uint32_t>(data.size()));
        return core::error::ok;
    }

    /// @brief Set the value returned by @ref frame_number.
    /// @param frame_number Frame or microframe number.
    void set_frame_number(const uint16_t frame_number) noexcept
    {
        m_frame_number = frame_number;
    }

    /// @brief Return the number of queued events.
    [[nodiscard]] size_t pending_event_count() const noexcept
    {
        return m_events.size();
    }

    /// @brief Discard queued events, including completions already delivered to the queue.
    void clear_events() noexcept
    {
        m_events.clear();
    }

    // ── inspection ───────────────────────────────────────────

    /// @brief Return true after a successful @ref init.
    [[nodiscard]] bool is_initialised() const noexcept
    {
        return m_initialised;
    }

    /// @brief Return true if @p port exists and is powered.
    /// @param port 1-based root port.
    [[nodiscard]] bool is_port_powered(const uint8_t port) const noexcept
    {
        return valid_port(port) && port_state_of(port).powered;
    }

    /// @brief Return true if @p port exists and has a device attached.
    /// @param port 1-based root port.
    [[nodiscard]] bool is_port_connected(const uint8_t port) const noexcept
    {
        return valid_port(port) && port_state_of(port).connected;
    }

    /// @brief Return true if @p port exists and a reset is in progress.
    /// @param port 1-based root port.
    [[nodiscard]] bool is_port_resetting(const uint8_t port) const noexcept
    {
        return valid_port(port) && port_state_of(port).resetting;
    }

    /// @brief Return the speed negotiated by the last completed reset on @p port.
    /// @param port 1-based root port.
    /// @return The speed, or @ref core::error::not_found when the port is not enabled.
    [[nodiscard]] core::result<usb::speed> port_speed(const uint8_t port) const noexcept
    {
        if (!valid_port(port) || !port_state_of(port).enabled)
        {
            return core::error::not_found;
        }
        return port_state_of(port).speed;
    }

    /// @brief Return the number of pending transfers.
    [[nodiscard]] size_t pending_transfer_count() const noexcept
    {
        size_t count = 0U;
        for (const slot& s : m_slots)
        {
            count += s.in_use ? 1U : 0U;
        }
        return count;
    }

    /// @brief Return a copy of a pending request.
    /// @param handle Pending transfer.
    /// @return The request, or @ref core::error::not_found.
    [[nodiscard]] core::result<hcd_transfer_request>
    pending_request(const hcd_transfer_handle handle) const noexcept
    {
        const size_t index = find_slot(handle);
        if (index == SlotCapacity)
        {
            return core::error::not_found;
        }
        return m_slots[index].request;
    }

    /// @brief Find the pending transfer addressed to a device endpoint.
    /// @param device_address Target device address.
    /// @param endpoint Target endpoint (direction ignored for control transfers).
    /// @return The handle, or @ref core::error::not_found.
    [[nodiscard]] core::result<hcd_transfer_handle>
    find_pending(const uint8_t device_address, const usb::endpoint_address endpoint) const noexcept
    {
        for (const slot& s : m_slots)
        {
            if (s.in_use && s.request.device_address == device_address &&
                same_pipe(s.request, endpoint))
            {
                return s.handle;
            }
        }
        return core::error::not_found;
    }

    // ── call log ─────────────────────────────────────────────

    /// @brief Return the number of logged calls.
    [[nodiscard]] size_t call_count() const noexcept
    {
        return m_log.size();
    }

    /// @brief Return logged call @p index (0 = oldest), or @ref core::error::not_found.
    /// @param index Position in call order.
    [[nodiscard]] core::result<hcd_call> call(const size_t index) const noexcept
    {
        return m_log.at(index);
    }

    /// @brief Return the most recent logged call, or @ref core::error::not_found.
    [[nodiscard]] core::result<hcd_call> last_call() const noexcept
    {
        return m_log.last();
    }

    /// @brief Count logged calls of @p method.
    /// @param method Method to count.
    [[nodiscard]] size_t count_of(const hcd_method method) const noexcept
    {
        return m_log.count_of(method);
    }

    /// @brief Return the number of calls not logged because the log was full.
    [[nodiscard]] size_t dropped_call_count() const noexcept
    {
        return m_log.dropped();
    }

    /// @brief Forget every logged call.
    void clear_calls() noexcept
    {
        m_log.clear();
    }

private:
    struct port_state
    {
        bool powered{false};
        bool connected{false};
        bool resetting{false};
        bool enabled{false};
        usb::speed speed{usb::speed::full};
    };

    struct slot
    {
        bool in_use{false};
        hcd_transfer_handle handle{};
        hcd_transfer_request request{};
    };

    static constexpr uint16_t k_max_packet_size_mask = 0x07FFU; // Table 9-13 bits 10..0.

    // USB-2.0 §9.6.6 Table 9-14: wMaxPacketSize bits 10..0 allowed for 1, 2, and 3 high-speed
    // periodic transactions per microframe; bits 12..11 = 11 (a fourth) is reserved.
    static constexpr uint8_t k_max_transactions_per_microframe = 3U;
    static constexpr uint16_t k_max_high_bandwidth_packet = 1024U;
    static constexpr std::array<uint16_t, k_max_transactions_per_microframe + 1U>
        k_min_packet_for_transactions{0U, 1U, 513U, 683U};

    [[nodiscard]] static bool valid_transactions(const hcd_transfer_request& request) noexcept
    {
        const uint8_t count = request.transactions_per_microframe;
        const bool periodic = request.type == usb::transfer_type::interrupt ||
                              request.type == usb::transfer_type::isochronous;
        if (!periodic || request.device_speed != usb::speed::high)
        {
            return count == 1U;
        }
        return count >= 1U && count <= k_max_transactions_per_microframe &&
               request.max_packet_size >= k_min_packet_for_transactions[count] &&
               request.max_packet_size <= k_max_high_bandwidth_packet;
    }

    [[nodiscard]] static usb::direction data_direction(const hcd_transfer_request& request) noexcept
    {
        // Control data stages follow bmRequestType D7 (USB-2.0 Table 9-2), not the EP0 address.
        return request.type == usb::transfer_type::control && request.setup != nullptr
                   ? usb::request_direction(*request.setup)
                   : request.endpoint.dir();
    }

    [[nodiscard]] static bool same_pipe(const hcd_transfer_request& request,
                                        const usb::endpoint_address endpoint) noexcept
    {
        // A control pipe is bidirectional, so both direction bits name the same endpoint.
        return request.type == usb::transfer_type::control
                   ? request.endpoint.number() == endpoint.number()
                   : request.endpoint == endpoint;
    }

    [[nodiscard]] bool valid_port(const uint8_t port) const noexcept
    {
        return port >= 1U && port <= m_caps.root_port_count;
    }

    [[nodiscard]] port_state& port_state_of(const uint8_t port) noexcept
    {
        return m_ports[port - 1U];
    }

    [[nodiscard]] const port_state& port_state_of(const uint8_t port) const noexcept
    {
        return m_ports[port - 1U];
    }

    [[nodiscard]] core::error forced(const hcd_method method) noexcept
    {
        const auto index = static_cast<size_t>(method);
        const core::error once = m_one_shot[index];
        m_one_shot[index] = core::error::ok;
        return once != core::error::ok ? once : m_sticky[index];
    }

    void log_call(hcd_call& call, const core::error err) noexcept
    {
        call.result = err;
        m_log.record(call);
    }

    [[nodiscard]] core::error finish(hcd_call& call, const core::error err) noexcept
    {
        log_call(call, err);
        return err;
    }

    [[nodiscard]] core::error validate_submit(const hcd_transfer_request& request) const noexcept
    {
        if (!m_initialised)
        {
            return core::error::invalid_state;
        }
        const bool is_control = request.type == usb::transfer_type::control;
        if (request.device_address > usb::k_max_device_address || !request.endpoint.is_valid() ||
            !valid_port(request.root_port) || request.max_packet_size == 0U ||
            request.max_packet_size > k_max_packet_size_mask ||
            is_control != (request.setup != nullptr) || !valid_transactions(request))
        {
            return core::error::invalid_argument;
        }
        return find_pending(request.device_address, request.endpoint).has_value()
                   ? core::error::busy
                   : core::error::ok;
    }

    [[nodiscard]] size_t find_free_slot() const noexcept
    {
        if (pending_transfer_count() >= m_caps.max_pending_transfers)
        {
            return SlotCapacity;
        }
        for (size_t i = 0U; i < SlotCapacity; ++i)
        {
            if (!m_slots[i].in_use)
            {
                return i;
            }
        }
        return SlotCapacity;
    }

    [[nodiscard]] size_t find_slot(const hcd_transfer_handle handle) const noexcept
    {
        for (size_t i = 0U; i < SlotCapacity; ++i)
        {
            if (m_slots[i].in_use && m_slots[i].handle == handle)
            {
                return i;
            }
        }
        return SlotCapacity;
    }

    // Handles count upwards so a stale handle is unlikely to alias a new transfer; 0 is never
    // issued and live handles are skipped. At most SlotCapacity values can be live, so the
    // bounded search always succeeds within SlotCapacity + 1 steps.
    [[nodiscard]] hcd_transfer_handle allocate_handle() noexcept
    {
        for (size_t attempt = 0U; attempt <= SlotCapacity; ++attempt)
        {
            m_next_handle = static_cast<uint16_t>(m_next_handle + 1U);
            if (m_next_handle == 0U)
            {
                m_next_handle = 1U;
            }
            const hcd_transfer_handle candidate{m_next_handle};
            if (find_slot(candidate) == SlotCapacity)
            {
                return candidate;
            }
        }
        return hcd_transfer_handle{m_next_handle};
    }

    // Every pending transfer owns one queue slot for its completion (DD-009); scripted events
    // may only use what is left, so the queue can never overflow on a completion.
    [[nodiscard]] bool has_unreserved_room(const size_t needed) const noexcept
    {
        return m_events.size() + pending_transfer_count() + needed <= EventCapacity;
    }

    void cancel_if_pending(slot& target) noexcept
    {
        if (target.in_use)
        {
            complete(target, hcd_transfer_status::cancelled, 0U);
        }
    }

    [[nodiscard]] core::error inject_port_event(const hcd_event_type type,
                                                const uint8_t port) noexcept
    {
        if (!valid_port(port))
        {
            return core::error::not_found;
        }
        hcd_event event{};
        event.type = type;
        event.port = port;
        return inject_event(event);
    }

    void complete(slot& target, const hcd_transfer_status status,
                  const uint32_t actual_length) noexcept
    {
        hcd_event event{};
        event.type = hcd_event_type::transfer_complete;
        event.handle = target.handle;
        event.status = status;
        event.actual_length = actual_length;
        target = slot{};
        // Cannot fail: this transfer's slot was reserved when it was accepted.
        [[maybe_unused]] const bool queued = m_events.push(event);
    }

    hcd_capabilities m_caps;
    std::array<port_state, PortCapacity> m_ports{};
    std::array<slot, SlotCapacity> m_slots{};
    std::array<core::error, k_hcd_method_count> m_sticky{};
    std::array<core::error, k_hcd_method_count> m_one_shot{};
    detail::fixed_queue<hcd_event, EventCapacity> m_events{};
    detail::call_log<hcd_call, LogCapacity> m_log{};
    uint16_t m_next_handle{0U};
    uint16_t m_frame_number{0U};
    bool m_initialised{false};
};

} // namespace iris::pal::mock
