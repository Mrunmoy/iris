// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file host_stack.cpp
/// @brief Host enumerator (USB-HOST-001).
/// @note Spec: USB-2.0 (`usb_20.pdf`) §7.1.7.3 debounce ≥100 ms (printed p.178);
///       §7.1.7.5 reset ≥10 ms + recovery (printed pp.180–181); §9.1.2 / §9.4.6 address
///       assignment (printed pp.271–272, p.256). Hub TT routes: §11.14.

#include "iris/host/host_stack.hpp"

#include "iris/core/byte_order.hpp"
#include "iris/usb/ch9.hpp"
#include "iris/usb/descriptors.hpp"

// ── implementation ───────────────────────────────────────────

namespace iris::host
{
namespace
{

[[nodiscard]] core::error map_transfer_status(const pal::hcd_transfer_status status) noexcept
{
    switch (status)
    {
        case pal::hcd_transfer_status::completed: return core::error::ok;
        case pal::hcd_transfer_status::stalled: return core::error::stall;
        case pal::hcd_transfer_status::cancelled: return core::error::cancelled;
        case pal::hcd_transfer_status::timeout: return core::error::timeout;
        case pal::hcd_transfer_status::crc_error: return core::error::crc_error;
        case pal::hcd_transfer_status::babble: return core::error::babble;
        case pal::hcd_transfer_status::data_toggle_error: return core::error::data_toggle_mismatch;
        case pal::hcd_transfer_status::failed: return core::error::transaction_error;
    }
    return core::error::io_error;
}

} // namespace

host_stack_core::host_stack_core(pal::host_controller& controller, pal::monotonic_clock& clock,
                                 const std::span<class_driver_slot> drivers) noexcept
    : m_controller(controller)
    , m_clock(clock)
    , m_drivers(drivers)
{
    m_address_used[0] = true; // Address 0 is the default address; never assign it.
}

core::error host_stack_core::start() noexcept
{
    if (m_started)
    {
        return core::error::invalid_state;
    }
    const core::error init_err = m_controller.init();
    if (init_err != core::error::ok)
    {
        return init_err;
    }
    const pal::hcd_capabilities caps = m_controller.capabilities();
    m_root_ports = caps.root_port_count;
    if (m_root_ports == 0U || m_root_ports > k_max_ports)
    {
        return core::error::invalid_argument;
    }
    for (uint8_t port = 1U; port <= m_root_ports; ++port)
    {
        const core::error power_err = m_controller.set_port_power(port, true);
        if (power_err != core::error::ok)
        {
            core::error rollback_error = core::error::ok;
            for (uint8_t previous = 1U; previous < port; ++previous)
            {
                const core::error err = m_controller.set_port_power(previous, false);
                if (err != core::error::ok)
                {
                    rollback_error = err;
                }
            }
            return rollback_error == core::error::ok ? power_err : rollback_error;
        }
    }
    m_started = true;
    return core::error::ok;
}

core::error host_stack_core::stop() noexcept
{
    if (!m_started)
    {
        return core::error::ok;
    }
    m_stopping = true;
    m_error = core::error::ok;
    for (uint8_t i = 0U; i < k_max_devices; ++i)
    {
        fail_port(i, core::error::ok);
        if (i >= m_root_ports)
        {
            continue;
        }
        const core::error err = m_controller.set_port_power(static_cast<uint8_t>(i + 1U), false);
        if (err != core::error::ok)
        {
            m_error = err;
        }
    }
    for (const class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner != nullptr)
        {
            const core::error err = m_controller.cancel_transfer(transfer.handle);
            if (err != core::error::ok && err != core::error::not_found)
            {
                m_error = err;
            }
        }
    }
    // Buffers remain owned by the stack until the controller returns each completion.
    for (size_t n = 0; n < k_max_events_per_poll; ++n)
    {
        pal::hcd_event event{};
        if (!m_controller.poll_event(event))
        {
            break;
        }
        if (event.type == pal::hcd_event_type::transfer_complete)
        {
            on_transfer_event(event);
        }
    }
    for (const port_slot& slot : m_ports)
    {
        if (slot.transfer_inflight)
        {
            return m_error == core::error::ok ? core::error::busy : m_error;
        }
    }
    for (const class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner != nullptr)
        {
            return m_error == core::error::ok ? core::error::busy : m_error;
        }
    }
    m_scheduler.reset();
    m_started = false;
    m_stopping = false;
    return m_error;
}

