// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Device state machine, event loop, and endpoint table. The Chapter 9 request dispatcher is in
// ch9_handler.cpp. Spec: USB-2.0 §9.1.1 (p.239-243), Figure 9-1 (p.240); printed pages.

#include "iris/device/device_stack.hpp"

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/control_pipe.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/detail/ch9.hpp"
#include "iris/device/device_state.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/setup_packet.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::device
{
namespace
{

// ── file-local ───────────────────────────────────────────────

[[nodiscard]] constexpr bool valid_ep0_max_packet_size(const uint8_t size) noexcept
{
    // USB-2.0 Table 9-8 (p.263): only 8, 16, 32, or 64 are valid.
    return size == 8U || size == 16U || size == 32U || size == 64U;
}

} // namespace

// ── construction ─────────────────────────────────────────────

device_stack_core::device_stack_core(pal::device_controller& controller,
                                     const descriptor_provider& descriptors,
                                     const std::span<interface_handler_slot> handler_slots,
                                     const std::span<uint8_t> alternate_settings,
                                     const std::span<uint8_t> ep0_buffer) noexcept
    : m_controller(controller)
    , m_descriptors(descriptors)
    , m_handler_slots(handler_slots)
    , m_alternate_settings(alternate_settings)
    , m_pipe(controller, ep0_buffer)
{
}

// ── lifecycle ────────────────────────────────────────────────

core::error device_stack_core::start() noexcept
{
    if (m_state != device_state::detached)
    {
        return core::error::invalid_state;
    }
    core::error err = m_controller.init();
    if (err == core::error::ok)
    {
        err = m_controller.connect();
    }
    if (err != core::error::ok)
    {
        return err;
    }
    m_pipe.abort();
    m_address = 0U;
    m_remote_wakeup_enabled = false;
    m_post_status = post_status_action::none;
    m_write_handler = nullptr;
    // §9.1.1.1: attaching is the first state the specification addresses.
    set_state(device_state::attached);
    return core::error::ok;
}

core::error device_stack_core::stop() noexcept
{
    if (m_state == device_state::detached)
    {
        return core::error::invalid_state;
    }
    m_poll_error = core::error::ok;
    deconfigure(device_state::detached);
    const core::error close_err = m_poll_error;
    const core::error err = m_controller.disconnect();
    return close_err != core::error::ok ? close_err : err;
}

// ── registration ─────────────────────────────────────────────

core::error device_stack_core::register_interface_handler(const uint8_t interface_number,
                                                          control_handler& handler) noexcept
{
    interface_handler_slot* free_slot = nullptr;
    for (interface_handler_slot& slot : m_handler_slots)
    {
        if (slot.handler == nullptr)
        {
            free_slot = free_slot == nullptr ? &slot : free_slot;
        }
        else if (slot.interface_number == interface_number)
        {
            return core::error::already_exists;
        }
    }
    if (free_slot == nullptr)
    {
        return core::error::table_full;
    }
    free_slot->handler = &handler;
    free_slot->interface_number = interface_number;
    return core::error::ok;
}

core::error device_stack_core::register_device_handler(control_handler& handler) noexcept
{
    if (m_device_handler != nullptr)
    {
        return core::error::already_exists;
    }
    m_device_handler = &handler;
    return core::error::ok;
}

void device_stack_core::set_listener(device_listener* const listener) noexcept
{
    m_listener = listener;
}

// ── events ───────────────────────────────────────────────────

core::error device_stack_core::poll() noexcept
{
    m_poll_error = core::error::ok;
    for (size_t i = 0U; i < k_max_events_per_poll; ++i)
    {
        queued_event queued{};
        if (m_closed_events.pop(queued))
        {
            if (queued.completion)
            {
                if (queued.owner != nullptr)
                {
                    queued.owner->on_transfer_complete(queued.event);
                }
                else if (queued.listener != nullptr)
                {
                    queued.listener->on_transfer_complete(queued.event);
                }
            }
            else
            {
                handle_event(queued.event);
            }
            continue;
        }
        if (m_close_barrier)
        {
            capture_close_events();
            if (!m_closed_events.empty())
            {
                continue;
            }
            if (m_close_barrier)
            {
                break;
            }
        }
        pal::dcd_event event{};
        if (!m_controller.poll_event(event))
        {
            break;
        }
        handle_event(event);
    }
    return m_poll_error;
}

// ── power ────────────────────────────────────────────────────

core::error device_stack_core::request_remote_wakeup() noexcept
{
    if (!m_suspended)
    {
        return core::error::invalid_state;
    }
    // §9.2.5.2 (p.245): the host enables and disables the capability.
    if (!m_remote_wakeup_enabled)
    {
        return core::error::unsupported;
    }
    const core::error err = m_controller.remote_wakeup();
    if (err == core::error::ok)
    {
        set_suspended(false);
    }
    return err;
}

// ── endpoints ────────────────────────────────────────────────

core::error device_stack_core::halt_endpoint(const usb::endpoint_address address) noexcept
{
    endpoint_slot* const slot = open_slot(address);
    if (slot == nullptr)
    {
        return core::error::not_found;
    }
    const core::error err = m_controller.stall_endpoint(address);
    if (err == core::error::ok)
    {
        slot->halted = true;
    }
    return err;
}

core::error device_stack_core::clear_endpoint_halt(const usb::endpoint_address address) noexcept
{
    endpoint_slot* const slot = open_slot(address);
    if (slot == nullptr)
    {
        return core::error::not_found;
    }
    const core::error err = m_controller.clear_stall(address);
    if (err == core::error::ok)
    {
        slot->halted = false;
    }
    return err;
}

core::result<bool>
device_stack_core::endpoint_halted(const usb::endpoint_address address) const noexcept
{
    const endpoint_slot* const slot = open_slot(address);
    if (slot == nullptr)
    {
        return core::error::not_found;
    }
    return slot->halted;
}

// ── observers ────────────────────────────────────────────────

device_state device_stack_core::state() const noexcept
{
    return m_suspended ? device_state::suspended : m_state;
}

core::result<uint8_t>
device_stack_core::alternate_setting(const uint8_t interface_number) const noexcept
{
    if (m_configuration == 0U)
    {
        return core::error::not_configured;
    }
    if (interface_number >= m_interface_count)
    {
        return core::error::not_found;
    }
    return m_alternate_settings[interface_number];
}

// ── events (private) ─────────────────────────────────────────

void device_stack_core::handle_event(const pal::dcd_event& event) noexcept
{
    switch (event.type)
    {
        case pal::dcd_event_type::bus_reset: on_bus_reset(event.bus_speed); break;
        case pal::dcd_event_type::setup_received: on_setup(event.setup); break;
        case pal::dcd_event_type::transfer_complete: on_transfer_complete(event); break;
        case pal::dcd_event_type::suspend: on_suspend(); break;
        case pal::dcd_event_type::resume: on_resume(); break;
        case pal::dcd_event_type::sof:
            // SOFs are bus activity: a suspended device resumes (§9.1.1.6, p.243).
            on_resume();
            if (m_listener != nullptr)
            {
                m_listener->on_sof(event.frame_number);
            }
            break;
        case pal::dcd_event_type::vbus_changed: on_vbus_changed(event.vbus_present); break;
    }
}

void device_stack_core::on_bus_reset(const usb::speed bus_speed) noexcept
{
    if (m_state == device_state::detached)
    {
        return;
    }
    // §9.1.1.3 (p.242) and DD-004: the driver cancelled transfers and cleared the address; the
    // stack closes non-zero endpoints, forgets the configuration, and answers at address 0.
    // §9.1.1.6 (p.243): remote wakeup is disabled by reset. A reset from Attached implies
    // VBUS, since reset signalling needs a powered port.
    m_speed = bus_speed;
    m_ep0_max_packet_size = read_ep0_max_packet_size();
    deconfigure(device_state::default_);
}

void device_stack_core::on_vbus_changed(const bool present) noexcept
{
    if (present)
    {
        if (m_state == device_state::attached)
        {
            set_state(device_state::powered);
        }
        return;
    }
    // Figure 9-1: Power Interruption returns any powered state to Attached.
    if (m_state != device_state::detached && m_state != device_state::attached)
    {
        deconfigure(device_state::attached);
    }
}

void device_stack_core::on_suspend() noexcept
{
    // Figure 9-1: Powered, Default, Address, and Configured each have a Suspended state.
    if (m_state != device_state::detached && m_state != device_state::attached)
    {
        set_suspended(true);
    }
}

void device_stack_core::on_resume() noexcept
{
    set_suspended(false);
}

void device_stack_core::on_transfer_complete(const pal::dcd_event& event) noexcept
{
    if (event.endpoint.number() != 0U)
    {
        endpoint_slot* const slot = open_slot(event.endpoint);
        if (slot != nullptr && event.status == pal::transfer_status::stalled)
        {
            slot->halted = true;
        }
        // DD-012: prefer the interface owner; fall back to the application listener.
        if (slot != nullptr)
        {
            if (control_handler* const owner = interface_handler(slot->interface_number);
                owner != nullptr)
            {
                owner->on_transfer_complete(event);
                return;
            }
        }
        if (m_listener != nullptr)
        {
            m_listener->on_transfer_complete(event);
        }
        return;
    }
    const control_pipe::completion done = m_pipe.on_transfer_complete(event);
    note(done.error);
    switch (done.result)
    {
        case control_pipe::outcome::data_received: on_write_data(m_pipe.received()); break;
        case control_pipe::outcome::completed: on_status_complete(); break;
        case control_pipe::outcome::aborted:
            m_post_status = post_status_action::none;
            m_write_handler = nullptr;
            break;
        case control_pipe::outcome::none: break;
    }
}

void device_stack_core::on_setup(const usb::setup_packet& setup) noexcept
{
    // §9.1.1.3 (p.242): no response before the first bus reset.
    if (m_state == device_state::detached || m_state == device_state::attached ||
        m_state == device_state::powered)
    {
        return;
    }
    set_suspended(false);
    // USB-2.0 §5.5.5 (p.43): a SETUP aborts whatever control transfer was in progress.
    m_pipe.abort();
    m_post_status = post_status_action::none;
    m_write_handler = nullptr;
    m_setup = setup;

    const std::span<uint8_t> buffer = m_pipe.buffer();
    if (setup.w_length == 0U)
    {
        // §9.3.1 (p.248): no Data stage, so the status stage is an IN either way.
        const core::result<size_t> handled = dispatch(setup, buffer.first(0U));
        if (!handled.has_value())
        {
            stall_pipe();
            return;
        }
        const core::error err = m_pipe.start_status_in();
        if (err != core::error::ok)
        {
            note(err);
            stall_pipe();
        }
        return;
    }
    if (usb::request_direction(setup) == usb::direction::in)
    {
        const size_t capacity = setup.w_length < buffer.size() ? setup.w_length : buffer.size();
        const core::result<size_t> length = dispatch(setup, buffer.first(capacity));
        if (!length.has_value())
        {
            stall_pipe();
            return;
        }
        const core::error err =
            m_pipe.start_read(length.value(), setup.w_length, m_ep0_max_packet_size);
        if (err != core::error::ok)
        {
            note(err);
            stall_pipe();
        }
        return;
    }
    // Host-to-device with a Data stage: pick the handler now, call it once all wLength bytes
    // arrived. Only class, vendor, and interface-owned standard requests carry OUT data here
    // (SET_DESCRIPTOR is not supported, §9.4.8). Reserved types (Table 9-2) must STALL before
    // the Data stage is primed, matching the no-data and IN paths that go through dispatch().
    if (usb::request_kind(setup) == usb::request_type::reserved)
    {
        stall_pipe();
        return;
    }
    control_handler* const handler =
        usb::request_kind(setup) == usb::request_type::standard && !routes_to_handler(setup)
            ? nullptr
            : find_handler(setup);
    if (handler == nullptr || setup.w_length > buffer.size())
    {
        stall_pipe();
        return;
    }
    const core::error err = m_pipe.start_write(setup.w_length);
    if (err != core::error::ok)
    {
        note(err);
        stall_pipe();
        return;
    }
    m_write_handler = handler;
}

void device_stack_core::on_write_data(const std::span<uint8_t> data) noexcept
{
    control_handler* const handler = m_write_handler;
    m_write_handler = nullptr;
    if (handler == nullptr)
    {
        stall_pipe();
        return;
    }
    const core::result<size_t> handled = handler->handle_request(m_setup, data);
    if (!handled.has_value())
    {
        stall_pipe();
        return;
    }
    const core::error err = m_pipe.start_status_in();
    if (err != core::error::ok)
    {
        note(err);
        stall_pipe();
    }
}

void device_stack_core::on_status_complete() noexcept
{
    const post_status_action action = m_post_status;
    m_post_status = post_status_action::none;
    switch (action)
    {
        case post_status_action::set_address:
            // §9.4.6 (p.256-257): the new address, and the state it implies, apply only once
            // the Status stage completed. Zero returns an Address device to Default.
            m_address = m_post_status_value;
            set_state(m_address == 0U ? device_state::default_ : device_state::address);
            break;
        case post_status_action::test_mode:
        {
            // §9.4.9 (p.258): the port enters test mode only after the Status stage.
            // DD-011: hardware entry is on device_controller; listener remains an app hook.
            const core::error test_error = m_controller.enter_test_mode(m_post_status_value);
            note(test_error);
            if (test_error == core::error::ok && m_listener != nullptr)
            {
                m_listener->enter_test_mode(m_post_status_value);
            }
            break;
        }
        case post_status_action::none: break;
    }
}

void device_stack_core::stall_pipe() noexcept
{
    // §9.2.7 (p.247) / §8.5.3.4 (p.228): Request Error -> protocol STALL.
    m_post_status = post_status_action::none;
    m_write_handler = nullptr;
    note(m_pipe.stall());
}

// ── state ────────────────────────────────────────────────────

void device_stack_core::set_state(const device_state state) noexcept
{
    const device_state before = this->state();
    m_state = state;
    notify_state(before);
}

void device_stack_core::set_suspended(const bool suspended) noexcept
{
    const device_state before = state();
    m_suspended = suspended;
    notify_state(before);
}

void device_stack_core::notify_state(const device_state before) noexcept
{
    const device_state after = state();
    if (after != before && m_listener != nullptr)
    {
        m_listener->on_state_changed(after);
    }
}

void device_stack_core::deconfigure(const device_state next) noexcept
{
    const device_state before = state();
    const bool was_configured = m_configuration != 0U;
    m_pipe.abort();
    m_post_status = post_status_action::none;
    m_write_handler = nullptr;
    m_address = 0U;
    m_remote_wakeup_enabled = false;
    m_suspended = false;
    m_state = next;
    notify_state(before);
    drop_configuration(was_configured);
}

void device_stack_core::drop_configuration(const bool notify_handlers) noexcept
{
    close_all_endpoints();
    m_configuration = 0U;
    m_interface_count = 0U;
    for (uint8_t& alternate : m_alternate_settings)
    {
        alternate = 0U;
    }
    if (notify_handlers)
    {
        notify_configuration(0U);
    }
}

void device_stack_core::notify_configuration(const uint8_t configuration_value) noexcept
{
    // Each handler hears once, even when it owns several interfaces and the device.
    for (size_t i = 0U; i < m_handler_slots.size(); ++i)
    {
        control_handler* const handler = m_handler_slots[i].handler;
        if (handler == nullptr)
        {
            continue;
        }
        bool seen = false;
        for (size_t j = 0U; j < i && !seen; ++j)
        {
            seen = m_handler_slots[j].handler == handler;
        }
        if (!seen)
        {
            handler->on_configuration_changed(configuration_value);
        }
    }
    if (m_device_handler != nullptr && interface_handler_owner_count(m_device_handler) == 0U)
    {
        m_device_handler->on_configuration_changed(configuration_value);
    }
}

size_t device_stack_core::interface_handler_owner_count(
    const control_handler* const handler) const noexcept
{
    size_t count = 0U;
    for (const interface_handler_slot& slot : m_handler_slots)
    {
        count += slot.handler == handler ? 1U : 0U;
    }
    return count;
}

uint16_t device_stack_core::read_ep0_max_packet_size() const noexcept
{
    // USB-2.0 Table 9-8 (p.263): bMaxPacketSize0 is byte 7 of the device descriptor.
    const core::result<std::span<const uint8_t>> device =
        m_descriptors.descriptor(detail::ch9::k_descriptor_device, 0U, 0U, m_speed);
    if (!device.has_value() ||
        device.value().size() <= detail::ch9::k_device_max_packet_size0_offset)
    {
        return k_default_ep0_max_packet_size;
    }
    const uint8_t size = device.value()[detail::ch9::k_device_max_packet_size0_offset];
    return valid_ep0_max_packet_size(size) ? uint16_t{size} : k_default_ep0_max_packet_size;
}

void device_stack_core::note(const core::error err) noexcept
{
    if (m_poll_error == core::error::ok)
    {
        m_poll_error = err;
    }
}

// ── endpoint table ───────────────────────────────────────────

size_t device_stack_core::slot_index(const usb::endpoint_address address) noexcept
{
    return (size_t{address.number()} * 2U) + (address.dir() == usb::direction::in ? 1U : 0U);
}

device_stack_core::endpoint_slot*
device_stack_core::open_slot(const usb::endpoint_address address) noexcept
{
    if (!address.is_valid() || address.number() == 0U)
    {
        return nullptr;
    }
    endpoint_slot& slot = m_endpoints[slot_index(address)];
    return slot.open ? &slot : nullptr;
}

const device_stack_core::endpoint_slot*
device_stack_core::open_slot(const usb::endpoint_address address) const noexcept
{
    if (!address.is_valid() || address.number() == 0U)
    {
        return nullptr;
    }
    const endpoint_slot& slot = m_endpoints[slot_index(address)];
    return slot.open ? &slot : nullptr;
}

core::error device_stack_core::open_interface(const uint8_t interface_number,
                                              const uint8_t alternate_setting) noexcept
{
    const core::result<std::span<const pal::dcd_endpoint_config>> layout =
        m_descriptors.endpoints(m_configuration, interface_number, alternate_setting, m_speed);
    if (!layout.has_value())
    {
        // A missing interface or alternate is a Request Error, not a controller failure.
        return layout.err();
    }
    for (const pal::dcd_endpoint_config& config : layout.value())
    {
        core::error err = core::error::ok;
        if (!config.address.is_valid() || config.address.number() == 0U)
        {
            err = core::error::invalid_argument;
        }
        else if (m_endpoints[slot_index(config.address)].quarantined)
        {
            err = core::error::invalid_state;
        }
        else if (m_endpoints[slot_index(config.address)].open)
        {
            // §9.6.3 (p.265): an endpoint is not shared among interfaces of one configuration.
            err = core::error::already_exists;
        }
        else
        {
            err = m_close_barrier ? core::error::busy : m_controller.open_endpoint(config);
        }
        if (err != core::error::ok)
        {
            note(err);
            return err;
        }
        endpoint_slot& slot = m_endpoints[slot_index(config.address)];
        slot.open = true;
        slot.halted = false;
        slot.interface_number = interface_number;
    }
    return core::error::ok;
}

void device_stack_core::close_interface(const uint8_t interface_number) noexcept
{
    for (size_t i = 0U; i < m_endpoints.size(); ++i)
    {
        if (m_endpoints[i].open && m_endpoints[i].interface_number == interface_number)
        {
            close_slot(i);
        }
    }
}

void device_stack_core::close_all_endpoints() noexcept
{
    for (size_t i = 0U; i < m_endpoints.size(); ++i)
    {
        if (m_endpoints[i].open)
        {
            close_slot(i);
        }
    }
}

void device_stack_core::close_slot(const size_t index) noexcept
{
    const usb::endpoint_address address{static_cast<uint8_t>(index / 2U),
                                        (index % 2U) != 0U ? usb::direction::in
                                                           : usb::direction::out};
    const core::error err = m_controller.close_endpoint(address);
    // not_found means the endpoint is already gone, which is the state being asked for.
    if (err != core::error::not_found)
    {
        note(err);
    }
    if (err != core::error::ok && err != core::error::not_found)
    {
        m_endpoints[index].open = false;
        m_endpoints[index].quarantined = true;
        return;
    }
    // Closing returns hardware ownership. Snapshot queued completion destinations before
    // reopening the address for another interface (DD-012 registration barrier).
    capture_close_events();
    m_endpoints[index].open = false;
    m_endpoints[index].halted = false;
}

void device_stack_core::capture_close_events() noexcept
{
    m_close_barrier = true;
    for (size_t i = 0U; i < 512U; ++i)
    {
        if (m_closed_events.full())
        {
            return;
        }
        pal::dcd_event event{};
        if (!m_controller.poll_event(event))
        {
            m_close_barrier = false;
            return;
        }
        queued_event queued{};
        queued.event = event;
        queued.completion =
            event.type == pal::dcd_event_type::transfer_complete && event.endpoint.number() != 0U;
        if (queued.completion)
        {
            const endpoint_slot* slot = &m_endpoints[slot_index(event.endpoint)];
            queued.owner = slot == nullptr ? nullptr : interface_handler(slot->interface_number);
            queued.listener = m_listener;
        }
        const core::error err = m_closed_events.push(queued);
        if (err != core::error::ok)
        {
            note(err);
            return;
        }
    }
}
} // namespace iris::device
