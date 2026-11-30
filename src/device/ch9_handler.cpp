// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

// Chapter 9 standard request dispatcher and class/vendor routing for device_stack_core.
// Spec: USB-2.0 §9.3-§9.4 (p.248-260), Tables 9-2 to 9-7; printed page numbers.
//
// Every refusal below returns an error, which on_setup() turns into a protocol STALL: the
// Request Error of §9.2.7 (p.247). Where §9.4.x says "behavior is not specified" (mostly the
// Default state and fields that differ from Table 9-3), iris chooses as documented on
// device_stack_core; those choices are marked "Policy".

#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/device/detail/ch9.hpp"
#include "iris/device/device_stack.hpp"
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

namespace ch9 = detail::ch9;

/// bmRequestType must equal Table 9-3; without a Data stage the direction bit is ignored
/// (§9.3.1, p.248).
[[nodiscard]] constexpr bool request_type_is(const usb::setup_packet& setup,
                                             const uint8_t expected) noexcept
{
    if (setup.w_length == 0U)
    {
        return (setup.bm_request_type & ch9::k_request_type_without_direction) ==
               (expected & ch9::k_request_type_without_direction);
    }
    return setup.bm_request_type == expected;
}

[[nodiscard]] constexpr uint8_t recipient_bits(const usb::setup_packet& setup) noexcept
{
    return static_cast<uint8_t>(setup.bm_request_type & usb::k_request_recipient_mask);
}

[[nodiscard]] constexpr uint8_t low_byte(const uint16_t value) noexcept
{
    return static_cast<uint8_t>(value & ch9::k_index_low_byte);
}

[[nodiscard]] constexpr uint8_t high_byte(const uint16_t value) noexcept
{
    return static_cast<uint8_t>(value >> 8U);
}

/// Table 9-4 (p.251): codes 2 and 4 are reserved; 13 and above are undefined.
[[nodiscard]] constexpr bool is_standard_code(const uint8_t b_request) noexcept
{
    return b_request <= ch9::k_synch_frame && b_request != 2U && b_request != 4U;
}

/// Figure 9-2 (p.249): wIndex naming an endpoint, with D15..8 and D6..4 reserved.
[[nodiscard]] core::result<usb::endpoint_address>
endpoint_from_index(const uint16_t w_index) noexcept
{
    if ((w_index & ch9::k_endpoint_index_reserved) != 0U)
    {
        return core::error::invalid_argument;
    }
    return usb::endpoint_address{low_byte(w_index)};
}

/// Table 9-7 (p.259) plus TEST_MODE ECN: 01H-05H standard, 06H-07H OTG/EH, C0H-FFH vendor.
/// USB-CH9-006. Further acceptance is left to device_listener::test_mode_supported.
[[nodiscard]] constexpr bool is_defined_test_selector(const uint8_t selector) noexcept
{
    return (selector >= ch9::k_test_j && selector <= ch9::k_test_otg_eh_07) ||
           selector >= ch9::k_test_mode_first_vendor;
}

[[nodiscard]] constexpr bool is_synch_frame_shape(const usb::setup_packet& setup) noexcept
{
    // §9.4.11 (p.260): 10000010B, wValue zero, wLength two.
    return setup.bm_request_type == (usb::k_request_direction_bit | ch9::k_recipient_endpoint) &&
           setup.w_value == 0U && setup.w_length == ch9::k_status_length;
}

} // namespace

// ── routing ──────────────────────────────────────────────────

core::result<size_t> device_stack_core::dispatch(const usb::setup_packet& setup,
                                                 const std::span<uint8_t> data) noexcept
{
    const usb::request_type kind = usb::request_kind(setup);
    if (kind == usb::request_type::reserved)
    {
        return core::error::unsupported;
    }
    if (kind == usb::request_type::standard && !routes_to_handler(setup))
    {
        return standard_request(setup, data);
    }
    control_handler* const handler = find_handler(setup);
    if (handler == nullptr)
    {
        return core::error::unsupported;
    }
    const core::result<size_t> handled = handler->handle_request(setup, data);
    if (handled.has_value() && handled.value() > data.size())
    {
        return core::error::invalid_length;
    }
    return handled;
}

