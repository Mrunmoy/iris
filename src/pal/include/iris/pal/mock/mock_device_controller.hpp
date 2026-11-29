// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file mock_device_controller.hpp
/// @brief Scriptable @ref iris::pal::device_controller test double.
/// @note Enforces the frozen DCD contract rules so device-stack tests fail on misuse:
///       EP0 is open after init(); every operation before init() is invalid_state; one pending
///       transfer per endpoint (busy); unknown endpoints are not_found; every accepted transfer
///       yields exactly one transfer_complete (DD-009); a SETUP aborts pending EP0 stages
///       (USB-2.0 §5.5.5); SET_ADDRESS takes effect after its status stage (USB-2.0 §9.4.6).

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/pal/mock/detail/bounded.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <span>

namespace iris::pal::mock
{

/// @brief Mutating @ref device_controller methods, used to script results and read the log.
enum class dcd_method : uint8_t
{
    init,            ///< @ref device_controller::init.
    connect,         ///< @ref device_controller::connect.
    disconnect,      ///< @ref device_controller::disconnect.
    set_address,     ///< @ref device_controller::set_address.
    open_endpoint,   ///< @ref device_controller::open_endpoint.
    close_endpoint,  ///< @ref device_controller::close_endpoint.
    submit_transfer, ///< @ref device_controller::submit_transfer.
    stall_endpoint,  ///< @ref device_controller::stall_endpoint.
    clear_stall,     ///< @ref device_controller::clear_stall.
    remote_wakeup,   ///< @ref device_controller::remote_wakeup.
};

/// @brief Number of @ref dcd_method values.
inline constexpr size_t k_dcd_method_count = 10U;

/// @brief One recorded call on a @ref mock_device_controller.
/// @note Only the fields relevant to @ref method are meaningful.
struct dcd_call
{
    dcd_method method{dcd_method::init}; ///< Which method was called.
    core::error result{core::error::ok}; ///< Value the mock returned.
    usb::endpoint_address endpoint{};    ///< close/submit/stall/clear_stall argument.
    uint8_t address{0U};                 ///< set_address argument.
    dcd_endpoint_config config{};        ///< open_endpoint argument.
    std::span<uint8_t> buffer{};         ///< submit_transfer argument.
};

/// @brief Scriptable device controller with fixed-capacity call log and event queue.
/// @tparam LogCapacity Calls retained in the log; later calls are counted as dropped.
/// @tparam EventCapacity Events that can be queued for @ref poll_event.
/// @note Results: a method first applies a one-shot forced error (@ref fail_next), then a
///       sticky one (@ref set_result); a forced error returns before any state change. Every
///       mutating call is logged with the value returned; const methods and @ref poll_event
///       are not logged.
/// @note Completions are never dropped (DD-009): every accepted transfer reserves one event
///       slot until its transfer_complete is queued. @ref submit_transfer returns
///       @ref core::error::busy when no slot can be reserved, and scripting helpers fail with
///       @ref core::error::queue_full, changing nothing, when they would need a reserved slot.
template <size_t LogCapacity = 64U, size_t EventCapacity = 32U>
class mock_device_controller final : public device_controller
{
public:
    static constexpr size_t k_log_capacity = LogCapacity;     ///< Call log capacity.
    static constexpr size_t k_event_capacity = EventCapacity; ///< Event queue capacity.
    static constexpr uint16_t k_ep0_max_packet_size = 64U;    ///< EP0 size opened by init().
    static constexpr uint8_t k_max_endpoint_numbers = 16U;    ///< USB-2.0 Table 9-13, 4 bits.

    /// @brief Capabilities used when none are given.
    static constexpr dcd_capabilities k_default_capabilities{usb::speed::high,
                                                             k_max_endpoint_numbers, true, false};

    // ── construction ─────────────────────────────────────────

    /// @brief Create an uninitialised mock.
    /// @param caps Capabilities to report; endpoint_count is clamped to 16.
    explicit mock_device_controller(const dcd_capabilities& caps = k_default_capabilities) noexcept
        : m_caps(caps)
    {
        if (m_caps.endpoint_count > k_max_endpoint_numbers)
        {
            m_caps.endpoint_count = k_max_endpoint_numbers;
        }
    }

