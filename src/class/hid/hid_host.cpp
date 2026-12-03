// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/hid/hid_host.hpp"

#include "iris/class/hid/hid.hpp"
#include "iris/core/result.hpp"

#include <algorithm>

// ── file-local ───────────────────────────────────────────────

namespace
{

using iris::core::error;

constexpr uint8_t k_descriptor_interface = 0x04U;
constexpr uint8_t k_descriptor_endpoint = 0x05U;
constexpr uint8_t k_interface_length = 9U;
constexpr uint8_t k_endpoint_length = 7U;
constexpr uint8_t k_attributes_type_mask = 0x03U;
constexpr uint8_t k_attributes_interrupt = 0x03U;
constexpr uint16_t k_max_packet_mask = 0x07FFU;

// USB-2.0 Table 9-2: bmRequestType D2H | Standard | Interface, and H2D | Class | Interface.
constexpr uint8_t k_std_interface_in = 0x81U;
constexpr uint8_t k_class_interface_out = 0x21U;

// Consecutive Interrupt IN errors tolerated before polling stops (Iris policy).
constexpr uint8_t k_max_in_errors = 3U;

[[nodiscard]] constexpr uint16_t le16(const std::span<const uint8_t> bytes,
                                      const size_t offset) noexcept
{
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1U]) << 8U));
}

[[nodiscard]] constexpr uint16_t make_w_value(const uint8_t high, const uint8_t low) noexcept
{
    return static_cast<uint16_t>((static_cast<uint16_t>(high) << 8U) | low);
}

[[nodiscard]] constexpr error map_status(const iris::pal::hcd_transfer_status status) noexcept
{
    switch (status)
    {
        case iris::pal::hcd_transfer_status::completed: return error::ok;
        case iris::pal::hcd_transfer_status::stalled: return error::stall;
        case iris::pal::hcd_transfer_status::cancelled: return error::cancelled;
        case iris::pal::hcd_transfer_status::timeout: return error::timeout;
        case iris::pal::hcd_transfer_status::crc_error: return error::crc_error;
        case iris::pal::hcd_transfer_status::babble: return error::babble;
        case iris::pal::hcd_transfer_status::data_toggle_error: return error::data_toggle_mismatch;
        case iris::pal::hcd_transfer_status::failed: return error::transaction_error;
    }
    return error::transaction_error;
}

} // namespace

namespace iris::hid
{

// ── construction ─────────────────────────────────────────────

hid_host::hid_host(host::host_stack_core& host, const hid_host_config config) noexcept
    : m_host(host)
    , m_config(config)
{
}

// ── class callbacks ──────────────────────────────────────────

core::error hid_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (m_bound || m_control.inflight || m_in.inflight || m_out.inflight)
    {
        return core::error::busy;
    }
    if (binding.interface_class != k_class_hid)
    {
        return core::error::unsupported;
    }
    const core::error discovered = discover(binding);
    if (discovered != core::error::ok)
    {
        return discovered;
    }
    m_binding = binding;
    m_binding.config_descriptor = {};
    // §4.2 / §4.3: only the Boot subclass gives bInterfaceProtocol a meaning.
    m_kind = hid_device_kind::generic;
    if (binding.interface_sub_class == k_subclass_boot)
    {
        if (binding.interface_protocol == k_protocol_keyboard)
        {
            m_kind = hid_device_kind::boot_keyboard;
        }
        else if (binding.interface_protocol == k_protocol_mouse)
        {
            m_kind = hid_device_kind::boot_mouse;
        }
    }
    m_bound = true;
    m_error = core::error::ok;
    m_report_descriptor_size = 0U;
    m_layout_valid = false;
    m_last_report_size = 0U;
    m_last_keyboard = {};
    m_last_mouse = {};
    m_report_count = 0U;
    m_output_count = 0U;
    m_control_is_output = false;
    m_in_errors = 0U;
    start_bring_up();
    if (m_state == hid_host_state::failed)
    {
        const core::error err = m_error;
        m_bound = false;
        m_state = hid_host_state::unbound;
        return err;
    }
    return core::error::ok;
}

void hid_host::on_unbound(const host::interface_binding& binding) noexcept
{
    if (!m_bound || binding.device_address != m_binding.device_address ||
        binding.interface_number != m_binding.interface_number)
    {
        return;
    }
    m_bound = false;
    m_state = hid_host_state::unbound;
    cancel(m_control);
    cancel(m_in);
    cancel(m_out);
}