bool device_stack_core::routes_to_handler(const usb::setup_packet& setup) const noexcept
{
    // control_handler.hpp: standard requests to an interface that Chapter 9 does not define
    // for interfaces (descriptors such as HID Report, undefined codes) belong to its owner;
    // SYNCH_FRAME belongs to the endpoint's owner (§9.4.11, p.260).
    switch (usb::request_recipient(setup))
    {
        case usb::recipient::interface:
            return setup.b_request == ch9::k_get_descriptor ||
                   setup.b_request == ch9::k_set_descriptor || !is_standard_code(setup.b_request);
        case usb::recipient::endpoint: return setup.b_request == ch9::k_synch_frame;
        case usb::recipient::device:
        case usb::recipient::other:
        case usb::recipient::reserved: return false;
    }
    return false;
}

control_handler* device_stack_core::find_handler(const usb::setup_packet& setup) const noexcept
{
    const bool standard = usb::request_kind(setup) == usb::request_type::standard;
    switch (usb::request_recipient(setup))
    {
        case usb::recipient::device:
            return m_state == device_state::default_ || m_state == device_state::address ||
                           m_state == device_state::configured
                       ? m_device_handler
                       : nullptr;
        case usb::recipient::interface:
            // Class and vendor requests may use wIndex[15:8] (for example audio entity IDs);
            // standard ones must keep the Figure 9-3 reserved bits clear.
            if (m_state != device_state::configured ||
                (standard && (setup.w_index & ch9::k_interface_index_reserved) != 0U) ||
                low_byte(setup.w_index) >= m_interface_count)
            {
                return nullptr;
            }
            return interface_handler(low_byte(setup.w_index));
        case usb::recipient::endpoint:
        {
            if (m_state != device_state::configured ||
                (standard && (!is_synch_frame_shape(setup) ||
                              (setup.w_index & ch9::k_endpoint_index_reserved) != 0U)))
            {
                return nullptr;
            }
            const endpoint_slot* const slot =
                open_slot(usb::endpoint_address{low_byte(setup.w_index)});
            return slot == nullptr ? nullptr : interface_handler(slot->interface_number);
        }
        case usb::recipient::other:
        case usb::recipient::reserved: return nullptr;
    }
    return nullptr;
}

control_handler* device_stack_core::interface_handler(const uint8_t interface_number) const noexcept
{
    for (const interface_handler_slot& slot : m_handler_slots)
    {
        if (slot.handler != nullptr && slot.interface_number == interface_number)
        {
            return slot.handler;
        }
    }
    return nullptr;
}

bool device_stack_core::interface_exists(const uint16_t w_index) const noexcept
{
    // Interfaces exist only while configured (§9.1.1.5); Figure 9-3 reserves D15..8.
    return m_state == device_state::configured &&
           (w_index & ch9::k_interface_index_reserved) == 0U && w_index < m_interface_count;
}

// ── standard requests ────────────────────────────────────────

core::result<size_t> device_stack_core::standard_request(const usb::setup_packet& setup,
                                                         const std::span<uint8_t> data) noexcept
{
    switch (setup.b_request)
    {
        case ch9::k_get_status: return get_status(setup, data);
        case ch9::k_clear_feature:
        {
            const core::error err = change_feature(setup, false);
            return err == core::error::ok ? core::result<size_t>{size_t{0U}} : err;
        }
        case ch9::k_set_feature:
        {
            const core::error err = change_feature(setup, true);
            return err == core::error::ok ? core::result<size_t>{size_t{0U}} : err;
        }
        case ch9::k_set_address:
        {
            const core::error err = set_address(setup);
            return err == core::error::ok ? core::result<size_t>{size_t{0U}} : err;
        }
        case ch9::k_get_descriptor: return get_descriptor(setup, data);
        case ch9::k_get_configuration: return get_configuration(setup, data);
        case ch9::k_set_configuration:
        {
            const core::error err = set_configuration(setup);
            return err == core::error::ok ? core::result<size_t>{size_t{0U}} : err;
        }
        case ch9::k_get_interface: return get_interface(setup, data);
        case ch9::k_set_interface:
        {
            const core::error err = set_interface(setup);
            return err == core::error::ok ? core::result<size_t>{size_t{0U}} : err;
        }
        // §9.4.8 (p.257-258): SET_DESCRIPTOR is optional and not supported; a SYNCH_FRAME
        // that reaches this point is not addressed to an endpoint.
        case ch9::k_set_descriptor:
        case ch9::k_synch_frame:
        default: return core::error::unsupported;
    }
}

