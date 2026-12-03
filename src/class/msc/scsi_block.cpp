// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file scsi_block.cpp
/// @brief SCSI block command set for BOT (USB-SCSI-001).
/// @note Opcodes: T10-SCSI-OPCODES. Sense ASC/ASCQ: T10-SCSI-ASC. CDB/data layouts:
///       USB-MSC-BOOT-1.0 §3–§4, USB-MSC-UFI-1.0 §4.5 / §4.10.

#include "iris/class/msc/scsi_block.hpp"

#include <limits>

namespace iris::msc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

// Minimum CDB lengths per opcode group. USB-MSC-BOOT-1.0 Tables 1/4/5/7/8/12 show every
// CDB padded to 12 bytes (PAD), so longer CBWCB contents are accepted; only shorter
// ones are rejected.
constexpr size_t k_cdb6 = 6U;
constexpr size_t k_cdb10 = 10U;

constexpr uint32_t k_mode_header_6_length = 4U;
constexpr uint32_t k_mode_header_10_length = 8U;
constexpr uint8_t k_mode_wp_bit = 0x80U; // UFI Table 16 byte 3 bit 7 (WP).
constexpr uint8_t k_page_control_changeable = 0x01U;
constexpr uint8_t k_page_control_saved = 0x03U;

// Vendor-chosen CHS translation reported in the Flexible Disk Page; the Boot spec only
// requires the page to exist (USB-MSC-BOOT-1.0 §4.1.1), not specific geometry.
constexpr uint32_t k_fdmp_heads = 255U;
constexpr uint32_t k_fdmp_sectors_per_track = 63U;

constexpr uint8_t k_format_descriptor_formatted = 0x02U; // UFI Table 33: 10b.
constexpr uint8_t k_format_descriptor_no_medium = 0x03U; // UFI Table 33: 11b.

constexpr uint8_t k_sense_response_code = 0x70U;   // Boot Table 6: current errors.
constexpr uint8_t k_sense_additional_length = 10U; // Bytes 8..17 follow byte 7.

// USB-MSC-BOOT-1.0 §3.1: Product Identification is bytes 16..31 of ASCII graphic codes.
constexpr std::array<char, 8U> k_vendor_id{'I', 'R', 'I', 'S', ' ', ' ', ' ', ' '};
constexpr std::array<char, 16U> k_product_id{'V', 'I', 'R', 'T', 'U', 'A', 'L', ' ',
                                             'D', 'I', 'S', 'K', ' ', ' ', ' ', ' '};
constexpr std::array<char, 4U> k_revision{'1', '.', '0', '0'};

[[nodiscard]] uint32_t read_be16(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    return (static_cast<uint32_t>(bytes[offset]) << 8U) | static_cast<uint32_t>(bytes[offset + 1U]);
}

[[nodiscard]] uint32_t read_be32(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    return (static_cast<uint32_t>(bytes[offset]) << 24U) |
           (static_cast<uint32_t>(bytes[offset + 1U]) << 16U) |
           (static_cast<uint32_t>(bytes[offset + 2U]) << 8U) |
           static_cast<uint32_t>(bytes[offset + 3U]);
}

// Callers index the fixed-size response buffer with compile-time offsets well inside its
// capacity, so these writers are infallible by construction.
void put_be16(const std::span<uint8_t> bytes, const size_t offset, const uint32_t value) noexcept
{
    bytes[offset] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    bytes[offset + 1U] = static_cast<uint8_t>(value & 0xFFU);
}

void put_be32(const std::span<uint8_t> bytes, const size_t offset, const uint32_t value) noexcept
{
    bytes[offset] = static_cast<uint8_t>((value >> 24U) & 0xFFU);
    bytes[offset + 1U] = static_cast<uint8_t>((value >> 16U) & 0xFFU);
    bytes[offset + 2U] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    bytes[offset + 3U] = static_cast<uint8_t>(value & 0xFFU);
}

[[nodiscard]] constexpr uint32_t min_u32(const uint32_t a, const uint32_t b) noexcept
{
    return a < b ? a : b;
}

