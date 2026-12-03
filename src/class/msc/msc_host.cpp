// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/class/msc/msc_host.hpp"

#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/result.hpp"

#include <algorithm>
#include <limits>

// ── file-local ───────────────────────────────────────────────

namespace
{

using iris::core::error;

constexpr uint8_t k_descriptor_interface = 0x04U;
constexpr uint8_t k_descriptor_endpoint = 0x05U;
constexpr uint8_t k_interface_length = 9U;
constexpr uint8_t k_endpoint_length = 7U;
constexpr uint8_t k_attributes_type_mask = 0x03U;
constexpr uint8_t k_attributes_bulk = 0x02U;
constexpr uint16_t k_max_packet_mask = 0x07FFU;

// USB-2.0 Table 9-3 / §9.4.1: CLEAR_FEATURE(ENDPOINT_HALT) to an endpoint recipient.
constexpr uint8_t k_std_endpoint_out = 0x02U;
constexpr uint8_t k_request_clear_feature = 0x01U;
constexpr uint16_t k_feature_endpoint_halt = 0x0000U;

constexpr uint8_t k_cbw_flag_data_in = 0x80U; // BOT Table 5.1 bmCBWFlags bit 7.
constexpr uint8_t k_bot_max_lun_value = 15U;  // BOT §3.2: 0..15.

constexpr size_t k_inquiry_vendor_offset = 8U;   // USB-MSC-BOOT-1.0 Table 2.
constexpr size_t k_inquiry_product_offset = 16U; // USB-MSC-BOOT-1.0 Table 2.
constexpr size_t k_inquiry_revision_offset = 32U;
constexpr size_t k_sense_key_offset = 2U; // Fixed-format sense data, byte 2 bits 3..0.
constexpr uint8_t k_sense_key_mask = 0x0FU;
constexpr size_t k_asc_offset = 12U;
constexpr size_t k_ascq_offset = 13U;
constexpr size_t k_read_capacity_16_min = 12U; // RETURNED LBA (8) + BLOCK LENGTH (4).
constexpr uint32_t k_last_lba_overflow = 0xFFFFFFFFU;

constexpr size_t k_cdb6_length = 6U;
constexpr size_t k_cdb10_length = 10U;
constexpr size_t k_cdb16_length = 16U;

[[nodiscard]] constexpr uint16_t le16(const std::span<const uint8_t> bytes,
                                      const size_t offset) noexcept
{
    return static_cast<uint16_t>(bytes[offset] | (static_cast<uint16_t>(bytes[offset + 1U]) << 8U));
}

[[nodiscard]] constexpr uint32_t be32(const std::span<const uint8_t> bytes,
                                      const size_t offset) noexcept
{
    return (static_cast<uint32_t>(bytes[offset]) << 24U) |
           (static_cast<uint32_t>(bytes[offset + 1U]) << 16U) |
           (static_cast<uint32_t>(bytes[offset + 2U]) << 8U) |
           static_cast<uint32_t>(bytes[offset + 3U]);
}

[[nodiscard]] constexpr uint64_t be64(const std::span<const uint8_t> bytes,
                                      const size_t offset) noexcept
{
    return (static_cast<uint64_t>(be32(bytes, offset)) << 32U) | be32(bytes, offset + 4U);
}

constexpr void put_be32(const std::span<uint8_t> out, const size_t offset,
                        const uint32_t value) noexcept
{
    out[offset] = static_cast<uint8_t>(value >> 24U);
    out[offset + 1U] = static_cast<uint8_t>(value >> 16U);
    out[offset + 2U] = static_cast<uint8_t>(value >> 8U);
    out[offset + 3U] = static_cast<uint8_t>(value);
}

constexpr void put_be16(const std::span<uint8_t> out, const size_t offset,
                        const uint16_t value) noexcept
{
    out[offset] = static_cast<uint8_t>(value >> 8U);
    out[offset + 1U] = static_cast<uint8_t>(value);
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

template <size_t N>
void copy_ascii(std::array<char, N>& out, const std::span<const uint8_t> bytes,
                const size_t offset) noexcept
{
    for (size_t i = 0U; i < N; ++i)
    {
        const size_t index = offset + i;
        out[i] = index < bytes.size() ? static_cast<char>(bytes[index]) : ' ';
    }
}

} // namespace

namespace iris::msc
{

// ── construction ─────────────────────────────────────────────

msc_host::msc_host(host::host_stack_core& host) noexcept
    : m_host(host)
{
}

// ── class callbacks ──────────────────────────────────────────

core::error msc_host::on_bound(const host::interface_binding& binding) noexcept
{
    if (m_bound || m_inflight)
    {
        return core::error::busy;
    }
    if (binding.interface_class != k_interface_class ||
        binding.interface_sub_class != k_interface_sub_class ||
        binding.interface_protocol != k_interface_protocol)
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
    m_bound = true;
    m_operation = msc_operation::none;
    m_max_lun = 0U;
    m_ready_attempts = 0U;
    m_block_count = 0U;
    m_block_size = 0U;
    m_vendor.fill(' ');
    m_product.fill(' ');
    m_revision.fill(' ');
    m_last_csw_status = csw_status::passed;
    m_last_residue = 0U;
    m_sense_key = 0U;
    m_asc = 0U;
    m_ascq = 0U;
    m_recovery_count = 0U;
    m_clear_halt_count = 0U;
    m_transfer_error = core::error::ok;
    m_operation_result = core::error::ok;
    m_state = msc_host_state::get_max_lun;
    // BOT §3.2: Get Max LUN, bmRequestType A1h, wIndex = interface, wLength = 1.
    const core::error err = submit_control(
        usb::setup_packet{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U,
                          m_binding.interface_number, static_cast<uint16_t>(m_lun_buffer.size())},
        m_lun_buffer, phase::get_max_lun);
    if (err != core::error::ok)
    {
        m_bound = false;
        m_state = msc_host_state::unbound;
    }
    return err;
}

void msc_host::on_unbound(const host::interface_binding& binding) noexcept
{
    if (!m_bound || binding.device_address != m_binding.device_address ||
        binding.interface_number != m_binding.interface_number)
    {
        return;
    }
    m_bound = false;
    m_state = msc_host_state::unbound;
    m_operation = msc_operation::none;
    m_data = {};
    if (m_inflight)
    {
        // DD-014: the cancelled completion still arrives and clears m_inflight.
        const core::error err = m_host.cancel_class_transfer(m_pending);
        if (err != core::error::ok && err != core::error::not_found)
        {
            record(err);
        }
    }
}

void msc_host::on_transfer_complete(const pal::hcd_transfer_handle handle,
                                    const pal::hcd_transfer_status status,
                                    const uint32_t actual_length) noexcept
{
    if (!m_inflight || !(handle == m_pending))
    {
        return;
    }
    m_inflight = false;
    const phase completed = m_phase;
    m_phase = phase::idle;
    if (!m_bound)
    {
        return;
    }
    if (status == pal::hcd_transfer_status::cancelled)
    {
        record(core::error::cancelled);
        if (m_operation != msc_operation::none)
        {
            finish_operation(core::error::cancelled);
        }
        else
        {
            bring_up_failed(core::error::cancelled);
        }
        return;
    }
    switch (completed)
    {
        case phase::get_max_lun:
        {
            // BOT §3.2: a device without multiple LUNs may STALL Get Max LUN; assume LUN 0.
            const core::error err = map_status(status);
            if (err == core::error::ok && actual_length >= 1U &&
                m_lun_buffer[0] <= k_bot_max_lun_value)
            {
                m_max_lun = m_lun_buffer[0];
            }
            else if (err != core::error::stall)
            {
                record(err == core::error::ok ? core::error::malformed : err);
            }
            m_state = msc_host_state::inquiry;
            // USB-MSC-BOOT-1.0 §3.1: INQUIRY, ALLOCATION LENGTH 36.
            const std::array<uint8_t, k_cdb6_length> cdb{
                k_scsi_inquiry, 0U, 0U, 0U, static_cast<uint8_t>(k_inquiry_data_length), 0U};
            const core::error started =
                start_command(command::inquiry, cdb, direction::in,
                              std::span<uint8_t>{m_response}.first(k_inquiry_data_length), 0U);
            if (started != core::error::ok)
            {
                bring_up_failed(started);
            }
            break;
        }
        case phase::cbw: on_cbw(status, actual_length); break;
        case phase::data: on_data(status, actual_length); break;
        case phase::clear_data_halt:
            record(map_status(status));
            read_csw();
            break;
        case phase::csw: on_csw(status, actual_length); break;
        case phase::clear_csw_halt:
            if (status != pal::hcd_transfer_status::completed)
            {
                record(map_status(status));
                begin_recovery(core::error::transaction_error);
            }
            else
            {
                read_csw();
            }
            break;
        case phase::reset:
        case phase::clear_in:
        case phase::clear_out: on_recovery_step(completed, status); break;
        case phase::idle: break;
    }
}

// ── block i/o ────────────────────────────────────────────────

core::error msc_host::read_blocks(const uint32_t lba, const uint16_t count,
                                  const std::span<uint8_t> buffer) noexcept
{
    if (m_state != msc_host_state::ready)
    {
        return core::error::invalid_state;
    }
    if (count == 0U)
    {
        return core::error::invalid_argument;
    }
    const uint64_t length = uint64_t{count} * m_block_size;
    if (buffer.size() < length)
    {
        return core::error::invalid_length;
    }
    // USB-MSC-BOOT-1.0 Table 11: READ(10) LBA bytes 2..5, TRANSFER LENGTH bytes 7..8.
    std::array<uint8_t, k_cdb10_length> cdb{};
    cdb[0] = k_scsi_read_10;
    put_be32(cdb, 2U, lba);
    put_be16(cdb, 7U, count);
    return start_operation(msc_operation::read, command::read_10, cdb, direction::in,
                           buffer.first(static_cast<size_t>(length)), 0U);
}

core::error msc_host::write_blocks(const uint32_t lba, const uint16_t count,
                                   const std::span<const uint8_t> data) noexcept
{
    if (m_state != msc_host_state::ready)
    {
        return core::error::invalid_state;
    }
    if (count == 0U)
    {
        return core::error::invalid_argument;
    }
    const uint64_t length = uint64_t{count} * m_block_size;
    if (data.size() < length)
    {
        return core::error::invalid_length;
    }
    std::array<uint8_t, k_cdb10_length> cdb{};
    cdb[0] = k_scsi_write_10;
    put_be32(cdb, 2U, lba);
    put_be16(cdb, 7U, count);
    // The HCD request carries a mutable span for both directions; Bulk-OUT only reads it.
    const std::span<uint8_t> payload{const_cast<uint8_t*>(data.data()),
                                     static_cast<size_t>(length)};
    return start_operation(msc_operation::write, command::write_10, cdb, direction::out, payload,
                           0U);
}

core::error msc_host::request_sense(const uint8_t lun) noexcept
{
    if (m_state != msc_host_state::ready)
    {
        return core::error::invalid_state;
    }
    if (lun > m_max_lun)
    {
        return core::error::invalid_argument;
    }
    const std::array<uint8_t, k_cdb6_length> cdb{
        k_scsi_request_sense, 0U, 0U, 0U, static_cast<uint8_t>(k_request_sense_length), 0U};
    return start_operation(msc_operation::request_sense, command::request_sense, cdb, direction::in,
                           std::span<uint8_t>{m_response}.first(k_request_sense_length), lun);
}

core::error msc_host::reset_recovery() noexcept
{
    if (m_state != msc_host_state::ready)
    {
        return core::error::invalid_state;
    }
    m_operation = msc_operation::reset_recovery;
    m_state = msc_host_state::busy;
    m_recovery_for_command = false;
    m_recovery_error = core::error::ok;
    ++m_recovery_count;
    const core::error err =
        submit_control(usb::setup_packet{k_bot_bm_request_type_out, k_bot_request_reset, 0U,
                                         m_binding.interface_number, 0U},
                       {}, phase::reset);
    if (err != core::error::ok)
    {
        m_operation = msc_operation::none;
        m_state = msc_host_state::ready;
    }
    return err;
}

// ── observers ────────────────────────────────────────────────

uint32_t msc_host::block_count() const noexcept
{
    return static_cast<uint32_t>(
        std::min<uint64_t>(m_block_count, std::numeric_limits<uint32_t>::max()));
}

// ── descriptor discovery ─────────────────────────────────────

core::error msc_host::discover(const host::interface_binding& binding) noexcept
{
    bool matching = false;
    bool found_in = false;
    bool found_out = false;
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
        else if (matching && type == k_descriptor_endpoint)
        {
            if (length < k_endpoint_length)
            {
                return core::error::malformed;
            }
            // BOT §4.5: one Bulk-In and one Bulk-Out endpoint.
            const usb::endpoint_address endpoint{descriptor[2]};
            const uint16_t mps = static_cast<uint16_t>(le16(descriptor, 4U) & k_max_packet_mask);
            if (endpoint.is_valid() && endpoint.number() != 0U &&
                (descriptor[3] & k_attributes_type_mask) == k_attributes_bulk)
            {
                if (endpoint.dir() == usb::direction::in && !found_in)
                {
                    m_bulk_in = endpoint;
                    m_bulk_in_mps = mps;
                    found_in = true;
                }
                else if (endpoint.dir() == usb::direction::out && !found_out)
                {
                    m_bulk_out = endpoint;
                    m_bulk_out_mps = mps;
                    found_out = true;
                }
            }
        }
        offset += length;
    }
    if (!found_in || !found_out || m_bulk_in_mps == 0U || m_bulk_out_mps == 0U)
    {
        return core::error::malformed;
    }
    return core::error::ok;
}

// ── requests ─────────────────────────────────────────────────

pal::hcd_transfer_request msc_host::base_request() const noexcept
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

core::error msc_host::submit_control(const usb::setup_packet& setup, const std::span<uint8_t> data,
                                     const phase next) noexcept
{
    m_setup = setup;
    pal::hcd_transfer_request request = base_request();
    request.setup = &m_setup;
    request.buffer = data;
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_pending = result.value();
    m_inflight = true;
    m_phase = next;
    return core::error::ok;
}

core::error msc_host::submit_bulk(const bool in, const std::span<uint8_t> data,
                                  const phase next) noexcept
{
    pal::hcd_transfer_request request = base_request();
    request.type = usb::transfer_type::bulk;
    request.endpoint = in ? m_bulk_in : m_bulk_out;
    request.max_packet_size = in ? m_bulk_in_mps : m_bulk_out_mps;
    request.buffer = data;
    const core::result<pal::hcd_transfer_handle> result =
        m_host.submit_class_transfer(*this, request);
    if (!result.has_value())
    {
        return result.err();
    }
    m_pending = result.value();
    m_inflight = true;
    m_phase = next;
    return core::error::ok;
}

core::error msc_host::clear_halt(const usb::endpoint_address endpoint, const phase next) noexcept
{
    ++m_clear_halt_count;
    return submit_control(usb::setup_packet{k_std_endpoint_out, k_request_clear_feature,
                                            k_feature_endpoint_halt, endpoint.raw(), 0U},
                          {}, next);
}

// ── bulk-only transport ──────────────────────────────────────

core::error msc_host::start_operation(const msc_operation operation, const command kind,
                                      const std::span<const uint8_t> cdb, const direction dir,
                                      const std::span<uint8_t> data, const uint8_t lun) noexcept
{
    m_operation = operation;
    m_state = msc_host_state::busy;
    const core::error err = start_command(kind, cdb, dir, data, lun);
    if (err != core::error::ok)
    {
        m_operation = msc_operation::none;
        m_state = msc_host_state::ready;
        m_data = {};
    }
    return err;
}

core::error msc_host::start_command(const command kind, const std::span<const uint8_t> cdb,
                                    const direction dir, const std::span<uint8_t> data,
                                    const uint8_t lun) noexcept
{
    if (cdb.empty() || cdb.size() > k_cdb16_length ||
        data.size() > std::numeric_limits<uint32_t>::max())
    {
        return core::error::invalid_argument;
    }
    m_command = kind;
    m_direction = dir;
    m_data = data;
    m_data_actual = 0U;
    m_csw_retried = false;
    m_command_result = core::error::ok;
    // BOT §5.1: dCBWTag is echoed in dCSWTag; a fresh tag per command detects stale CSWs.
    ++m_tag;
    cbw wrapper{};
    wrapper.d_cbw_signature = k_cbw_signature;
    wrapper.d_cbw_tag = m_tag;
    wrapper.d_cbw_data_transfer_length = static_cast<uint32_t>(data.size());
    wrapper.bm_cbw_flags = dir == direction::in ? k_cbw_flag_data_in : 0U;
    wrapper.b_cbw_lun = lun;
    wrapper.b_cbw_cb_length = static_cast<uint8_t>(cdb.size());
    std::copy(cdb.begin(), cdb.end(), wrapper.cbwcb.begin());
    const core::error encoded = wrapper.encode(m_cbw);
    if (encoded != core::error::ok)
    {
        return encoded;
    }
    return submit_bulk(false, m_cbw, phase::cbw);
}

void msc_host::on_cbw(const pal::hcd_transfer_status status, const uint32_t actual_length) noexcept
{
    if (status != pal::hcd_transfer_status::completed || actual_length != k_cbw_size)
    {
        // BOT §5.3.1 / §6.6.1: a CBW the device refuses (STALL) demands Reset Recovery.
        record(status == pal::hcd_transfer_status::completed ? core::error::invalid_length
                                                             : map_status(status));
        begin_recovery(core::error::transaction_error);
        return;
    }
    if (m_direction == direction::none || m_data.empty())
    {
        read_csw();
        return;
    }
    check(submit_bulk(m_direction == direction::in, m_data, phase::data));
}

void msc_host::on_data(const pal::hcd_transfer_status status, const uint32_t actual_length) noexcept
{
    m_data_actual = actual_length;
    if (status == pal::hcd_transfer_status::completed)
    {
        read_csw();
        return;
    }
    if (status == pal::hcd_transfer_status::stalled)
    {
        // BOT §6.7.2 (Hi) / §6.7.3 (Ho): clear the halted data pipe, then read the CSW.
        record(core::error::stall);
        check(clear_halt(m_direction == direction::in ? m_bulk_in : m_bulk_out,
                         phase::clear_data_halt));
        return;
    }
    record(map_status(status));
    begin_recovery(core::error::transaction_error);
}

void msc_host::read_csw() noexcept
{
    m_csw.fill(0U);
    check(submit_bulk(true, m_csw, phase::csw));
}

void msc_host::on_csw(const pal::hcd_transfer_status status, const uint32_t actual_length) noexcept
{
    if (status == pal::hcd_transfer_status::stalled)
    {
        record(core::error::stall);
        if (!m_csw_retried)
        {
            // BOT §5.3.3 Figure 2: on a STALLed CSW, clear Bulk-In and try the CSW once more.
            m_csw_retried = true;
            check(clear_halt(m_bulk_in, phase::clear_csw_halt));
        }
        else
        {
            begin_recovery(core::error::transaction_error);
        }
        return;
    }
    if (status != pal::hcd_transfer_status::completed)
    {
        record(map_status(status));
        begin_recovery(core::error::transaction_error);
        return;
    }
    // BOT §6.3.1 valid CSW: 13 bytes, signature 53425355h, dCSWTag == dCBWTag.
    const core::result<csw> decoded = csw::decode(m_csw);
    if (actual_length != k_csw_size || !decoded.has_value() ||
        decoded.value().d_csw_signature != k_csw_signature || decoded.value().d_csw_tag != m_tag)
    {
        record(core::error::malformed);
        begin_recovery(core::error::transaction_error);
        return;
    }
    // BOT §6.3.2 meaningful CSW: bCSWStatus 0..2 and residue within dCBWDataTransferLength.
    const uint8_t raw_status = m_csw[12];
    const uint32_t residue = decoded.value().d_csw_data_residue;
    if (raw_status > static_cast<uint8_t>(csw_status::phase_error) || residue > m_data.size())
    {
        record(core::error::malformed);
        begin_recovery(core::error::transaction_error);
        return;
    }
    m_last_csw_status = static_cast<csw_status>(raw_status);
    m_last_residue = residue;
    switch (m_last_csw_status)
    {
        case csw_status::passed: finish_command(core::error::ok); break;
        case csw_status::failed: finish_command(core::error::io_error); break;
        case csw_status::phase_error:
            // BOT §6.7: a Phase Error is cleared only by Reset Recovery.
            begin_recovery(core::error::transaction_error);
            break;
    }
}

void msc_host::check(const core::error error) noexcept
{
    if (error != core::error::ok)
    {
        record(error);
        finish_command(error);
    }
}

// ── reset recovery ───────────────────────────────────────────

void msc_host::begin_recovery(const core::error cause) noexcept
{
    m_recovery_for_command = true;
    m_command_result = cause;
    m_recovery_error = core::error::ok;
    ++m_recovery_count;
    // BOT §5.3.4 step a: Bulk-Only Mass Storage Reset (class request FFh).
    const core::error err =
        submit_control(usb::setup_packet{k_bot_bm_request_type_out, k_bot_request_reset, 0U,
                                         m_binding.interface_number, 0U},
                       {}, phase::reset);
    if (err != core::error::ok)
    {
        record(err);
        finish_command(err);
    }
}

void msc_host::on_recovery_step(const phase completed,
                                const pal::hcd_transfer_status status) noexcept
{
    const core::error err = map_status(status);
    if (err != core::error::ok)
    {
        record(err);
        if (m_recovery_error == core::error::ok)
        {
            m_recovery_error = err;
        }
    }
    // BOT §5.3.4 steps b and c: ClearFeature(HALT) on Bulk-In, then on Bulk-Out.
    core::error submitted = core::error::ok;
    if (completed == phase::reset)
    {
        submitted = clear_halt(m_bulk_in, phase::clear_in);
    }
    else if (completed == phase::clear_in)
    {
        submitted = clear_halt(m_bulk_out, phase::clear_out);
    }
    else
    {
        if (m_recovery_for_command)
        {
            m_recovery_for_command = false;
            finish_command(m_recovery_error != core::error::ok ? m_recovery_error
                                                               : m_command_result);
        }
        else
        {
            finish_operation(m_recovery_error);
        }
        return;
    }
    if (submitted != core::error::ok)
    {
        record(submitted);
        if (m_recovery_for_command)
        {
            m_recovery_for_command = false;
            finish_command(submitted);
        }
        else
        {
            finish_operation(submitted);
        }
    }
}

// ── completion ───────────────────────────────────────────────

void msc_host::finish_command(const core::error result) noexcept
{
    if (result == core::error::ok && m_command == command::request_sense)
    {
        const std::span<const uint8_t> sense = std::span<const uint8_t>{m_response}.first(
            std::min<size_t>(m_data_actual, k_request_sense_length));
        if (sense.size() > k_ascq_offset)
        {
            m_sense_key = static_cast<uint8_t>(sense[k_sense_key_offset] & k_sense_key_mask);
            m_asc = sense[k_asc_offset];
            m_ascq = sense[k_ascq_offset];
        }
    }
    if (m_operation == msc_operation::none)
    {
        advance_bring_up(result);
    }
    else
    {
        finish_operation(result);
    }
}

void msc_host::finish_operation(const core::error result) noexcept
{
    const msc_operation operation = m_operation;
    m_operation = msc_operation::none;
    m_operation_result = result;
    m_data = {};
    m_state = msc_host_state::ready;
    if (m_listener != nullptr)
    {
        m_listener->on_operation_complete(operation, result);
    }
}

// ── bring-up ─────────────────────────────────────────────────

void msc_host::advance_bring_up(const core::error result) noexcept
{
    const std::span<const uint8_t> response = std::span<const uint8_t>{m_response}.first(
        std::min<size_t>(m_data_actual, m_response.size()));
    switch (m_command)
    {
        case command::inquiry:
            if (result != core::error::ok)
            {
                bring_up_failed(result);
                return;
            }
            copy_ascii(m_vendor, response, k_inquiry_vendor_offset);
            copy_ascii(m_product, response, k_inquiry_product_offset);
            copy_ascii(m_revision, response, k_inquiry_revision_offset);
            m_ready_attempts = 0U;
            test_unit_ready();
            break;
        case command::test_unit_ready:
            if (result == core::error::ok)
            {
                read_capacity_10();
            }
            else if (++m_ready_attempts >= k_max_ready_attempts)
            {
                bring_up_failed(core::error::not_configured);
            }
            else
            {
                // SPC: CHECK CONDITION is cleared by fetching sense data before retrying.
                const std::array<uint8_t, k_cdb6_length> cdb{
                    k_scsi_request_sense,
                    0U,
                    0U,
                    0U,
                    static_cast<uint8_t>(k_request_sense_length),
                    0U};
                const core::error err =
                    start_command(command::request_sense, cdb, direction::in,
                                  std::span<uint8_t>{m_response}.first(k_request_sense_length), 0U);
                if (err != core::error::ok)
                {
                    bring_up_failed(err);
                }
            }
            break;
        case command::request_sense: test_unit_ready(); break;
        case command::read_capacity_10:
        {
            if (result != core::error::ok || response.size() < k_read_capacity_10_length)
            {
                bring_up_failed(result != core::error::ok ? result : core::error::malformed);
                return;
            }
            // USB-MSC-BOOT-1.0 Table 13: LAST LOGICAL BLOCK ADDRESS, BLOCK LENGTH (big-endian).
            const uint32_t last_lba = be32(response, 0U);
            m_block_size = be32(response, 4U);
            if (last_lba == k_last_lba_overflow)
            {
                // SBC (DD-016): FFFFFFFFh means the capacity needs READ CAPACITY(16).
                read_capacity_16();
                return;
            }
            m_block_count = uint64_t{last_lba} + 1U;
            finish_bring_up();
            break;
        }
        case command::read_capacity_16:
            if (result != core::error::ok || response.size() < k_read_capacity_16_min)
            {
                bring_up_failed(result != core::error::ok ? result : core::error::malformed);
                return;
            }
            m_block_count = be64(response, 0U) + 1U;
            m_block_size = be32(response, 8U);
            finish_bring_up();
            break;
        case command::read_10:
        case command::write_10: break;
    }
}

void msc_host::finish_bring_up() noexcept
{
    if (m_block_size == 0U || m_block_count == 0U)
    {
        bring_up_failed(core::error::malformed);
        return;
    }
    m_state = msc_host_state::ready;
    if (m_listener != nullptr)
    {
        m_listener->on_ready();
    }
}

void msc_host::test_unit_ready() noexcept
{
    m_state = msc_host_state::test_unit_ready;
    const std::array<uint8_t, k_cdb6_length> cdb{k_scsi_test_unit_ready, 0U, 0U, 0U, 0U, 0U};
    const core::error err = start_command(command::test_unit_ready, cdb, direction::none, {}, 0U);
    if (err != core::error::ok)
    {
        bring_up_failed(err);
    }
}

void msc_host::read_capacity_10() noexcept
{
    m_state = msc_host_state::read_capacity;
    std::array<uint8_t, k_cdb10_length> cdb{};
    cdb[0] = k_scsi_read_capacity_10;
    const core::error err =
        start_command(command::read_capacity_10, cdb, direction::in,
                      std::span<uint8_t>{m_response}.first(k_read_capacity_10_length), 0U);
    if (err != core::error::ok)
    {
        bring_up_failed(err);
    }
}

void msc_host::read_capacity_16() noexcept
{
    // SBC (DD-016): SERVICE ACTION IN(16) / READ CAPACITY(16), ALLOCATION LENGTH bytes 10..13.
    std::array<uint8_t, k_cdb16_length> cdb{};
    cdb[0] = k_scsi_service_action_in_16;
    cdb[1] = k_sai_read_capacity_16;
    put_be32(cdb, 10U, k_read_capacity_16_length);
    const core::error err =
        start_command(command::read_capacity_16, cdb, direction::in,
                      std::span<uint8_t>{m_response}.first(k_read_capacity_16_length), 0U);
    if (err != core::error::ok)
    {
        bring_up_failed(err);
    }
}

void msc_host::bring_up_failed(const core::error result) noexcept
{
    record(result);
    m_data = {};
    m_state = msc_host_state::failed;
}

// ── diagnostics ──────────────────────────────────────────────

void msc_host::record(const core::error error) noexcept
{
    if (error != core::error::ok)
    {
        m_transfer_error = error;
    }
}

} // namespace iris::msc