core::result<size_t> device_stack_core::get_status(const usb::setup_packet& setup,
                                                   const std::span<uint8_t> data) noexcept
{
    // §9.4.5 (p.254-256). Policy: other wValue/wLength values and a non-zero device wIndex
    // are refused; the Default state answers as the Address state.
    if (setup.w_value != 0U || setup.w_length != ch9::k_status_length ||
        usb::request_direction(setup) != usb::direction::in)
    {
        return core::error::unsupported;
    }
    uint16_t status = 0U;
    switch (recipient_bits(setup))
    {
        case ch9::k_recipient_device:
            if (setup.w_index != 0U)
            {
                return core::error::unsupported;
            }
            // Figure 9-4 (p.255): D0 Self Powered, D1 Remote Wakeup.
            status = static_cast<uint16_t>(
                (m_descriptors.self_powered(m_configuration) ? ch9::k_status_self_powered : 0U) |
                (m_remote_wakeup_enabled ? ch9::k_status_remote_wakeup : 0U));
            break;
        case ch9::k_recipient_interface:
            // Address state: any interface is a Request Error; Figure 9-5: all reserved.
            if (!interface_exists(setup.w_index))
            {
                return core::error::unsupported;
            }
            break;
        case ch9::k_recipient_endpoint:
        {
            const core::result<usb::endpoint_address> address = endpoint_from_index(setup.w_index);
            if (!address.has_value() || !endpoint_exists(address.value()))
            {
                return core::error::unsupported;
            }
            // Figure 9-6 (p.256): D0 Halt. The Default Control Pipe never reports Halt.
            const endpoint_slot* const slot = open_slot(address.value());
            status = slot != nullptr && slot->halted ? ch9::k_status_halt : 0U;
            break;
        }
        default: return core::error::unsupported;
    }
    const core::error err = core::store_le16(data, 0U, status);
    if (err != core::error::ok)
    {
        return err;
    }
    return size_t{ch9::k_status_length};
}

core::error device_stack_core::change_feature(const usb::setup_packet& setup,
                                              const bool set) noexcept
{
    // §9.4.1 (p.252) / §9.4.9 (p.258). Policy: a Data stage is refused.
    if (setup.w_length != 0U)
    {
        return core::error::unsupported;
    }
    switch (recipient_bits(setup))
    {
        case ch9::k_recipient_device: return change_device_feature(setup, set);
        case ch9::k_recipient_endpoint: return change_endpoint_feature(setup, set);
        // Table 9-6 (p.252) defines no interface feature: Request Error.
        default: return core::error::unsupported;
    }
}