[[nodiscard]] constexpr scsi_command_plan make_plan(const scsi_command_plan::data_dir dir,
                                                    const uint32_t length) noexcept
{
    // A zero-length data phase is Dn by definition (USB-MSC-BOT-1.0 Table 6.1).
    if (length == 0U)
    {
        return scsi_command_plan{true, scsi_command_plan::data_dir::none, 0U};
    }
    return scsi_command_plan{true, dir, length};
}

static_assert(k_mode_header_10_length + k_flexible_disk_page_length <=
                  scsi_block_device::k_response_capacity,
              "MODE SENSE(10) response must fit the staging buffer");
static_assert(k_inquiry_data_length <= scsi_block_device::k_response_capacity);
static_assert(k_request_sense_length <= scsi_block_device::k_response_capacity);

} // namespace

// ── construction ─────────────────────────────────────────────

scsi_block_device::scsi_block_device(block_store& store) noexcept
    : m_store(store)
{
}

// ── planning ─────────────────────────────────────────────────

scsi_command_plan scsi_block_device::plan(const std::span<const uint8_t> cdb) const noexcept
{
    return preflight(cdb).plan;
}

// ── streaming execution ──────────────────────────────────────

scsi_command_result scsi_block_device::begin(const std::span<const uint8_t> cdb) noexcept
{
    const preflight_result checked = preflight(cdb);
    m_active = active_kind::none;
    m_active_length = 0U;
    if (checked.key != k_sense_key_no_sense)
    {
        set_sense(checked.key, checked.asc, checked.ascq);
        return scsi_command_result{false, false, 0U};
    }

    const uint8_t opcode = cdb[0];
    const scsi_command_plan& planned = checked.plan;
    if (opcode == k_scsi_request_sense)
    {
        // USB-MSC-BOOT-1.0 §3.3: sense is preserved until retrieved. A truncated
        // allocation length does not deliver ASC/ASCQ, so only a full read clears it.
        stage_request_sense();
        if (planned.device_length >= k_request_sense_length)
        {
            clear_sense();
        }
    }
    else
    {
        // §3.3: "If the Host Computer issues some other command, the sense data is lost."
        clear_sense();
        switch (opcode)
        {
            case k_scsi_inquiry: stage_inquiry(); break;
            case k_scsi_mode_sense_6: stage_mode_sense(cdb, false); break;
            case k_scsi_mode_sense_10: stage_mode_sense(cdb, true); break;
            case k_scsi_read_capacity_10: stage_read_capacity(); break;
            case k_scsi_read_format_capacities: stage_read_format_capacities(); break;
            case k_scsi_read_10:
            case k_scsi_write_10:
                m_active_lba = read_be32(cdb, 2U);
                m_active_block_size = m_store.block_size();
                break;
            default:
                if (!run_non_data(cdb))
                {
                    return scsi_command_result{false, false, 0U};
                }
                break;
        }
    }

    if (planned.direction == scsi_command_plan::data_dir::none)
    {
        return scsi_command_result{true, false, 0U};
    }
    if (opcode == k_scsi_read_10)
    {
        m_active = active_kind::read;
    }
    else if (opcode == k_scsi_write_10)
    {
        m_active = active_kind::write;
    }
    else
    {
        m_active = active_kind::response;
    }
    m_active_length = planned.device_length;
    return scsi_command_result{true, planned.direction == scsi_command_plan::data_dir::in,
                               planned.device_length};
}

uint32_t scsi_block_device::transfer_granularity() const noexcept
{
    if ((m_active == active_kind::read || m_active == active_kind::write) &&
        m_active_block_size != 0U)
    {
        return m_active_block_size;
    }
    return 1U;
}