void host_stack_core::set_listener(host_listener* const listener) noexcept
{
    m_listener = listener;
}

core::error host_stack_core::register_class_driver(const uint8_t match_class,
                                                   const uint8_t match_sub_class,
                                                   const uint8_t match_protocol,
                                                   class_driver& driver) noexcept
{
    for (class_driver_slot& slot : m_drivers)
    {
        if (slot.driver == nullptr)
        {
            slot.driver = &driver;
            slot.match_class = match_class;
            slot.match_sub_class = match_sub_class;
            slot.match_protocol = match_protocol;
            return core::error::ok;
        }
    }
    return core::error::table_full;
}

core::error host_stack_core::poll() noexcept
{
    if (!m_started)
    {
        return core::error::invalid_state;
    }

    m_error = core::error::ok;
    for (size_t n = 0U; n < k_max_events_per_poll; ++n)
    {
        pal::hcd_event event{};
        if (!m_controller.poll_event(event))
        {
            break;
        }
        switch (event.type)
        {
            case pal::hcd_event_type::port_connected:
            case pal::hcd_event_type::port_disconnected:
            case pal::hcd_event_type::port_reset_complete:
            case pal::hcd_event_type::port_overcurrent: on_port_event(event); break;
            case pal::hcd_event_type::transfer_complete: on_transfer_event(event); break;
        }
    }

    for (uint8_t i = 0U; i < k_max_devices; ++i)
    {
        if (!m_stopping)
        {
            advance_port(i);
        }
    }
    return m_error;
}

uint8_t host_stack_core::address_on_port(const uint8_t root_port) const noexcept
{
    const uint8_t index = port_index(root_port);
    if (index >= m_root_ports)
    {
        return 0U;
    }
    return m_ports[index].address;
}

device_attach_state host_stack_core::state_on_port(const uint8_t root_port) const noexcept
{
    const uint8_t index = port_index(root_port);
    if (index >= m_root_ports)
    {
        return device_attach_state::detached;
    }
    return m_ports[index].state;
}

void host_stack_core::on_port_event(const pal::hcd_event& event) noexcept
{
    const uint8_t index = port_index(event.port);
    if (index >= m_root_ports)
    {
        return;
    }
    port_slot& slot = m_ports[index];

    if (event.type == pal::hcd_event_type::port_disconnected ||
        event.type == pal::hcd_event_type::port_overcurrent)
    {
        fail_port(index, core::error::ok);
        if (event.type == pal::hcd_event_type::port_overcurrent)
        {
            const core::error err = m_controller.set_port_power(event.port, false);
            if (err != core::error::ok)
            {
                m_error = err;
            }
        }
        return;
    }

    if (event.type == pal::hcd_event_type::port_connected)
    {
        if (m_stopping)
        {
            return;
        }
        if (slot.phase == enum_phase::draining)
        {
            slot.reconnect_pending = true;
            return;
        }
        if (slot.phase != enum_phase::idle && slot.phase != enum_phase::configured)
        {
            return;
        }
        unbind_port(slot);
        if (slot.address != 0U)
        {
            m_address_used[slot.address] = false;
        }
        slot = port_slot{};
        slot.root_port = event.port;
        slot.phase = enum_phase::debounce;
        slot.state = device_attach_state::attached;
        slot.phase_deadline = m_clock.now_us() + k_attach_debounce_us;
        notify(event.port, 0U, device_attach_state::attached, usb::speed::full);
        return;
    }

    if (event.type == pal::hcd_event_type::port_reset_complete &&
        slot.phase == enum_phase::resetting)
    {
        slot.speed = event.device_speed;
        slot.ep0_mps = slot.speed == usb::speed::high ? 64U : 8U;
        slot.state = device_attach_state::defaulted;
        slot.phase = enum_phase::reset_recovery;
        slot.phase_deadline = m_clock.now_us() + k_reset_recovery_us;
        notify(event.port, 0U, device_attach_state::defaulted, slot.speed);
    }
}