void hid_host::on_transfer_complete(const pal::hcd_transfer_handle handle,
                                    const pal::hcd_transfer_status status,
                                    const uint32_t actual_length) noexcept
{
    if (m_in.inflight && handle == m_in.handle)
    {
        m_in.inflight = false;
        if (m_bound)
        {
            on_in_complete(status, actual_length);
        }
        return;
    }
    if (m_out.inflight && handle == m_out.handle)
    {
        m_out.inflight = false;
        if (m_bound)
        {
            const core::error err = map_status(status);
            record(err);
            if (err == core::error::ok)
            {
                ++m_output_count;
            }
        }
        return;
    }
    if (m_control.inflight && handle == m_control.handle)
    {
        m_control.inflight = false;
        if (m_bound)
        {
            on_control_complete(status, actual_length);
        }
    }
}

// ── output ───────────────────────────────────────────────────

core::error hid_host::set_keyboard_leds(const uint8_t led_mask) noexcept
{
    const boot_keyboard_leds leds{led_mask};
    std::array<uint8_t, boot_keyboard_leds::k_size> bytes{};
    const core::error err = leds.encode(bytes);
    if (err != core::error::ok)
    {
        return err;
    }
    return send_output_report(0U, bytes);
}

core::error hid_host::send_output_report(const uint8_t report_id,
                                         const std::span<const uint8_t> data) noexcept
{
    if (!m_bound || m_state != hid_host_state::running)
    {
        return core::error::invalid_state;
    }
    // §5.6: a nonzero Report ID prefixes the report on the wire.
    const size_t prefix = report_id != 0U ? 1U : 0U;
    if (data.size() + prefix > k_max_report || (data.empty() && prefix == 0U))
    {
        return core::error::invalid_length;
    }
    pipe& slot = m_has_out ? m_out : m_control;
    if (slot.inflight)
    {
        return core::error::busy;
    }
    if (prefix != 0U)
    {
        m_out_buffer[0] = report_id;
    }
    std::copy(data.begin(), data.end(), std::span<uint8_t>{m_out_buffer}.subspan(prefix).begin());
    const size_t length = data.size() + prefix;
    if (m_has_out)
    {
        if (length > m_out_mps)
        {
            return core::error::invalid_length;
        }
        pal::hcd_transfer_request request = base_request();
        request.type = usb::transfer_type::interrupt;
        request.endpoint = m_out_endpoint;
        request.max_packet_size = m_out_mps;
        request.interval = m_out_interval;
        request.buffer = std::span<uint8_t>{m_out_buffer}.first(length);
        return submit(m_out, request);
    }
    // §7.2.2 SET_REPORT: wValue = (report type << 8) | report ID, wIndex = interface.
    m_control_is_output = true;
    const core::error err =
        control(usb::setup_packet{k_class_interface_out, k_request_set_report,
                                  make_w_value(k_report_type_output, report_id),
                                  m_binding.interface_number, static_cast<uint16_t>(length)},
                std::span<uint8_t>{m_out_buffer}.first(length));
    if (err != core::error::ok)
    {
        m_control_is_output = false;
    }
    return err;
}

// ── descriptor discovery ─────────────────────────────────────