core::error scsi_block_device::read_chunk(const uint32_t offset,
                                          const std::span<uint8_t> out) noexcept
{
    if (m_active != active_kind::response && m_active != active_kind::read)
    {
        return core::error::invalid_state;
    }
    if (offset > m_active_length || out.size() > m_active_length - offset)
    {
        return core::error::invalid_argument;
    }
    if (m_active == active_kind::response)
    {
        for (size_t i = 0U; i < out.size(); ++i)
        {
            out[i] = m_response[offset + i];
        }
        return core::error::ok;
    }
    const uint32_t length = static_cast<uint32_t>(out.size());
    if (length == 0U || (offset % m_active_block_size) != 0U ||
        (length % m_active_block_size) != 0U)
    {
        return core::error::invalid_argument;
    }
    const uint32_t lba = m_active_lba + (offset / m_active_block_size);
    const core::error err = m_store.read_blocks(lba, length / m_active_block_size, out);
    if (err != core::error::ok)
    {
        map_store_error(err, false);
        m_active = active_kind::none;
    }
    return err;
}

core::error scsi_block_device::write_chunk(const uint32_t offset,
                                           const std::span<const uint8_t> in) noexcept
{
    if (m_active != active_kind::write)
    {
        return core::error::invalid_state;
    }
    if (offset > m_active_length || in.size() > m_active_length - offset)
    {
        return core::error::invalid_argument;
    }
    const uint32_t length = static_cast<uint32_t>(in.size());
    if (length == 0U || (offset % m_active_block_size) != 0U ||
        (length % m_active_block_size) != 0U)
    {
        return core::error::invalid_argument;
    }
    const uint32_t lba = m_active_lba + (offset / m_active_block_size);
    const core::error err = m_store.write_blocks(lba, length / m_active_block_size, in);
    if (err != core::error::ok)
    {
        map_store_error(err, true);
        m_active = active_kind::none;
    }
    return err;
}

// ── single-shot execution ────────────────────────────────────

scsi_command_result scsi_block_device::execute(const std::span<const uint8_t> cdb,
                                               const std::span<uint8_t> data) noexcept
{
    const scsi_command_plan planned = plan(cdb);
    if (planned.direction != scsi_command_plan::data_dir::none &&
        data.size() < planned.device_length)
    {
        m_active = active_kind::none;
        set_sense(k_sense_key_illegal_request, k_asc_invalid_field);
        return scsi_command_result{false, false, 0U};
    }
    const scsi_command_result started = begin(cdb);
    if (!started.success || started.data_length == 0U)
    {
        return started;
    }
    const core::error err = started.data_in ? read_chunk(0U, data.first(started.data_length))
                                            : write_chunk(0U, data.first(started.data_length));
    m_active = active_kind::none;
    if (err != core::error::ok)
    {
        return scsi_command_result{false, started.data_in, 0U};
    }
    return started;
}

// ── preflight ────────────────────────────────────────────────