void host_stack_core::on_transfer_event(const pal::hcd_event& event) noexcept
{
    for (uint8_t i = 0U; i < k_max_devices; ++i)
    {
        port_slot& slot = m_ports[i];
        if (!slot.transfer_inflight || !(slot.pending == event.handle))
        {
            continue;
        }
        slot.transfer_inflight = false;
        if (slot.phase == enum_phase::draining)
        {
            const uint8_t root_port = slot.root_port;
            const bool reconnect = slot.reconnect_pending && !m_stopping;
            slot = port_slot{};
            if (reconnect)
            {
                slot.root_port = root_port;
                slot.phase = enum_phase::debounce;
                slot.state = device_attach_state::attached;
                slot.phase_deadline = m_clock.now_us() + k_attach_debounce_us;
            }
            return;
        }
        const core::error status = map_transfer_status(event.status);
        if (status != core::error::ok)
        {
            fail_port(i, status);
            return;
        }

        const uint8_t port = static_cast<uint8_t>(i + 1U);
        switch (slot.phase)
        {
            case enum_phase::get_device_partial:
            {
                // USB-2.0 §5.5.3 / §9.6.1: first 8 bytes carry bMaxPacketSize0 at offset 7.
                if (event.actual_length < 8U)
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                const uint8_t mps = slot.buffer[7];
                if ((slot.speed == usb::speed::low && mps != 8U) ||
                    (slot.speed == usb::speed::high && mps != 64U) ||
                    (mps != 8U && mps != 16U && mps != 32U && mps != 64U))
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                slot.ep0_mps = mps;
                const uint8_t address = allocate_address();
                if (address == 0U)
                {
                    fail_port(i, core::error::table_full);
                    return;
                }
                slot.address = address;
                m_address_used[address] = true;
                slot.setup =
                    usb::setup_packet{0x00U, usb::ch9::k_request_set_address, address, 0U, 0U};
                slot.phase = enum_phase::set_address;
                submit_or_fail(slot, port, false, {});
                break;
            }
            case enum_phase::set_address:
                slot.state = device_attach_state::addressed;
                notify(slot.root_port, slot.address, device_attach_state::addressed, slot.speed);
                slot.phase = enum_phase::set_address_recovery;
                slot.phase_deadline = m_clock.now_us() + k_set_address_recovery_us;
                m_addr0_port = 0U;
                break;
            case enum_phase::get_device_full:
                if (event.actual_length < 18U || slot.buffer[0] != 18U || slot.buffer[1] != 1U ||
                    slot.buffer[17] == 0U || slot.buffer[7] != slot.ep0_mps)
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                slot.setup = usb::setup_packet{
                    0x80U, usb::ch9::k_request_get_descriptor,
                    static_cast<uint16_t>(usb::ch9::k_descriptor_configuration << 8U), 0U, 9U};
                slot.phase = enum_phase::get_config;
                submit_or_fail(slot, port, true, std::span<uint8_t>{slot.buffer}.first(9U));
                break;
            case enum_phase::get_config:
            {
                if (event.actual_length < 9U || slot.buffer[0] != 9U ||
                    slot.buffer[1] != usb::ch9::k_descriptor_configuration)
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                // Full-config re-read: next_iface == 0xFF means the previous step already
                // captured configuration_value / iface_count from the 9-byte header.
                if (slot.next_iface != 0xFFU)
                {
                    const core::result<uint16_t> total =
                        core::load_le16(std::span<const uint8_t>{slot.buffer}.first(9U), 2U);
                    if (!total.has_value())
                    {
                        fail_port(i, total.err());
                        return;
                    }
                    slot.config_total_length = total.value();
                    if (total.value() > k_ep0_scratch)
                    {
                        fail_port(i, core::error::no_buffer);
                        return;
                    }
                    if (total.value() < 9U || slot.buffer[5] == 0U ||
                        static_cast<uint16_t>(slot.buffer[8]) * 2U > m_port_power_budget_ma)
                    {
                        fail_port(i, core::error::malformed);
                        return;
                    }
                    slot.configuration_value = slot.buffer[5];
                    slot.iface_count = slot.buffer[4];
                    if (slot.config_total_length > 9U && slot.config_total_length <= k_ep0_scratch)
                    {
                        slot.setup = usb::setup_packet{
                            0x80U, usb::ch9::k_request_get_descriptor,
                            static_cast<uint16_t>(usb::ch9::k_descriptor_configuration << 8U), 0U,
                            slot.config_total_length};
                        slot.next_iface = 0xFFU;
                        submit_or_fail(
                            slot, port, true,
                            std::span<uint8_t>{slot.buffer}.first(slot.config_total_length));
                        break;
                    }
                }
                const core::result<uint16_t> confirmed_total = core::load_le16(slot.buffer, 2U);
                if (!confirmed_total.has_value() ||
                    confirmed_total.value() != slot.config_total_length ||
                    slot.buffer[5] != slot.configuration_value ||
                    static_cast<uint16_t>(slot.buffer[8]) * 2U > m_port_power_budget_ma)
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                if (event.actual_length < slot.config_total_length)
                {
                    fail_port(i, core::error::malformed);
                    return;
                }
                for (size_t offset = 0U; offset < slot.config_total_length;)
                {
                    if (offset + 2U > slot.config_total_length || slot.buffer[offset] < 2U ||
                        offset + slot.buffer[offset] > slot.config_total_length ||
                        (slot.buffer[offset + 1U] == 4U && slot.buffer[offset] < 9U))
                    {
                        fail_port(i, core::error::malformed);
                        return;
                    }
                    offset += slot.buffer[offset];
                }
                slot.setup = usb::setup_packet{0x00U, usb::ch9::k_request_set_configuration,
                                               slot.configuration_value, 0U, 0U};
                slot.phase = enum_phase::set_config;
                slot.next_iface = 0U;
                submit_or_fail(slot, port, false, {});
                break;
            }
            case enum_phase::set_config:
            {
                slot.state = device_attach_state::configured;
                slot.phase = enum_phase::configured;
                // Bind class drivers from interface descriptors when the full tree is present.
                if (slot.config_total_length > 9U)
                {
                    size_t offset = 0U;
                    while (offset + 2U <= slot.config_total_length)
                    {
                        const uint8_t length = slot.buffer[offset];
                        const uint8_t type = slot.buffer[offset + 1U];
                        if (length < 2U || offset + length > slot.config_total_length)
                        {
                            break;
                        }
                        if (type == usb::ch9::k_descriptor_interface && length >= 9U &&
                            slot.buffer[offset + 3U] == 0U)
                        {
                            interface_binding binding{};
                            binding.device_address = slot.address;
                            binding.configuration_value = slot.configuration_value;
                            binding.interface_number = slot.buffer[offset + 2U];
                            binding.alternate_setting = slot.buffer[offset + 3U];
                            binding.interface_class = slot.buffer[offset + 5U];
                            binding.interface_sub_class = slot.buffer[offset + 6U];
                            binding.interface_protocol = slot.buffer[offset + 7U];
                            binding.bus_speed = slot.speed;
                            binding.root_port = slot.root_port;
                            binding.ep0_mps = slot.ep0_mps;
                            binding.split = slot.split;
                            binding.config_descriptor = {slot.buffer.data(),
                                                         slot.config_total_length};
                            for (class_driver_slot& driver_slot : m_drivers)
                            {
                                if (driver_slot.driver == nullptr)
                                {
                                    continue;
                                }
                                const bool class_ok =
                                    driver_slot.match_class == 0xFFU ||
                                    driver_slot.match_class == binding.interface_class;
                                const bool sub_ok =
                                    driver_slot.match_sub_class == 0xFFU ||
                                    driver_slot.match_sub_class == binding.interface_sub_class;
                                const bool proto_ok =
                                    driver_slot.match_protocol == 0xFFU ||
                                    driver_slot.match_protocol == binding.interface_protocol;
                                if (class_ok && sub_ok && proto_ok)
                                {
                                    if (slot.binding_count == slot.bindings.size())
                                    {
                                        fail_port(i, core::error::table_full);
                                        return;
                                    }
                                    const core::error err = driver_slot.driver->on_bound(binding);
                                    if (err != core::error::ok)
                                    {
                                        fail_port(i, err);
                                        return;
                                    }
                                    binding.config_descriptor = {};
                                    slot.bindings[slot.binding_count++] =
                                        bound_driver{driver_slot.driver, binding};
                                    break;
                                }
                            }
                        }
                        offset += length;
                    }
                }
                notify(slot.root_port, slot.address, device_attach_state::configured, slot.speed);
                break;
            }
            default: break;
        }
        return;
    }
    for (class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner != nullptr && transfer.handle == event.handle)
        {
            class_driver* owner = transfer.owner;
            transfer = {};
            owner->on_transfer_complete(event.handle, event.status, event.actual_length);
            return;
        }
    }
}