core::error device_stack_core::change_device_feature(const usb::setup_packet& setup,
                                                     const bool set) noexcept
{
    if (setup.w_value == ch9::k_feature_device_remote_wakeup)
    {
        // §9.2.5.2 (p.245): only a device that reports remote wakeup lets the host change it;
        // otherwise the feature does not exist and §9.4.1/§9.4.9 require a Request Error.
        const bool supported = m_controller.capabilities().remote_wakeup &&
                               m_descriptors.remote_wakeup_supported(m_configuration);
        if (setup.w_index != 0U || !supported)
        {
            return core::error::unsupported;
        }
        m_remote_wakeup_enabled = set;
        return core::error::ok;
    }
    if (setup.w_value == ch9::k_feature_test_mode)
    {
        // §9.4.1 (p.252): TEST_MODE cannot be cleared. §9.4.9 (p.258-259): wIndex[7:0] must
        // be zero, the selector is wIndex[15:8], and test mode exists only at high speed.
        const uint8_t selector = high_byte(setup.w_index);
        if (!set || low_byte(setup.w_index) != 0U || m_speed != usb::speed::high ||
            !is_defined_test_selector(selector) || m_listener == nullptr ||
            !m_listener->test_mode_supported(selector))
        {
            return core::error::unsupported;
        }
        // The port may change only after the Status stage (§9.4.9).
        m_post_status = post_status_action::test_mode;
        m_post_status_value = selector;
        return core::error::ok;
    }
    return core::error::unsupported;
}

core::error device_stack_core::change_endpoint_feature(const usb::setup_packet& setup,
                                                       const bool set) noexcept
{
    if (setup.w_value != ch9::k_feature_endpoint_halt)
    {
        return core::error::unsupported;
    }
    const core::result<usb::endpoint_address> address = endpoint_from_index(setup.w_index);
    if (!address.has_value() || !endpoint_exists(address.value()))
    {
        // Address state: endpoints other than zero are a Request Error (§9.4.1, §9.4.9).
        return core::error::unsupported;
    }
    endpoint_slot* const slot = open_slot(address.value());
    if (slot == nullptr)
    {
        // §9.4.5 (p.256): a Halt on the Default Control Pipe is neither required nor
        // recommended; the request is accepted and EP0 keeps working.
        return core::error::ok;
    }
    if (set)
    {
        const core::error err = m_controller.stall_endpoint(address.value());
        note(err);
        if (err != core::error::ok)
        {
            return err;
        }
        slot->halted = true;
        return core::error::ok;
    }
    // §9.4.5 (p.256): ClearFeature(ENDPOINT_HALT) always resets the data toggle to DATA0, so
    // the controller is asked even when the endpoint is not halted.
    const core::error err = m_controller.clear_stall(address.value());
    note(err);
    if (err != core::error::ok)
    {
        return err;
    }
    slot->halted = false;
    // DD-012: notify the interface owner first, then the application listener.
    if (control_handler* const owner = interface_handler(slot->interface_number); owner != nullptr)
    {
        owner->on_endpoint_halt_cleared(address.value());
    }
    if (m_listener != nullptr)
    {
        m_listener->on_endpoint_halt_cleared(address.value());
    }
    return core::error::ok;
}

core::error device_stack_core::set_address(const usb::setup_packet& setup) noexcept
{
    // §9.4.6 (p.256-257). Policy: address above 127, non-zero wIndex/wLength, and the
    // Configured state (all "not specified") are refused.
    if (!request_type_is(setup, ch9::k_recipient_device) || setup.w_index != 0U ||
        setup.w_length != 0U || setup.w_value > ch9::k_max_address ||
        (m_state != device_state::default_ && m_state != device_state::address))
    {
        return core::error::unsupported;
    }
    const auto address = static_cast<uint8_t>(setup.w_value);
    // DD-003 / §9.2.6.3 (p.246): program the controller before the Status stage is submitted;
    // the driver applies the address once that stage completes. The stack's own state follows
    // in on_status_complete().
    const core::error err = m_controller.set_address(address);
    note(err);
    if (err != core::error::ok)
    {
        return err;
    }
    m_post_status = post_status_action::set_address;
    m_post_status_value = address;
    return core::error::ok;
}