scsi_block_device::preflight_result
scsi_block_device::preflight(const std::span<const uint8_t> cdb) const noexcept
{
    preflight_result out{};
    if (cdb.empty())
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_command;
        return out;
    }
    const uint8_t opcode = cdb[0];
    size_t required = k_cdb6;
    switch (opcode)
    {
        case k_scsi_test_unit_ready:
        case k_scsi_request_sense:
        case k_scsi_inquiry:
        case k_scsi_mode_sense_6:
        case k_scsi_start_stop_unit:
        case k_scsi_prevent_allow: required = k_cdb6; break;
        case k_scsi_read_format_capacities:
        case k_scsi_read_capacity_10:
        case k_scsi_read_10:
        case k_scsi_write_10:
        case k_scsi_synchronize_cache_10:
        case k_scsi_mode_sense_10: required = k_cdb10; break;
        default:
            out.key = k_sense_key_illegal_request;
            out.asc = k_asc_invalid_command;
            return out;
    }
    if (cdb.size() < required)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }

    const bool medium = m_store.medium_present();
    switch (opcode)
    {
        case k_scsi_test_unit_ready:
        case k_scsi_synchronize_cache_10:
            // USB-MSC-BOOT-1.0 §3.4: NOT READY when a medium access would fail.
            if (!medium)
            {
                out.key = k_sense_key_not_ready;
                out.asc = k_asc_medium_not_present;
                return out;
            }
            out.plan = make_plan(scsi_command_plan::data_dir::none, 0U);
            return out;
        case k_scsi_request_sense:
            out.plan =
                make_plan(scsi_command_plan::data_dir::in, min_u32(cdb[4], k_request_sense_length));
            return out;
        case k_scsi_inquiry:
        {
            // EVPD pages are not supported (USB-MSC-UFI-1.0 §4.2: only standard data).
            if ((cdb[1] & 0x01U) != 0U)
            {
                out.key = k_sense_key_illegal_request;
                out.asc = k_asc_invalid_field;
                return out;
            }
            // Boot Table 1 marks byte 3 reserved (zero), so a 16-bit read is equivalent.
            const uint32_t allocation = read_be16(cdb, 3U);
            out.plan = make_plan(scsi_command_plan::data_dir::in,
                                 min_u32(allocation, k_inquiry_data_length));
            return out;
        }
        case k_scsi_mode_sense_6: return preflight_mode_sense(cdb, false);
        case k_scsi_mode_sense_10: return preflight_mode_sense(cdb, true);
        case k_scsi_start_stop_unit:
        {
            const bool start = (cdb[4] & 0x01U) != 0U;
            const bool load_eject = (cdb[4] & 0x02U) != 0U;
            if (load_eject && !start && m_prevent_removal)
            {
                out.key = k_sense_key_illegal_request;
                out.asc = k_asc_medium_removal_prevent;
                out.ascq = k_ascq_medium_removal_prevent;
                return out;
            }
            out.plan = make_plan(scsi_command_plan::data_dir::none, 0U);
            return out;
        }
        case k_scsi_prevent_allow:
            out.plan = make_plan(scsi_command_plan::data_dir::none, 0U);
            return out;
        case k_scsi_read_format_capacities:
            // UFI §4.10: allocation length in bytes 7..8; works without a medium.
            out.plan = make_plan(scsi_command_plan::data_dir::in,
                                 min_u32(read_be16(cdb, 7U), k_format_capacity_length));
            return out;
        case k_scsi_read_capacity_10:
            if (!medium || m_store.block_count() == 0U || m_store.block_size() == 0U)
            {
                out.key = k_sense_key_not_ready;
                out.asc = k_asc_medium_not_present;
                return out;
            }
            out.plan = make_plan(scsi_command_plan::data_dir::in, k_read_capacity_10_length);
            return out;
        case k_scsi_read_10: return preflight_block_io(cdb, false);
        case k_scsi_write_10: return preflight_block_io(cdb, true);
        default: break;
    }
    out.key = k_sense_key_illegal_request;
    out.asc = k_asc_invalid_command;
    return out;
}

scsi_block_device::preflight_result
scsi_block_device::preflight_mode_sense(const std::span<const uint8_t> cdb,
                                        const bool ten) const noexcept
{
    preflight_result out{};
    const uint8_t page_control = static_cast<uint8_t>(cdb[2] >> 6U);
    const uint8_t page_code = static_cast<uint8_t>(cdb[2] & 0x3FU);
    if (page_control == k_page_control_saved)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_saving_not_supported;
        return out;
    }
    // UFI §4.5: unsupported page code → ILLEGAL REQUEST / INVALID FIELD.
    if (page_code != k_mode_page_flexible_disk && page_code != k_mode_page_all)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }
    const uint32_t header = ten ? k_mode_header_10_length : k_mode_header_6_length;
    const uint32_t allocation = ten ? read_be16(cdb, 7U) : static_cast<uint32_t>(cdb[4]);
    out.plan = make_plan(scsi_command_plan::data_dir::in,
                         min_u32(allocation, header + k_flexible_disk_page_length));
    return out;
}