void host_stack_core::advance_port(const uint8_t port_index) noexcept
{
    port_slot& slot = m_ports[port_index];
    if (slot.transfer_inflight)
    {
        return;
    }
    const uint8_t port = static_cast<uint8_t>(port_index + 1U);
    const core::timestamp_us now = m_clock.now_us();

    if (slot.phase == enum_phase::debounce && now >= slot.phase_deadline && m_addr0_port == 0U)
    {
        m_addr0_port = port;
        slot.phase = enum_phase::resetting;
        slot.phase_deadline = now + k_reset_timeout_us;
        const core::error err = m_controller.reset_port(port);
        if (err != core::error::ok)
        {
            fail_port(port_index, err);
        }
        return;
    }

    if (slot.phase == enum_phase::resetting && now >= slot.phase_deadline)
    {
        fail_port(port_index, core::error::timeout);
        return;
    }
    if (slot.phase == enum_phase::set_address_recovery && now >= slot.phase_deadline)
    {
        slot.setup = usb::setup_packet{0x80U, usb::ch9::k_request_get_descriptor, 0x0100U, 0U, 18U};
        slot.phase = enum_phase::get_device_full;
        submit_or_fail(slot, port, true, std::span<uint8_t>{slot.buffer}.first(18U));
        return;
    }
    if (slot.phase == enum_phase::reset_recovery && now >= slot.phase_deadline &&
        (m_addr0_port == 0U || m_addr0_port == port))
    {
        m_addr0_port = port;
        slot.setup =
            usb::setup_packet{0x80U, usb::ch9::k_request_get_descriptor,
                              static_cast<uint16_t>(usb::ch9::k_descriptor_device << 8U), 0U, 8U};
        slot.phase = enum_phase::get_device_partial;
        submit_or_fail(slot, port, true, std::span<uint8_t>{slot.buffer}.first(8U));
    }
}

