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
            return power_err;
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
    for (uint8_t i = 0U; i < m_root_ports; ++i)
    {
        unbind_port(m_ports[i]);
        if (m_ports[i].address != 0U)
        {
            m_address_used[m_ports[i].address] = false;
        }
        m_ports[i] = port_slot{};
        (void)m_controller.set_port_power(static_cast<uint8_t>(i + 1U), false);
    }
    m_scheduler.reset();
    m_started = false;
    return core::error::ok;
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

    for (uint8_t i = 0U; i < m_root_ports; ++i)
    {
        advance_port(i);
    }
    return core::error::ok;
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
        unbind_port(slot);
        if (slot.address != 0U)
        {
            m_address_used[slot.address] = false;
        }
        slot = port_slot{};
        notify(event.port, 0U, device_attach_state::detached, usb::speed::full);
        return;
    }

    if (event.type == pal::hcd_event_type::port_connected)
    {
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
        slot.state = device_attach_state::defaulted;
        slot.phase = enum_phase::reset_recovery;
        slot.phase_deadline = m_clock.now_us() + k_reset_recovery_us;
        notify(event.port, 0U, device_attach_state::defaulted, slot.speed);
    }
}

void host_stack_core::on_transfer_event(const pal::hcd_event& event) noexcept
{
    for (uint8_t i = 0U; i < m_root_ports; ++i)
    {
        port_slot& slot = m_ports[i];
        if (!slot.transfer_inflight || !(slot.pending == event.handle))
        {
            continue;
        }
        slot.transfer_inflight = false;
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
                if (mps != 8U && mps != 16U && mps != 32U && mps != 64U)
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
                (void)submit_control(slot, port, false, {});
                break;
            }
            case enum_phase::set_address:
                slot.state = device_attach_state::addressed;
                notify(port, slot.address, device_attach_state::addressed, slot.speed);
                slot.setup =
                    usb::setup_packet{0x80U, usb::ch9::k_request_get_descriptor,
                                      static_cast<uint16_t>(usb::ch9::k_descriptor_device << 8U),
                                      0U, usb::device_descriptor::k_size};
                slot.phase = enum_phase::get_device_full;
                (void)submit_control(
                    slot, port, true,
                    std::span<uint8_t>{slot.buffer}.first(usb::device_descriptor::k_size));
                break;
            case enum_phase::get_device_full:
                slot.setup = usb::setup_packet{
                    0x80U, usb::ch9::k_request_get_descriptor,
                    static_cast<uint16_t>(usb::ch9::k_descriptor_configuration << 8U), 0U, 9U};
                slot.phase = enum_phase::get_config;
                (void)submit_control(slot, port, true, std::span<uint8_t>{slot.buffer}.first(9U));
                break;
            case enum_phase::get_config:
            {
                if (event.actual_length < 9U ||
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
                    slot.configuration_value = slot.buffer[5];
                    slot.iface_count = slot.buffer[4];
                    if (slot.config_total_length > 9U && slot.config_total_length <= k_ep0_scratch)
                    {
                        slot.setup = usb::setup_packet{
                            0x80U, usb::ch9::k_request_get_descriptor,
                            static_cast<uint16_t>(usb::ch9::k_descriptor_configuration << 8U), 0U,
                            slot.config_total_length};
                        slot.next_iface = 0xFFU;
                        (void)submit_control(
                            slot, port, true,
                            std::span<uint8_t>{slot.buffer}.first(slot.config_total_length));
                        break;
                    }
                    if (slot.config_total_length > k_ep0_scratch)
                    {
                        slot.config_total_length = 9U;
                    }
                }
                slot.setup = usb::setup_packet{0x00U, usb::ch9::k_request_set_configuration,
                                               slot.configuration_value, 0U, 0U};
                slot.phase = enum_phase::set_config;
                slot.next_iface = 0U;
                (void)submit_control(slot, port, false, {});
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
                        if (type == usb::ch9::k_descriptor_interface && length >= 9U)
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
                                    (void)driver_slot.driver->on_bound(binding);
                                }
                            }
                        }
                        offset += length;
                    }
                }
                notify(port, slot.address, device_attach_state::configured, slot.speed);
                break;
            }
            default: break;
        }
        return;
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

    if (slot.phase == enum_phase::debounce && now >= slot.phase_deadline)
    {
        slot.phase = enum_phase::resetting;
        const core::error err = m_controller.reset_port(port);
        if (err != core::error::ok)
        {
            fail_port(port_index, err);
        }
        return;
    }

    if (slot.phase == enum_phase::reset_recovery && now >= slot.phase_deadline)
    {
        slot.setup =
            usb::setup_packet{0x80U, usb::ch9::k_request_get_descriptor,
                              static_cast<uint16_t>(usb::ch9::k_descriptor_device << 8U), 0U, 8U};
        slot.phase = enum_phase::get_device_partial;
        (void)submit_control(slot, port, true, std::span<uint8_t>{slot.buffer}.first(8U));
    }
}

core::error host_stack_core::submit_control(port_slot& slot, const uint8_t port, const bool /*in*/,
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
    request.root_port = port;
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

void host_stack_core::fail_port(const uint8_t port_index, const core::error reason) noexcept
{
    port_slot& slot = m_ports[port_index];
    const uint8_t port = static_cast<uint8_t>(port_index + 1U);
    unbind_port(slot);
    if (slot.address != 0U)
    {
        m_address_used[slot.address] = false;
    }
    slot = port_slot{};
    if (m_listener != nullptr)
    {
        m_listener->on_enumeration_failed(port, reason);
    }
    notify(port, 0U, device_attach_state::detached, usb::speed::full);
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
    if (slot.state != device_attach_state::configured)
    {
        return;
    }
    interface_binding binding{};
    binding.device_address = slot.address;
    binding.configuration_value = slot.configuration_value;
    binding.bus_speed = slot.speed;
    for (class_driver_slot& driver_slot : m_drivers)
    {
        if (driver_slot.driver != nullptr)
        {
            driver_slot.driver->on_unbound(binding);
        }
    }
}

uint8_t host_stack_core::port_index(const uint8_t root_port) noexcept
{
    return root_port == 0U ? 0xFFU : static_cast<uint8_t>(root_port - 1U);
}

} // namespace iris::host