scsi_block_device::preflight_result
scsi_block_device::preflight_block_io(const std::span<const uint8_t> cdb,
                                      const bool write) const noexcept
{
    preflight_result out{};
    const uint32_t block_size = m_store.block_size();
    const uint32_t block_count = m_store.block_count();
    if (!m_store.medium_present() || block_size == 0U || block_count == 0U)
    {
        out.key = k_sense_key_not_ready;
        out.asc = k_asc_medium_not_present;
        return out;
    }
    if (write && m_store.read_only())
    {
        out.key = k_sense_key_data_protect;
        out.asc = k_asc_write_protected;
        return out;
    }
    const uint32_t lba = read_be32(cdb, 2U);
    const uint32_t count = read_be16(cdb, 7U);
    if (lba >= block_count || count > block_count - lba)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_lba_out_of_range;
        return out;
    }
    // dCBWDataTransferLength is 32-bit (USB-MSC-BOT-1.0 Table 5.1); larger transfers
    // cannot be described on the wire.
    const uint64_t bytes = static_cast<uint64_t>(count) * static_cast<uint64_t>(block_size);
    if (bytes > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }
    // USB-MSC-BOOT-1.0 §3.2: a Transfer Length of zero is not an error.
    out.plan = make_plan(write ? scsi_command_plan::data_dir::out : scsi_command_plan::data_dir::in,
                         static_cast<uint32_t>(bytes));
    return out;
}

// ── sense ────────────────────────────────────────────────────

void scsi_block_device::set_sense(const uint8_t key, const uint8_t asc, const uint8_t ascq) noexcept
{
    m_sense_key = key;
    m_asc = asc;
    m_ascq = ascq;
}

void scsi_block_device::clear_sense() noexcept
{
    set_sense(k_sense_key_no_sense, k_asc_no_additional, 0U);
}

void scsi_block_device::map_store_error(const core::error err, const bool write) noexcept
{
    switch (err)
    {
        case core::error::ok: clear_sense(); return;
        case core::error::disconnected:
        case core::error::not_configured:
            set_sense(k_sense_key_not_ready, k_asc_medium_not_present);
            return;
        case core::error::busy:
        case core::error::would_block:
        case core::error::timeout: set_sense(k_sense_key_not_ready, k_asc_not_ready); return;
        case core::error::unsupported:
            set_sense(k_sense_key_data_protect, k_asc_write_protected);
            return;
        case core::error::invalid_argument:
        case core::error::not_found:
        case core::error::overflow:
            set_sense(k_sense_key_illegal_request, k_asc_lba_out_of_range);
            return;
        default:
            set_sense(k_sense_key_medium_error, write ? k_asc_write_error : k_asc_unrecovered_read);
            return;
    }
}

// ── response staging ─────────────────────────────────────────

void scsi_block_device::stage_inquiry() noexcept
{
    const std::span<uint8_t> data{m_response};
    for (size_t i = 0U; i < k_inquiry_data_length; ++i)
    {
        data[i] = 0U;
    }
    data[0] = 0x00U; // PDT 00h: SBC direct-access (Boot Table 3).
    data[1] = 0x80U; // RMB: medium_present() may change at run time.
    // Bytes 2/3 carry the SPC version / response data format; Boot Table 2 tells the host
    // to ignore them, and 02h/02h matches common BOT devices.
    data[2] = 0x02U;
    data[3] = 0x02U;
    data[4] = static_cast<uint8_t>(k_inquiry_data_length - 5U);
    for (size_t i = 0U; i < k_vendor_id.size(); ++i)
    {
        data[8U + i] = static_cast<uint8_t>(k_vendor_id[i]);
    }
    for (size_t i = 0U; i < k_product_id.size(); ++i)
    {
        data[16U + i] = static_cast<uint8_t>(k_product_id[i]);
    }
    for (size_t i = 0U; i < k_revision.size(); ++i)
    {
        data[32U + i] = static_cast<uint8_t>(k_revision[i]);
    }
}

void scsi_block_device::stage_request_sense() noexcept
{
    const std::span<uint8_t> data{m_response};
    for (size_t i = 0U; i < k_request_sense_length; ++i)
    {
        data[i] = 0U;
    }
    data[0] = k_sense_response_code;
    data[2] = m_sense_key;
    // Boot §3.3: Additional Sense Length is not adjusted for truncation.
    data[7] = k_sense_additional_length;
    data[12] = m_asc;
    data[13] = m_ascq;
}