core::error host_stack_core::submit_control(port_slot& slot, const uint8_t /*port*/,
                                            const bool /*in*/,
                                            const std::span<uint8_t> data) noexcept
{
    pal::hcd_transfer_request request{};
    // Address 0 until SET_ADDRESS Status completes; afterwards use the assigned address.
    request.device_address =
        (slot.phase == enum_phase::get_device_partial || slot.phase == enum_phase::set_address)
            ? 0U
            : slot.address;
    // Control submissions address EP0 OUT; direction comes from bmRequestType / wLength
    // (USB-2.0 §8.5.3 / sim_bus contract).
    request.endpoint = usb::endpoint_address{};
    request.type = usb::transfer_type::control;
    request.device_speed = slot.speed;
    request.max_packet_size = slot.ep0_mps;
    request.root_port = slot.root_port;
    request.split = slot.split;
    request.setup = &slot.setup;
    request.buffer = data;
    const core::result<pal::hcd_transfer_handle> handle = m_controller.submit_transfer(request);
    if (!handle.has_value())
    {
        return handle.err();
    }
    slot.pending = handle.value();
    slot.transfer_inflight = true;
    return core::error::ok;
}

void host_stack_core::submit_or_fail(port_slot& slot, const uint8_t port, const bool in,
                                     const std::span<uint8_t> data) noexcept
{
    const core::error err = submit_control(slot, port, in, data);
    if (err != core::error::ok)
    {
        fail_port(static_cast<uint8_t>(port - 1U), err);
    }
}