core::result<size_t> device_stack_core::get_descriptor(const usb::setup_packet& setup,
                                                       const std::span<uint8_t> data) noexcept
{
    // §9.4.3 (p.253-254): valid in Default, Address, and Configured.
    if (!request_type_is(setup, usb::k_request_direction_bit | ch9::k_recipient_device))
    {
        return core::error::unsupported;
    }
    const uint8_t type = high_byte(setup.w_value);
    const uint8_t index = low_byte(setup.w_value);
    uint16_t language_id = 0U;
    switch (type)
    {
        case ch9::k_descriptor_string:
            // §9.4.3: wIndex carries the language ID for string descriptors only.
            language_id = setup.w_index;
            break;
        case ch9::k_descriptor_configuration: break;
        case ch9::k_descriptor_device_qualifier:
        case ch9::k_descriptor_other_speed_configuration:
            if (!other_speed_allowed())
            {
                return core::error::unsupported;
            }
            if (type == ch9::k_descriptor_device_qualifier && index != 0U)
            {
                return core::error::unsupported;
            }
            break;
        case ch9::k_descriptor_device:
        case ch9::k_descriptor_bos:
            // §9.4.3: descriptors that are not indexed must be requested with index zero.
            // BOS (0x0F) is served the same way so LPM-capable providers can answer USB-LPM-001
            // without a contract change; the provider returns not_found when it has none.
            if (index != 0U)
            {
                return core::error::unsupported;
            }
            break;
        // §9.4.3: the device recipient serves device (and qualifier), configuration (and
        // other-speed), string, and BOS descriptors; anything else is a Request Error.
        default: return core::error::unsupported;
    }
    const core::result<std::span<const uint8_t>> found =
        m_descriptors.descriptor(type, index, language_id, m_speed);
    if (!found.has_value())
    {
        return core::error::unsupported;
    }
    // §9.3.5 (p.249) / §9.4.3: return at most wLength, the initial bytes. If the EP0 buffer
    // would cut the answer below what the host asked for, a short reply would look complete,
    // so the request is refused instead.
    const std::span<const uint8_t> bytes = found.value();
    const size_t length = bytes.size() < setup.w_length ? bytes.size() : setup.w_length;
    if (length > data.size())
    {
        return core::error::no_buffer;
    }
    for (size_t i = 0U; i < length; ++i)
    {
        data[i] = bytes[i];
    }
    return length;
}

core::result<size_t> device_stack_core::get_configuration(const usb::setup_packet& setup,
                                                          const std::span<uint8_t> data) noexcept
{
    // §9.4.2 (p.253): Address returns zero, Configured the current value. Policy: Default
    // answers zero as well; other field values are refused.
    if (!request_type_is(setup, usb::k_request_direction_bit | ch9::k_recipient_device) ||
        setup.w_value != 0U || setup.w_index != 0U || setup.w_length != 1U || data.empty())
    {
        return core::error::unsupported;
    }
    data[0] = m_configuration;
    return size_t{1U};
}

core::error device_stack_core::set_configuration(const usb::setup_packet& setup) noexcept
{
    // §9.4.7 (p.257). Policy: the Default state and non-zero wIndex, wLength, or wValue[15:8]
    // are refused.
    if (!request_type_is(setup, ch9::k_recipient_device) || setup.w_index != 0U ||
        setup.w_length != 0U || high_byte(setup.w_value) != 0U ||
        (m_state != device_state::address && m_state != device_state::configured))
    {
        return core::error::unsupported;
    }
    const uint8_t value = low_byte(setup.w_value);
    if (value == 0U)
    {
        // Zero places the device in the Address state.
        drop_configuration(m_configuration != 0U);
        set_state(device_state::address);
        return core::error::ok;
    }
    const core::result<uint8_t> count = m_descriptors.interface_count(value);
    if (!count.has_value())
    {
        // Not a configuration value from a configuration descriptor: Request Error; the
        // current configuration stays selected.
        return core::error::unsupported;
    }
    if (count.value() > m_alternate_settings.size())
    {
        note(core::error::table_full);
        return core::error::table_full;
    }
    // §9.1.1.5 (p.243): configuring resets every endpoint, also when re-selecting the same
    // configuration (§9.4.5, p.256: Halt cleared). Closing and reopening does exactly that.
    // §9.2.3 (p.244-245): every interface starts in alternate setting zero.
    const bool was_configured = m_configuration != 0U;
    close_all_endpoints();
    m_configuration = value;
    m_interface_count = count.value();
    for (uint8_t& alternate : m_alternate_settings)
    {
        alternate = 0U;
    }
    for (uint8_t interface_number = 0U; interface_number < m_interface_count; ++interface_number)
    {
        const core::error err = open_interface(interface_number, 0U);
        if (err != core::error::ok)
        {
            // Undo the partial configuration; the device is left in the Address state.
            drop_configuration(was_configured);
            set_state(device_state::address);
            return err;
        }
    }
    set_state(device_state::configured);
    notify_configuration(value);
    return core::error::ok;
}