void scsi_block_device::stage_read_capacity() noexcept
{
    const std::span<uint8_t> data{m_response};
    put_be32(data, 0U, m_store.block_count() - 1U);
    put_be32(data, 4U, m_store.block_size());
}

void scsi_block_device::stage_read_format_capacities() noexcept
{
    const std::span<uint8_t> data{m_response};
    for (size_t i = 0U; i < k_format_capacity_length; ++i)
    {
        data[i] = 0U;
    }
    data[3] = 8U; // Capacity List Length: one Current/Maximum descriptor (UFI Table 31).
    put_be32(data, 4U, m_store.block_count());
    data[8] =
        m_store.medium_present() ? k_format_descriptor_formatted : k_format_descriptor_no_medium;
    const uint32_t block_size = m_store.block_size();
    data[9] = static_cast<uint8_t>((block_size >> 16U) & 0xFFU);
    data[10] = static_cast<uint8_t>((block_size >> 8U) & 0xFFU);
    data[11] = static_cast<uint8_t>(block_size & 0xFFU);
}

void scsi_block_device::stage_mode_sense(const std::span<const uint8_t> cdb,
                                         const bool ten) noexcept
{
    const std::span<uint8_t> data{m_response};
    const uint32_t header = ten ? k_mode_header_10_length : k_mode_header_6_length;
    const uint32_t total = header + k_flexible_disk_page_length;
    for (size_t i = 0U; i < total; ++i)
    {
        data[i] = 0U;
    }
    const uint8_t device_specific = m_store.read_only() ? k_mode_wp_bit : 0U;
    if (ten)
    {
        // UFI Table 16 / Boot §4.1.1: Mode Data Length excludes itself (26h for FDMP).
        put_be16(data, 0U, total - 2U);
        data[3] = device_specific;
    }
    else
    {
        data[0] = static_cast<uint8_t>(total - 1U);
        data[2] = device_specific;
    }

    const std::span<uint8_t> page = data.subspan(header, k_flexible_disk_page_length);
    page[0] = k_mode_page_flexible_disk;
    page[1] = static_cast<uint8_t>(k_flexible_disk_page_length - 2U);
    const uint8_t page_control = static_cast<uint8_t>(cdb[2] >> 6U);
    // Changeable values report an all-zero mask: nothing is settable via MODE SELECT.
    if (page_control == k_page_control_changeable || !m_store.medium_present())
    {
        return;
    }
    const uint32_t block_size = m_store.block_size();
    const uint32_t per_cylinder = k_fdmp_heads * k_fdmp_sectors_per_track;
    const uint64_t cylinders =
        (static_cast<uint64_t>(m_store.block_count()) + per_cylinder - 1U) / per_cylinder;
    page[4] = static_cast<uint8_t>(k_fdmp_heads);
    page[5] = static_cast<uint8_t>(k_fdmp_sectors_per_track);
    put_be16(page, 6U, min_u32(block_size, 0xFFFFU));
    put_be16(page, 8U, cylinders > 0xFFFFU ? 0xFFFFU : static_cast<uint32_t>(cylinders));
}

// ── non-data commands ────────────────────────────────────────

bool scsi_block_device::run_non_data(const std::span<const uint8_t> cdb) noexcept
{
    core::error err = core::error::ok;
    bool write_path = false;
    switch (cdb[0])
    {
        case k_scsi_start_stop_unit:
            err = m_store.start_stop((cdb[4] & 0x01U) != 0U, (cdb[4] & 0x02U) != 0U);
            break;
        case k_scsi_prevent_allow:
        {
            const bool prevent = (cdb[4] & 0x01U) != 0U;
            err = m_store.set_prevent_removal(prevent);
            if (err == core::error::ok)
            {
                m_prevent_removal = prevent;
            }
            break;
        }
        case k_scsi_synchronize_cache_10:
            err = m_store.flush();
            write_path = true;
            break;
        default: break;
    }
    if (err != core::error::ok)
    {
        map_store_error(err, write_path);
        return false;
    }
    return true;
}

} // namespace iris::msc