void host_stack_core::fail_port(const uint8_t port_index, const core::error reason) noexcept
{
    port_slot& slot = m_ports[port_index];
    const uint8_t port = static_cast<uint8_t>(port_index + 1U);
    const uint8_t root_port = slot.root_port;
    for (uint8_t child = k_max_ports; child < k_max_devices; ++child)
    {
        if (m_ports[child].hub_address != 0U && m_ports[child].hub_address == slot.address)
        {
            fail_port(child, core::error::ok);
        }
    }
    unbind_port(slot);
    if (slot.address != 0U)
    {
        m_address_used[slot.address] = false;
    }
    if (port_index < m_root_ports && reason != core::error::ok && reason != core::error::cancelled)
    {
        const core::error err = m_controller.set_port_power(port, false);
        if (err != core::error::ok)
        {
            m_error = err;
        }
    }
    if (m_addr0_port == port)
    {
        m_addr0_port = 0U;
    }
    if (slot.transfer_inflight)
    {
        if (slot.phase != enum_phase::draining)
        {
            const core::error err = m_controller.cancel_transfer(slot.pending);
            if (err != core::error::ok && err != core::error::not_found)
            {
                m_error = err;
            }
        }
        slot.phase = enum_phase::draining;
        slot.state = device_attach_state::detached;
        slot.address = 0U;
    }
    else
    {
        slot = port_slot{};
    }
    if (reason != core::error::ok && m_listener != nullptr)
    {
        m_listener->on_enumeration_failed(root_port, reason);
    }
    if (root_port != 0U)
    {
        notify(root_port, 0U, device_attach_state::detached, usb::speed::full);
    }
}

void host_stack_core::notify(const uint8_t port, const uint8_t address,
                             const device_attach_state state, const usb::speed speed) noexcept
{
    if (m_listener != nullptr)
    {
        m_listener->on_device_state(port, address, state, speed);
    }
}

uint8_t host_stack_core::allocate_address() noexcept
{
    for (uint8_t address = 1U; address < 128U; ++address)
    {
        if (!m_address_used[address])
        {
            return address;
        }
    }
    return 0U;
}

void host_stack_core::unbind_port(port_slot& slot) noexcept
{
    for (class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner != nullptr && transfer.address == slot.address)
        {
            const core::error err = m_controller.cancel_transfer(transfer.handle);
            if (err != core::error::ok && err != core::error::not_found)
            {
                m_error = err;
            }
        }
    }
    for (size_t i = 0U; i < slot.binding_count; ++i)
    {
        slot.bindings[i].driver->on_unbound(slot.bindings[i].binding);
    }
    slot.binding_count = 0U;
}