core::result<size_t> device_stack_core::get_interface(const usb::setup_packet& setup,
                                                      const std::span<uint8_t> data) noexcept
{
    // §9.4.4 (p.254): Address state -> Request Error; missing interface -> Request Error.
    if (!request_type_is(setup, usb::k_request_direction_bit | ch9::k_recipient_interface) ||
        setup.w_value != 0U || setup.w_length != 1U || data.empty() ||
        !interface_exists(setup.w_index))
    {
        return core::error::unsupported;
    }
    data[0] = m_alternate_settings[setup.w_index];
    return size_t{1U};
}

core::error device_stack_core::set_interface(const usb::setup_packet& setup) noexcept
{
    // §9.4.10 (p.259-260): Address state, a missing interface, or a missing alternate setting
    // -> Request Error. Policy: wLength must be zero and wValue[15:8] clear.
    if (!request_type_is(setup, ch9::k_recipient_interface) || setup.w_length != 0U ||
        high_byte(setup.w_value) != 0U || !interface_exists(setup.w_index))
    {
        return core::error::unsupported;
    }
    const uint8_t interface_number = low_byte(setup.w_index);
    const uint8_t alternate = low_byte(setup.w_value);
    const uint8_t previous = m_alternate_settings[interface_number];
    if (!m_descriptors.endpoints(m_configuration, interface_number, alternate, m_speed).has_value())
    {
        return core::error::unsupported;
    }
    // §9.1.1.5 (p.243) / §9.4.5 (p.256): the interface's endpoints return to their defaults
    // (Halt clear, DATA0) even when the same setting is selected again.
    close_interface(interface_number);
    core::error err = open_interface(interface_number, alternate);
    if (err == core::error::ok)
    {
        control_handler* const owner = interface_handler(interface_number);
        err = owner == nullptr ? core::error::ok
                               : owner->on_interface_changed(interface_number, alternate);
    }
    if (err != core::error::ok)
    {
        // Refused or failed: restore the previous alternate setting, then STALL.
        close_interface(interface_number);
        const core::error restored = open_interface(interface_number, previous);
        note(restored == core::error::not_found ? core::error::ok : restored);
        return err;
    }
    m_alternate_settings[interface_number] = alternate;
    return core::error::ok;
}

bool device_stack_core::other_speed_allowed() const noexcept
{
    // §9.6.2 (p.264): a full-speed only device answers device_qualifier with a Request Error.
    // §9.2.6.6 (p.247): so does a device whose bcdUSB is below 0200H.
    if (m_controller.capabilities().max_speed != usb::speed::high)
    {
        return false;
    }
    const core::result<std::span<const uint8_t>> device =
        m_descriptors.descriptor(ch9::k_descriptor_device, 0U, 0U, m_speed);
    if (!device.has_value())
    {
        return false;
    }
    const core::result<uint16_t> bcd_usb =
        core::load_le16(device.value(), ch9::k_device_bcd_usb_offset);
    return bcd_usb.has_value() && bcd_usb.value() >= ch9::k_bcd_usb_2_0;
}

bool device_stack_core::endpoint_exists(const usb::endpoint_address address) const noexcept
{
    // Endpoint zero always exists (either direction bit, §9.3.4 p.249); other endpoints exist
    // once the current configuration or alternate setting opened them.
    if (address.number() == 0U)
    {
        return m_state == device_state::default_ || m_state == device_state::address ||
               m_state == device_state::configured;
    }
    return m_state == device_state::configured && open_slot(address) != nullptr;
}

} // namespace iris::device