    // ── lifecycle ────────────────────────────────────────────

    /// @brief Reset all endpoint, address, and bus state and open EP0 in both directions.
    /// @return @ref core::error::ok or a forced error.
    /// @note Pending transfers complete as cancelled into their reserved slots; queued events
    ///       and the call log are kept, since they belong to the test script.
    [[nodiscard]] core::error init() noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::init;
        core::error err = forced(dcd_method::init);
        if (err == core::error::ok)
        {
            cancel_all_pending();
            m_endpoints = {};
            for (const usb::direction dir : {usb::direction::out, usb::direction::in})
            {
                endpoint_state& ep0 = m_endpoints[index_of(usb::endpoint_address{0U, dir})];
                ep0.open = true;
                ep0.config =
                    dcd_endpoint_config{usb::endpoint_address{0U, dir}, usb::transfer_type::control,
                                        k_ep0_max_packet_size, 1U, 0U};
            }
            m_address = 0U;
            m_address_pending = false;
            m_connected = false;
            m_suspended = false;
            m_initialised = true;
        }
        return finish(call, err);
    }

    /// @brief Attach to the bus.
    /// @return @ref core::error::ok, or @ref core::error::invalid_state when not initialised or
    ///         already connected.
    [[nodiscard]] core::error connect() noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::connect;
        core::error err = forced(dcd_method::connect);
        if (err == core::error::ok)
        {
            err = (!m_initialised || m_connected) ? core::error::invalid_state : core::error::ok;
        }
        if (err == core::error::ok)
        {
            m_connected = true;
        }
        return finish(call, err);
    }

    /// @brief Detach from the bus; every pending transfer completes as cancelled and a pending
    ///        SET_ADDRESS is discarded.
    /// @return @ref core::error::ok, or @ref core::error::invalid_state when not connected.
    [[nodiscard]] core::error disconnect() noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::disconnect;
        core::error err = forced(dcd_method::disconnect);
        if (err == core::error::ok)
        {
            err = (!m_initialised || !m_connected) ? core::error::invalid_state : core::error::ok;
        }
        if (err == core::error::ok)
        {
            cancel_all_pending();
            m_address_pending = false;
            m_connected = false;
            m_suspended = false;
        }
        return finish(call, err);
    }

    /// @brief Report the capabilities given at construction.
    [[nodiscard]] dcd_capabilities capabilities() const noexcept override
    {
        return m_caps;
    }

    // ── addressing ───────────────────────────────────────────

    /// @brief Hold @p address pending until the SET_ADDRESS status stage completes.
    /// @param address New address.
    /// @return @ref core::error::ok, @ref core::error::invalid_state, or
    ///         @ref core::error::invalid_argument when above 127.
    [[nodiscard]] core::error set_address(const uint8_t address) noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::set_address;
        call.address = address;
        core::error err = forced(dcd_method::set_address);
        if (err == core::error::ok)
        {
            err = !m_initialised                        ? core::error::invalid_state
                  : address > usb::k_max_device_address ? core::error::invalid_argument
                                                        : core::error::ok;
        }
        if (err == core::error::ok)
        {
            // USB-2.0 §9.4.6 (DD-003): the device keeps its old address until the status stage
            // completes, so the new one is only committed in complete().
            m_pending_address = address;
            m_address_pending = true;
        }
        return finish(call, err);
    }

    // ── endpoints ────────────────────────────────────────────

    /// @brief Open a non-control, non-zero endpoint.
    /// @param config Endpoint description.
    /// @return @ref core::error::ok, @ref core::error::invalid_state,
    ///         @ref core::error::invalid_argument (reserved address bits, number beyond
    ///         capabilities, control type, wMaxPacketSize 0 or above bits 10..0, or
    ///         transactions_per_microframe outside 1..3), or @ref core::error::already_exists
    ///         (already open, or EP0).
    [[nodiscard]] core::error open_endpoint(const dcd_endpoint_config& config) noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::open_endpoint;
        call.config = config;
        call.endpoint = config.address;
        core::error err = forced(dcd_method::open_endpoint);
        if (err == core::error::ok)
        {
            err = validate_open(config);
        }
        if (err == core::error::ok)
        {
            endpoint_state& ep = m_endpoints[index_of(config.address)];
            ep = endpoint_state{};
            ep.open = true;
            ep.config = config;
        }
        return finish(call, err);
    }

    /// @brief Close a non-zero endpoint; a pending transfer completes as cancelled.
    /// @param address Endpoint to close.
    /// @return @ref core::error::ok, @ref core::error::invalid_state,
    ///         @ref core::error::not_found, or @ref core::error::invalid_argument for EP0.
    [[nodiscard]] core::error close_endpoint(const usb::endpoint_address address) noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::close_endpoint;
        call.endpoint = address;
        core::error err = forced(dcd_method::close_endpoint);
        if (err == core::error::ok)
        {
            err = !m_initialised           ? core::error::invalid_state
                  : !is_open(address)      ? core::error::not_found
                  : address.number() == 0U ? core::error::invalid_argument
                                           : core::error::ok;
        }
        if (err == core::error::ok)
        {
            endpoint_state& ep = m_endpoints[index_of(address)];
            cancel_pending(ep);
            ep = endpoint_state{};
        }
        return finish(call, err);
    }

    /// @brief Accept one transfer on an open endpoint.
    /// @param address Endpoint.
    /// @param buffer Caller-owned data; retained until completed by the test script.
    /// @return @ref core::error::ok, @ref core::error::invalid_state,
    ///         @ref core::error::invalid_argument (reserved address bits),
    ///         @ref core::error::not_found, @ref core::error::stall, or
    ///         @ref core::error::busy (transfer already pending, or no event slot left to
    ///         reserve for the completion).
    [[nodiscard]] core::error submit_transfer(const usb::endpoint_address address,
                                              const std::span<uint8_t> buffer) noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::submit_transfer;
        call.endpoint = address;
        call.buffer = buffer;
        core::error err = forced(dcd_method::submit_transfer);
        if (err == core::error::ok)
        {
            err = validate_submit(address);
        }
        if (err == core::error::ok && !has_unreserved_room(1U))
        {
            err = core::error::busy;
        }
        if (err == core::error::ok)
        {
            endpoint_state& ep = m_endpoints[index_of(address)];
            ep.pending = true;
            ep.buffer = buffer;
        }
        return finish(call, err);
    }

    /// @brief Halt an open endpoint.
    /// @param address Endpoint to stall.
    /// @return @ref core::error::ok, @ref core::error::invalid_state, or
    ///         @ref core::error::not_found.
    [[nodiscard]] core::error stall_endpoint(const usb::endpoint_address address) noexcept override
    {
        return set_halt(dcd_method::stall_endpoint, address, true);
    }

    /// @brief Clear the halt on an open endpoint.
    /// @param address Endpoint to clear.
    /// @return @ref core::error::ok, @ref core::error::invalid_state, or
    ///         @ref core::error::not_found.
    [[nodiscard]] core::error clear_stall(const usb::endpoint_address address) noexcept override
    {
        return set_halt(dcd_method::clear_stall, address, false);
    }

    // ── power ────────────────────────────────────────────────

    /// @brief Signal remote wakeup; leaves the suspended state on success.
    /// @return @ref core::error::ok, @ref core::error::invalid_state (not initialised or not
    ///         suspended), or @ref core::error::unsupported per capabilities.
    [[nodiscard]] core::error remote_wakeup() noexcept override
    {
        dcd_call call{};
        call.method = dcd_method::remote_wakeup;
        core::error err = forced(dcd_method::remote_wakeup);
        if (err == core::error::ok)
        {
            err = !m_initialised          ? core::error::invalid_state
                  : !m_caps.remote_wakeup ? core::error::unsupported
                  : !m_suspended          ? core::error::invalid_state
                                          : core::error::ok;
        }
        if (err == core::error::ok)
        {
            m_suspended = false;
        }
        return finish(call, err);
    }

    // ── events ───────────────────────────────────────────────

    /// @brief Pop the oldest queued event.
    /// @param[out] event Written when an event is available.
    /// @return true if an event was written.
    [[nodiscard]] bool poll_event(dcd_event& event) noexcept override
    {
        return m_events.pop(event);
    }

    // ── scripting: results ───────────────────────────────────

    /// @brief Make every call of @p method return @p err until changed.
    /// @param method Method to override.
    /// @param err Error to return; @ref core::error::ok removes the override.
    void set_result(const dcd_method method, const core::error err) noexcept
    {
        m_sticky[static_cast<size_t>(method)] = err;
    }

    /// @brief Make the next call of @p method return @p err.
    /// @param method Method to override once.
    /// @param err Error to return; @ref core::error::ok cancels a pending one-shot.
    void fail_next(const dcd_method method, const core::error err) noexcept
    {
        m_one_shot[static_cast<size_t>(method)] = err;
    }

    /// @brief Remove every sticky and one-shot override.
    void clear_results() noexcept
    {
        m_sticky.fill(core::error::ok);
        m_one_shot.fill(core::error::ok);
    }

    // ── scripting: events ────────────────────────────────────

    /// @brief Queue an arbitrary event without side effects.
    /// @param event Event to deliver.
    /// @return @ref core::error::ok, or @ref core::error::queue_full when only slots reserved
    ///         for pending completions remain.
    [[nodiscard]] core::error inject_event(const dcd_event& event) noexcept
    {
        return has_unreserved_room(1U) && m_events.push(event) ? core::error::ok
                                                               : core::error::queue_full;
    }

    /// @brief Simulate a bus reset: pending transfers complete as cancelled (queued first),
    ///        the current and pending address clear, stalls clear, suspend ends, then
    ///        bus_reset is queued.
    /// @param bus_speed Negotiated speed to report.
    /// @return @ref core::error::ok, or @ref core::error::queue_full (nothing changed) when no
    ///         unreserved slot is left for bus_reset.
    [[nodiscard]] core::error inject_bus_reset(const usb::speed bus_speed) noexcept
    {
        if (!has_unreserved_room(1U))
        {
            return core::error::queue_full;
        }
        cancel_all_pending();
        for (endpoint_state& ep : m_endpoints)
        {
            ep.stalled = false;
        }
        m_address = 0U;
        m_address_pending = false;
        m_suspended = false;
        dcd_event event{};
        event.type = dcd_event_type::bus_reset;
        event.bus_speed = bus_speed;
        return inject_event(event);
    }

    /// @brief Deliver a SETUP: cancel pending EP0 OUT then IN stages (USB-2.0 §5.5.5), discard
    ///        a pending SET_ADDRESS, clear the EP0 protocol stall (USB-2.0 §8.5.3.4), then
    ///        queue setup_received.
    /// @param setup SETUP data to deliver.
    /// @return @ref core::error::ok, or @ref core::error::queue_full (nothing changed) when no
    ///         unreserved slot is left for setup_received.
    [[nodiscard]] core::error inject_setup(const usb::setup_packet& setup) noexcept
    {
        if (!has_unreserved_room(1U))
        {
            return core::error::queue_full;
        }
        endpoint_state& ep0_out = m_endpoints[index_of(usb::endpoint_address{0x00U})];
        endpoint_state& ep0_in = m_endpoints[index_of(usb::endpoint_address{0x80U})];
        cancel_pending(ep0_out);
        cancel_pending(ep0_in);
        m_address_pending = false;
        ep0_out.stalled = false;
        ep0_in.stalled = false;
        dcd_event event{};
        event.type = dcd_event_type::setup_received;
        event.setup = setup;
        return inject_event(event);
    }

    /// @brief Queue a suspend event and enter the suspended state.
    /// @return @ref core::error::ok or @ref core::error::queue_full (state unchanged).
    [[nodiscard]] core::error inject_suspend() noexcept
    {
        return inject_power_event(dcd_event_type::suspend, true);
    }

    /// @brief Queue a resume event and leave the suspended state.
    /// @return @ref core::error::ok or @ref core::error::queue_full (state unchanged).
    [[nodiscard]] core::error inject_resume() noexcept
    {
        return inject_power_event(dcd_event_type::resume, false);
    }

    /// @brief Queue a start-of-frame event.
    /// @param frame_number Frame number to report.
    /// @return @ref core::error::ok or @ref core::error::queue_full.
    [[nodiscard]] core::error inject_sof(const uint16_t frame_number) noexcept
    {
        dcd_event event{};
        event.type = dcd_event_type::sof;
        event.frame_number = frame_number;
        return inject_event(event);
    }

    /// @brief Queue a VBUS change event.
    /// @param present New VBUS session state.
    /// @return @ref core::error::ok or @ref core::error::queue_full.
    [[nodiscard]] core::error inject_vbus(const bool present) noexcept
    {
        dcd_event event{};
        event.type = dcd_event_type::vbus_changed;
        event.vbus_present = present;
        return inject_event(event);
    }

    /// @brief Finish the pending transfer on @p address and queue its completion.
    /// @param address Endpoint with a pending transfer.
    /// @param actual_length Bytes the "bus" moved; at most the submitted buffer size.
    /// @param status Completion status to report.
    /// @return @ref core::error::ok, @ref core::error::not_found (nothing pending), or
    ///         @ref core::error::invalid_argument (length too large); on error the transfer
    ///         stays pending. The completion always fits in its reserved slot.
    /// @note A completion on EP0 IN decides a pending SET_ADDRESS: a successful zero-length
    ///       status stage commits it, any other result discards it (USB-2.0 §9.4.6).
    [[nodiscard]] core::error
    complete_transfer(const usb::endpoint_address address, const uint32_t actual_length,
                      const transfer_status status = transfer_status::completed) noexcept
    {
        if (!has_pending(address))
        {
            return core::error::not_found;
        }
        endpoint_state& ep = m_endpoints[index_of(address)];
        if (actual_length > ep.buffer.size())
        {
            return core::error::invalid_argument;
        }
        complete(ep, status, actual_length);
        return core::error::ok;
    }

    /// @brief Deliver host OUT data into the pending OUT buffer and complete it.
    /// @param address OUT endpoint with a pending transfer.
    /// @param data Bytes the host sent; copied to the start of the buffer.
    /// @return @ref core::error::ok, @ref core::error::not_found,
    ///         @ref core::error::invalid_argument (IN endpoint), or
    ///         @ref core::error::invalid_length (more data than buffer); on error nothing is
    ///         copied.
    [[nodiscard]] core::error complete_out_transfer(const usb::endpoint_address address,
                                                    const std::span<const uint8_t> data) noexcept
    {
        if (!has_pending(address))
        {
            return core::error::not_found;
        }
        endpoint_state& ep = m_endpoints[index_of(address)];
        if (address.dir() != usb::direction::out)
        {
            return core::error::invalid_argument;
        }
        if (data.size() > ep.buffer.size())
        {
            return core::error::invalid_length;
        }
        for (size_t i = 0U; i < data.size(); ++i)
        {
            ep.buffer[i] = data[i];
        }
        complete(ep, transfer_status::completed, static_cast<uint32_t>(data.size()));
        return core::error::ok;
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

    /// @brief Return true while attached to the bus.
    [[nodiscard]] bool is_connected() const noexcept
    {
        return m_connected;
    }

    /// @brief Return true while the bus is suspended.
    [[nodiscard]] bool is_suspended() const noexcept
    {
        return m_suspended;
    }

    /// @brief Return the address the device currently answers at (0 after init/reset).
    [[nodiscard]] uint8_t address() const noexcept
    {
        return m_address;
    }

    /// @brief Return the address awaiting its SET_ADDRESS status stage.
    /// @return The pending address, or @ref core::error::not_found when none is pending.
    [[nodiscard]] core::result<uint8_t> pending_address() const noexcept
    {
        if (!m_address_pending)
        {
            return core::error::not_found;
        }
        return m_pending_address;
    }

    /// @brief Return true if @p address is open.
    /// @param address Endpoint to query; invalid addresses are never open.
    [[nodiscard]] bool is_open(const usb::endpoint_address address) const noexcept
    {
        return address.is_valid() && m_endpoints[index_of(address)].open;
    }

    /// @brief Return true if @p address is open and halted.
    /// @param address Endpoint to query.
    [[nodiscard]] bool is_stalled(const usb::endpoint_address address) const noexcept
    {
        return is_open(address) && m_endpoints[index_of(address)].stalled;
    }

    /// @brief Return true if @p address has a transfer awaiting completion.
    /// @param address Endpoint to query.
    [[nodiscard]] bool has_pending(const usb::endpoint_address address) const noexcept
    {
        return is_open(address) && m_endpoints[index_of(address)].pending;
    }

    /// @brief Return the buffer of the pending transfer on @p address (empty if none).
    /// @param address Endpoint to query.
    [[nodiscard]] std::span<uint8_t>
    pending_buffer(const usb::endpoint_address address) const noexcept
    {
        return has_pending(address) ? m_endpoints[index_of(address)].buffer : std::span<uint8_t>{};
    }

    /// @brief Return the configuration of an open endpoint.
    /// @param address Endpoint to query.
    /// @return The configuration, or @ref core::error::not_found.
    [[nodiscard]] core::result<dcd_endpoint_config>
    endpoint_config(const usb::endpoint_address address) const noexcept
    {
        if (!is_open(address))
        {
            return core::error::not_found;
        }
        return m_endpoints[index_of(address)].config;
    }

    /// @brief Return the number of open endpoints other than EP0.
    [[nodiscard]] size_t open_endpoint_count() const noexcept
    {
        size_t count = 0U;
        for (size_t i = 2U; i < m_endpoints.size(); ++i)
        {
            count += m_endpoints[i].open ? 1U : 0U;
        }
        return count;
    }

    // ── call log ─────────────────────────────────────────────

    /// @brief Return the number of logged calls.
    [[nodiscard]] size_t call_count() const noexcept
    {
        return m_log.size();
    }

    /// @brief Return logged call @p index (0 = oldest), or @ref core::error::not_found.
    /// @param index Position in call order.
    [[nodiscard]] core::result<dcd_call> call(const size_t index) const noexcept
    {
        return m_log.at(index);
    }

    /// @brief Return the most recent logged call, or @ref core::error::not_found.
    [[nodiscard]] core::result<dcd_call> last_call() const noexcept
    {
        return m_log.last();
    }

    /// @brief Count logged calls of @p method.
    /// @param method Method to count.
    [[nodiscard]] size_t count_of(const dcd_method method) const noexcept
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
    struct endpoint_state
    {
        bool open{false};
        bool stalled{false};
        bool pending{false};
        dcd_endpoint_config config{};
        std::span<uint8_t> buffer{};
    };

    static constexpr size_t k_endpoint_slots = size_t{k_max_endpoint_numbers} * 2U;
    static constexpr uint16_t k_max_packet_size_mask = 0x07FFU; // Table 9-13 bits 10..0.
    static constexpr uint8_t k_max_transactions_per_microframe = 3U;

    // Index layout: number * 2 + direction. Only valid addresses (reserved bits clear) may be
    // passed; number() masks to 0..15 so the index is always in range.
    [[nodiscard]] static constexpr size_t index_of(const usb::endpoint_address address) noexcept
    {
        return (size_t{address.number()} * 2U) + (address.dir() == usb::direction::in ? 1U : 0U);
    }

    [[nodiscard]] core::error forced(const dcd_method method) noexcept
    {
        const auto slot = static_cast<size_t>(method);
        const core::error once = m_one_shot[slot];
        m_one_shot[slot] = core::error::ok;
        return once != core::error::ok ? once : m_sticky[slot];
    }

    [[nodiscard]] core::error finish(dcd_call& call, const core::error err) noexcept
    {
        call.result = err;
        m_log.record(call);
        return err;
    }

    [[nodiscard]] core::error validate_open(const dcd_endpoint_config& config) const noexcept
    {
        const usb::endpoint_address address = config.address;
        if (!m_initialised)
        {
            return core::error::invalid_state;
        }
        if (!address.is_valid() || address.number() >= m_caps.endpoint_count ||
            config.type == usb::transfer_type::control || config.max_packet_size == 0U ||
            config.max_packet_size > k_max_packet_size_mask ||
            config.transactions_per_microframe == 0U ||
            config.transactions_per_microframe > k_max_transactions_per_microframe)
        {
            // EP0 is reported as already open before its control type is judged.
            return address.is_valid() && address.number() == 0U ? core::error::already_exists
                                                                : core::error::invalid_argument;
        }
        return is_open(address) ? core::error::already_exists : core::error::ok;
    }

    [[nodiscard]] core::error validate_submit(const usb::endpoint_address address) const noexcept
    {
        if (!m_initialised)
        {
            return core::error::invalid_state;
        }
        if (!address.is_valid())
        {
            return core::error::invalid_argument;
        }
        const endpoint_state& ep = m_endpoints[index_of(address)];
        return !ep.open     ? core::error::not_found
               : ep.stalled ? core::error::stall
               : ep.pending ? core::error::busy
                            : core::error::ok;
    }

    [[nodiscard]] core::error set_halt(const dcd_method method, const usb::endpoint_address address,
                                       const bool halted) noexcept
    {
        dcd_call call{};
        call.method = method;
        call.endpoint = address;
        core::error err = forced(method);
        if (err == core::error::ok)
        {
            err = !m_initialised      ? core::error::invalid_state
                  : !is_open(address) ? core::error::not_found
                                      : core::error::ok;
        }
        if (err == core::error::ok)
        {
            m_endpoints[index_of(address)].stalled = halted;
        }
        return finish(call, err);
    }

    [[nodiscard]] core::error inject_power_event(const dcd_event_type type,
                                                 const bool suspended) noexcept
    {
        dcd_event event{};
        event.type = type;
        const core::error err = inject_event(event);
        if (err == core::error::ok)
        {
            m_suspended = suspended;
        }
        return err;
    }

    // Every pending transfer owns one queue slot for its completion (DD-009); scripted events
    // may only use what is left, so the queue can never overflow on a completion.
    [[nodiscard]] bool has_unreserved_room(const size_t needed) const noexcept
    {
        return m_events.size() + pending_count() + needed <= EventCapacity;
    }

    [[nodiscard]] size_t pending_count() const noexcept
    {
        size_t count = 0U;
        for (const endpoint_state& ep : m_endpoints)
        {
            count += (ep.open && ep.pending) ? 1U : 0U;
        }
        return count;
    }

    void complete(endpoint_state& ep, const transfer_status status,
                  const uint32_t actual_length) noexcept
    {
        dcd_event event{};
        event.type = dcd_event_type::transfer_complete;
        event.endpoint = ep.config.address;
        event.status = status;
        event.actual_length = actual_length;
        const bool is_ep0_in = ep.config.address == usb::endpoint_address{0x80U};
        if (is_ep0_in && m_address_pending)
        {
            // SET_ADDRESS has no data stage, so the next EP0 IN is its status stage.
            if (status == transfer_status::completed && ep.buffer.empty())
            {
                m_address = m_pending_address;
            }
            m_address_pending = false;
        }
        ep.pending = false;
        ep.buffer = {};
        // Cannot fail: this transfer's slot was reserved when it was accepted.
        [[maybe_unused]] const bool queued = m_events.push(event);
    }

    void cancel_pending(endpoint_state& ep) noexcept
    {
        if (ep.open && ep.pending)
        {
            complete(ep, transfer_status::cancelled, 0U);
        }
    }

    void cancel_all_pending() noexcept
    {
        for (endpoint_state& ep : m_endpoints)
        {
            cancel_pending(ep);
        }
    }

    dcd_capabilities m_caps;
    std::array<endpoint_state, k_endpoint_slots> m_endpoints{};
    std::array<core::error, k_dcd_method_count> m_sticky{};
    std::array<core::error, k_dcd_method_count> m_one_shot{};
    detail::fixed_queue<dcd_event, EventCapacity> m_events{};
    detail::call_log<dcd_call, LogCapacity> m_log{};
    uint8_t m_address{0U};
    uint8_t m_pending_address{0U};
    bool m_address_pending{false};
    bool m_initialised{false};
    bool m_connected{false};
    bool m_suspended{false};
};

} // namespace iris::pal::mock