// ── class transfers and hub attachment ─────────────────────────

core::result<pal::hcd_transfer_handle>
host_stack_core::submit_class_transfer(class_driver& owner,
                                       const pal::hcd_transfer_request& request) noexcept
{
    if (!m_started || m_stopping)
    {
        return core::error::invalid_state;
    }
    for (class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner == nullptr)
        {
            const core::result<pal::hcd_transfer_handle> result =
                m_controller.submit_transfer(request);
            if (result.has_value())
            {
                transfer = {&owner, result.value(), request.device_address};
            }
            return result;
        }
    }
    return core::error::no_buffer;
}

core::error host_stack_core::cancel_class_transfer(pal::hcd_transfer_handle handle) noexcept
{
    for (const class_transfer& transfer : m_class_transfers)
    {
        if (transfer.owner != nullptr && transfer.handle == handle)
        {
            return m_controller.cancel_transfer(handle);
        }
    }
    return core::error::not_found;
}

core::error host_stack_core::attach_hub_device(uint8_t root_port, uint8_t hub_address,
                                               uint8_t hub_port, usb::speed speed) noexcept
{
    if (!m_started || m_stopping)
    {
        return core::error::invalid_state;
    }
    if (root_port == 0U || root_port > m_root_ports || hub_address == 0U || hub_address > 127U ||
        hub_port == 0U || hub_port > 31U || speed > usb::speed::high)
    {
        return core::error::invalid_argument;
    }
    const port_slot* parent = nullptr;
    for (const port_slot& slot : m_ports)
    {
        if (slot.hub_address == hub_address && slot.hub_port == hub_port)
        {
            return core::error::already_exists;
        }
        if (slot.address == hub_address && slot.phase == enum_phase::configured &&
            slot.root_port == root_port)
        {
            parent = &slot;
        }
    }
    if (parent == nullptr)
    {
        return core::error::not_found;
    }
    for (size_t i = k_max_ports; i < k_max_devices; ++i)
    {
        port_slot& slot = m_ports[i];
        if (slot.phase == enum_phase::idle)
        {
            slot = {};
            slot.root_port = root_port;
            slot.hub_address = hub_address;
            slot.hub_port = hub_port;
            slot.speed = speed;
            slot.ep0_mps = speed == usb::speed::high ? 64U : 8U;
            // USB-2.0 §11.14: inherit an upstream TT through a full-speed hub.
            slot.split = speed == usb::speed::high
                             ? pal::hcd_split_route{}
                             : (parent->speed == usb::speed::high
                                    ? pal::hcd_split_route{hub_address, hub_port}
                                    : parent->split);
            slot.phase = enum_phase::reset_recovery;
            slot.state = device_attach_state::defaulted;
            slot.phase_deadline = m_clock.now_us() + k_reset_recovery_us;
            return core::error::ok;
        }
    }
    return core::error::table_full;
}

core::error host_stack_core::detach_hub_device(uint8_t hub_address, uint8_t hub_port) noexcept
{
    for (uint8_t i = k_max_ports; i < k_max_devices; ++i)
    {
        if (m_ports[i].hub_address == hub_address && m_ports[i].hub_port == hub_port &&
            hub_address != 0U)
        {
            fail_port(i, core::error::ok);
            return core::error::ok;
        }
    }
    return core::error::not_found;
}

uint8_t host_stack_core::address_on_hub_port(uint8_t hub_address, uint8_t hub_port) const noexcept
{
    for (size_t i = k_max_ports; i < k_max_devices; ++i)
    {
        if (m_ports[i].hub_address == hub_address && m_ports[i].hub_port == hub_port &&
            hub_address != 0U)
        {
            return m_ports[i].address;
        }
    }
    return 0U;
}

uint8_t host_stack_core::port_index(const uint8_t root_port) noexcept
{
    return root_port == 0U ? 0xFFU : static_cast<uint8_t>(root_port - 1U);
}

} // namespace iris::host