core::error hid_host::discover(const host::interface_binding& binding) noexcept
{
    bool matching = false;
    bool found_in = false;
    m_has_out = false;
    m_report_descriptor_length = 0U;
    const std::span<const uint8_t> bytes = binding.config_descriptor;
    for (size_t offset = 0U; offset < bytes.size();)
    {
        // USB-2.0 §9.5: every descriptor starts with bLength and bDescriptorType.
        if (bytes.size() - offset < 2U || bytes[offset] < 2U ||
            bytes[offset] > bytes.size() - offset)
        {
            return core::error::malformed;
        }
        const uint8_t length = bytes[offset];
        const uint8_t type = bytes[offset + 1U];
        const std::span<const uint8_t> descriptor = bytes.subspan(offset, length);
        if (type == k_descriptor_interface)
        {
            if (length < k_interface_length)
            {
                return core::error::malformed;
            }
            matching = descriptor[2] == binding.interface_number &&
                       descriptor[3] == binding.alternate_setting;
        }
        else if (matching && type == k_descriptor_type_hid)
        {
            // HID-1.11 §6.2.1: wDescriptorLength of the first subordinate Report descriptor.
            const core::result<hid_descriptor> decoded = hid_descriptor::decode(descriptor);
            if (!decoded.has_value())
            {
                return decoded.err();
            }
            if (decoded.value().b_descriptor_type == k_descriptor_type_report)
            {
                m_report_descriptor_length = decoded.value().w_descriptor_length;
            }
        }
        else if (matching && type == k_descriptor_endpoint)
        {
            if (length < k_endpoint_length)
            {
                return core::error::malformed;
            }
            const usb::endpoint_address endpoint{descriptor[2]};
            const uint16_t mps = static_cast<uint16_t>(le16(descriptor, 4U) & k_max_packet_mask);
            if (endpoint.is_valid() && endpoint.number() != 0U &&
                (descriptor[3] & k_attributes_type_mask) == k_attributes_interrupt)
            {
                if (endpoint.dir() == usb::direction::in && !found_in)
                {
                    m_in_endpoint = endpoint;
                    m_in_mps = mps;
                    m_in_interval = descriptor[6];
                    found_in = true;
                }
                else if (endpoint.dir() == usb::direction::out && !m_has_out)
                {
                    m_out_endpoint = endpoint;
                    m_out_mps = mps;
                    m_out_interval = descriptor[6];
                    m_has_out = true;
                }
            }
        }
        offset += length;
    }
    // HID-1.11 §4.4: the Interrupt IN pipe is mandatory.
    if (!found_in || m_in_mps == 0U || m_in_mps > k_max_report || m_in_interval == 0U)
    {
        return core::error::malformed;
    }
    if (m_has_out && (m_out_mps == 0U || m_out_mps > k_max_report || m_out_interval == 0U))
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

// ── requests ─────────────────────────────────────────────────

pal::hcd_transfer_request hid_host::base_request() const noexcept
{
    pal::hcd_transfer_request request{};
    request.device_address = m_binding.device_address;
    request.root_port = m_binding.root_port;
    request.device_speed = m_binding.bus_speed;
    request.split = m_binding.split;
    request.type = usb::transfer_type::control;
    request.max_packet_size = m_binding.ep0_mps;
    return request;
}

core::error hid_host::control(const usb::setup_packet& setup,
                              const std::span<uint8_t> data) noexcept
{
    m_setup = setup;
    pal::hcd_transfer_request request = base_request();
    request.setup = &m_setup;
    request.buffer = data;
    return submit(m_control, request);
}

core::error hid_host::submit(pipe& slot, const pal::hcd_transfer_request& request) noexcept
{
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    slot.handle = result.value();
    slot.inflight = true;
    return core::error::ok;
}

void hid_host::cancel(pipe& slot) noexcept
{
    if (!slot.inflight)
    {
        return;
    }
    // DD-014: the cancelled completion still arrives and clears the in-flight flag.
    const core::error err = m_host.cancel_class_transfer(slot.handle);
    if (err != core::error::ok && err != core::error::not_found)
    {
        record(err);
    }
}

// ── bring-up ─────────────────────────────────────────────────

void hid_host::start_bring_up() noexcept
{
    if (m_config.fetch_report_descriptor && m_report_descriptor_length != 0U)
    {
        // HID-1.11 §7.1.1: GET_DESCRIPTOR(Report) is a standard request to the interface.
        const uint16_t length = static_cast<uint16_t>(
            std::min<size_t>(m_report_descriptor_length, m_report_descriptor.size()));
        m_state = hid_host_state::get_report_descriptor;
        const core::error err =
            control(usb::setup_packet{k_std_interface_in, k_get_descriptor,
                                      make_w_value(k_descriptor_type_report, 0U),
                                      m_binding.interface_number, length},
                    std::span<uint8_t>{m_report_descriptor}.first(length));
        record(err);
        if (err == core::error::ok)
        {
            return;
        }
    }
    advance_bring_up(hid_host_state::get_report_descriptor);
}

void hid_host::advance_bring_up(const hid_host_state completed) noexcept
{
    if (completed == hid_host_state::get_report_descriptor)
    {
        // HID-1.11 §7.2.4: SET_IDLE(duration, report ID 0) applies to every report.
        m_state = hid_host_state::set_idle;
        const core::error err = control(usb::setup_packet{k_class_interface_out, k_request_set_idle,
                                                          make_w_value(m_config.idle_rate, 0U),
                                                          m_binding.interface_number, 0U},
                                        {});
        record(err);
        if (err == core::error::ok)
        {
            return;
        }
    }
    if ((completed == hid_host_state::get_report_descriptor ||
         completed == hid_host_state::set_idle) &&
        m_config.use_boot_protocol && m_kind != hid_device_kind::generic)
    {
        // HID-1.11 §7.2.6: SET_PROTOCOL wValue 0 = Boot Protocol.
        m_state = hid_host_state::set_protocol;
        const core::error err =
            control(usb::setup_packet{k_class_interface_out, k_request_set_protocol,
                                      k_protocol_boot, m_binding.interface_number, 0U},
                    {});
        record(err);
        if (err == core::error::ok)
        {
            return;
        }
    }
    start_running();
}

void hid_host::start_running() noexcept
{
    m_state = hid_host_state::running;
    prime_in();
}

void hid_host::on_control_complete(const pal::hcd_transfer_status status,
                                   const uint32_t actual_length) noexcept
{
    const core::error err = map_status(status);
    if (m_control_is_output)
    {
        m_control_is_output = false;
        record(err);
        if (err == core::error::ok)
        {
            ++m_output_count;
        }
        return;
    }
    if (err == core::error::cancelled)
    {
        return;
    }
    const hid_host_state completed = m_state;
    if (completed == hid_host_state::get_report_descriptor)
    {
        if (err == core::error::ok && actual_length <= m_report_descriptor.size())
        {
            m_report_descriptor_size = actual_length;
            const core::error parsed = parse_report_descriptor(report_descriptor(), m_layout);
            m_layout_valid = parsed == core::error::ok;
            record(parsed);
        }
        else
        {
            record(err == core::error::ok ? core::error::malformed : err);
        }
    }
    else if (completed == hid_host_state::set_protocol)
    {
        record(err);
    }
    // HID-1.11 §7.2.4: devices may STALL SET_IDLE (it is optional for mice); keep going.
    advance_bring_up(completed);
}

// ── interrupt in ─────────────────────────────────────────────

void hid_host::prime_in() noexcept
{
    pal::hcd_transfer_request request = base_request();
    request.type = usb::transfer_type::interrupt;
    request.endpoint = m_in_endpoint;
    request.max_packet_size = m_in_mps;
    request.interval = m_in_interval;
    request.buffer = std::span<uint8_t>{m_in_buffer}.first(m_in_mps);
    const core::error err = submit(m_in, request);
    if (err != core::error::ok)
    {
        record(err);
        m_state = hid_host_state::failed;
    }
}

void hid_host::on_in_complete(const pal::hcd_transfer_status status,
                              const uint32_t actual_length) noexcept
{
    const core::error err = map_status(status);
    if (err == core::error::cancelled || m_state != hid_host_state::running)
    {
        return;
    }
    if (err == core::error::ok)
    {
        m_in_errors = 0U;
        deliver(actual_length);
    }
    else if (err == core::error::timeout)
    {
        // A NAK-exhausted poll means "no new report" (§7.2.4 idle); keep polling.
        m_in_errors = 0U;
    }
    else
    {
        record(err);
        if (err == core::error::stall || ++m_in_errors >= k_max_in_errors)
        {
            m_state = hid_host_state::failed;
            return;
        }
    }
    prime_in();
}

void hid_host::deliver(const uint32_t length) noexcept
{
    if (length == 0U || length > m_in_buffer.size())
    {
        return;
    }
    const std::span<const uint8_t> report = std::span<const uint8_t>{m_in_buffer}.first(length);
    std::copy(report.begin(), report.end(), m_last_report.begin());
    m_last_report_size = length;
    ++m_report_count;
    if (m_listener != nullptr)
    {
        m_listener->on_input_report(m_binding.interface_number, report);
    }
    // Appendix B: boot layouts apply in Boot protocol, or in Report protocol when the
    // descriptor declares no Report IDs (the canonical boot descriptors).
    bool report_ids = false;
    if (m_layout_valid)
    {
        for (const report_field& field : m_layout.fields)
        {
            report_ids = report_ids || field.report_id != 0U;
        }
    }
    if (report_ids && !m_config.use_boot_protocol)
    {
        return;
    }
    if (m_kind == hid_device_kind::boot_keyboard)
    {
        const core::result<boot_keyboard_report> decoded = boot_keyboard_report::decode(report);
        if (decoded.has_value())
        {
            m_last_keyboard = decoded.value();
            if (m_listener != nullptr)
            {
                m_listener->on_boot_keyboard(m_last_keyboard);
            }
        }
    }
    else if (m_kind == hid_device_kind::boot_mouse)
    {
        const core::result<boot_mouse_report> decoded = boot_mouse_report::decode(report);
        if (decoded.has_value())
        {
            m_last_mouse = decoded.value();
            if (m_listener != nullptr)
            {
                m_listener->on_boot_mouse(m_last_mouse);
            }
        }
    }
}

// ── diagnostics ──────────────────────────────────────────────

void hid_host::record(const core::error error) noexcept
{
    if (error != core::error::ok)
    {
        m_error = error;
    }
}

} // namespace iris::hid
