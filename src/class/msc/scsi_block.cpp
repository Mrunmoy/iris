// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file scsi_block.cpp
/// @brief SCSI block command set for BOT and UASP (USB-SCSI-001).
/// @note Opcodes: T10-SCSI-OPCODES. Sense ASC/ASCQ: T10-SCSI-ASC. CDB/data layouts:
///       USB-MSC-BOOT-1.0 §3–§4, USB-MSC-UFI-1.0 §4.5 / §4.10.
/// @note SPC/SBC extras (VPD 00h/80h/83h, Caching mode page, READ CAPACITY(16), READ(16),
///       WRITE(16), UNMAP): ANSI/INCITS SPC and SBC are paywalled, so per DD-016 their wire
///       layouts follow the Linux kernel secondary references `include/scsi/scsi_proto.h`,
///       `drivers/usb/gadget/function/f_mass_storage.c`, `drivers/usb/gadget/function/f_tcm.c`
///       and the target core it drives (`drivers/target/target_core_spc.c`,
///       `drivers/target/target_core_sbc.c`).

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
constexpr size_t k_cdb16 = 16U;

constexpr uint8_t k_inquiry_evpd_bit = 0x01U;
constexpr uint8_t k_unmap_anchor_bit = 0x01U;
constexpr uint8_t k_service_action_mask = 0x1FU;
constexpr uint32_t k_vpd_supported_length = 7U; // Header + 00h, 80h, 83h.
// Device Identification: header + designator header + T10 VENDOR ID (8) + vendor-specific (16).
constexpr uint32_t k_designator_header_length = 4U;
constexpr uint32_t k_t10_designator_length = 24U;
constexpr uint32_t k_vpd_device_id_length =
    k_vpd_header_length + k_designator_header_length + k_t10_designator_length;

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

[[nodiscard]] uint64_t read_be64(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    return (static_cast<uint64_t>(read_be32(bytes, offset)) << 32U) |
           static_cast<uint64_t>(read_be32(bytes, offset + 4U));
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

void put_be64(const std::span<uint8_t> bytes, const size_t offset, const uint64_t value) noexcept
{
    put_be32(bytes, offset, static_cast<uint32_t>(value >> 32U));
    put_be32(bytes, offset + 4U, static_cast<uint32_t>(value & 0xFFFFFFFFU));
}

void fill_zero(const std::span<uint8_t> bytes) noexcept
{
    for (uint8_t& b : bytes)
    {
        b = 0U;
    }
}

[[nodiscard]] constexpr bool is_block_read(const uint8_t opcode) noexcept
{
    return opcode == k_scsi_read_10 || opcode == k_scsi_read_16;
}

[[nodiscard]] constexpr bool is_block_write(const uint8_t opcode) noexcept
{
    return opcode == k_scsi_write_10 || opcode == k_scsi_write_16;
}

// Checked against a 64-bit block count so READ(16)/WRITE(16)/UNMAP never wrap.
[[nodiscard]] constexpr bool lba_range_valid(const uint64_t lba, const uint64_t count,
                                             const uint64_t block_count) noexcept
{
    return lba < block_count && count <= block_count - lba;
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

static_assert(k_mode_header_10_length + k_flexible_disk_page_length + k_caching_page_length <=
                  scsi_block_device::k_response_capacity,
              "MODE SENSE(10) all-pages response must fit the staging buffer");
static_assert(k_vpd_header_length + k_max_serial_length <= scsi_block_device::k_response_capacity);
static_assert(k_vpd_device_id_length <= scsi_block_device::k_response_capacity);
static_assert(k_read_capacity_16_length <= scsi_block_device::k_response_capacity);
static_assert(scsi_block_device::k_default_serial.size() <= k_max_serial_length);
static_assert(k_inquiry_data_length <= scsi_block_device::k_response_capacity);
static_assert(k_request_sense_length <= scsi_block_device::k_response_capacity);

} // namespace

// ── construction ─────────────────────────────────────────────

scsi_block_device::scsi_block_device(block_store& store) noexcept
    : m_store(store)
{
    for (size_t i = 0U; i < k_default_serial.size(); ++i)
    {
        m_serial[i] = k_default_serial[i];
    }
    m_serial_length = k_default_serial.size();
}

// ── configuration ────────────────────────────────────────────

core::error scsi_block_device::set_serial_number(const std::string_view serial) noexcept
{
    if (serial.empty() || serial.size() > k_max_serial_length)
    {
        return core::error::invalid_length;
    }
    // SPC (DD-016, target_core_spc.c): PRODUCT SERIAL NUMBER is ASCII printable data.
    for (const char c : serial)
    {
        if (c < 0x20 || c > 0x7E)
        {
            return core::error::invalid_argument;
        }
    }
    for (size_t i = 0U; i < serial.size(); ++i)
    {
        m_serial[i] = serial[i];
    }
    m_serial_length = serial.size();
    return core::error::ok;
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
            case k_scsi_inquiry:
                if ((cdb[1] & k_inquiry_evpd_bit) != 0U)
                {
                    stage_vpd(cdb[2]);
                }
                else
                {
                    stage_inquiry();
                }
                break;
            case k_scsi_mode_sense_6: stage_mode_sense(cdb, false); break;
            case k_scsi_mode_sense_10: stage_mode_sense(cdb, true); break;
            case k_scsi_read_capacity_10: stage_read_capacity(); break;
            case k_scsi_service_action_in_16: stage_read_capacity_16(); break;
            case k_scsi_read_format_capacities: stage_read_format_capacities(); break;
            case k_scsi_read_10:
            case k_scsi_write_10:
                m_active_lba = read_be32(cdb, 2U);
                m_active_block_size = m_store.block_size();
                break;
            case k_scsi_read_16:
            case k_scsi_write_16:
                m_active_lba = read_be64(cdb, 2U);
                m_active_block_size = m_store.block_size();
                break;
            case k_scsi_unmap: break; // Executed once the parameter list has arrived.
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
    if (is_block_read(opcode))
    {
        m_active = active_kind::read;
    }
    else if (is_block_write(opcode))
    {
        m_active = active_kind::write;
    }
    else if (opcode == k_scsi_unmap)
    {
        m_active = active_kind::parameter;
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
    const uint64_t lba = m_active_lba + (offset / m_active_block_size);
    const core::error err = m_store.read_blocks64(lba, length / m_active_block_size, out);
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
    if (m_active != active_kind::write && m_active != active_kind::parameter)
    {
        return core::error::invalid_state;
    }
    if (offset > m_active_length || in.size() > m_active_length - offset)
    {
        return core::error::invalid_argument;
    }
    if (m_active == active_kind::parameter)
    {
        // Parameter lists are byte-granular; the command runs once the list is complete.
        for (size_t i = 0U; i < in.size(); ++i)
        {
            m_response[offset + i] = in[i];
        }
        if (offset + in.size() < m_active_length)
        {
            return core::error::ok;
        }
        const core::error err =
            execute_unmap(std::span<const uint8_t>{m_response}.first(m_active_length));
        m_active = active_kind::none;
        return err;
    }
    const uint32_t length = static_cast<uint32_t>(in.size());
    if (length == 0U || (offset % m_active_block_size) != 0U ||
        (length % m_active_block_size) != 0U)
    {
        return core::error::invalid_argument;
    }
    const uint64_t lba = m_active_lba + (offset / m_active_block_size);
    const core::error err = m_store.write_blocks64(lba, length / m_active_block_size, in);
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
        case k_scsi_unmap:
        case k_scsi_mode_sense_10: required = k_cdb10; break;
        case k_scsi_read_16:
        case k_scsi_write_16:
        case k_scsi_service_action_in_16: required = k_cdb16; break;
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
        case k_scsi_inquiry: return preflight_inquiry(cdb);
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
            if (!medium || m_store.block_count64() == 0U || m_store.block_size() == 0U)
            {
                out.key = k_sense_key_not_ready;
                out.asc = k_asc_medium_not_present;
                return out;
            }
            out.plan = make_plan(scsi_command_plan::data_dir::in, k_read_capacity_10_length);
            return out;
        case k_scsi_service_action_in_16: return preflight_service_action_in(cdb);
        case k_scsi_read_10: return preflight_block_io(cdb, false, false);
        case k_scsi_write_10: return preflight_block_io(cdb, true, false);
        case k_scsi_read_16: return preflight_block_io(cdb, false, true);
        case k_scsi_write_16: return preflight_block_io(cdb, true, true);
        case k_scsi_unmap: return preflight_unmap(cdb);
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
    const uint32_t pages = mode_pages_length(page_code, ten);
    if (pages == 0U)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }
    // DBD needs no special casing: no block descriptors are ever returned (Block Descriptor
    // Length 0), which SPC permits regardless of DBD (DD-016, f_mass_storage.c do_mode_sense).
    const uint32_t header = ten ? k_mode_header_10_length : k_mode_header_6_length;
    const uint32_t allocation = ten ? read_be16(cdb, 7U) : static_cast<uint32_t>(cdb[4]);
    out.plan = make_plan(scsi_command_plan::data_dir::in, min_u32(allocation, header + pages));
    return out;
}

uint32_t scsi_block_device::mode_pages_length(const uint8_t page_code,
                                              const bool ten) const noexcept
{
    switch (page_code)
    {
        case k_mode_page_flexible_disk: return k_flexible_disk_page_length;
        case k_mode_page_caching: return k_caching_page_length;
        case k_mode_page_all:
            // USB-MSC-BOOT-1.0 §4.1.1 fixes the MODE SENSE(10) answer at 28h bytes (Mode Data
            // Length 26h: header + FDMP only), so "all pages" there stays Boot-conformant.
            // MODE SENSE(6) is not covered by the Boot spec and returns every supported page
            // per SPC (DD-016), which Linux usb-storage relies on to discover WCE through 3Fh.
            return ten ? k_flexible_disk_page_length
                       : k_flexible_disk_page_length + k_caching_page_length;
        default: return 0U;
    }
}

scsi_block_device::preflight_result
scsi_block_device::preflight_inquiry(const std::span<const uint8_t> cdb) const noexcept
{
    preflight_result out{};
    const bool evpd = (cdb[1] & k_inquiry_evpd_bit) != 0U;
    const uint8_t page_code = cdb[2];
    // SPC (DD-016, target_core_spc.c spc_emulate_inquiry): PAGE CODE must be zero without
    // EVPD, and only advertised VPD pages are accepted with it.
    uint32_t length = k_inquiry_data_length;
    if (!evpd)
    {
        if (page_code != 0U)
        {
            out.key = k_sense_key_illegal_request;
            out.asc = k_asc_invalid_field;
            return out;
        }
    }
    else
    {
        switch (page_code)
        {
            case k_vpd_supported_pages: length = k_vpd_supported_length; break;
            case k_vpd_unit_serial:
                length = k_vpd_header_length + static_cast<uint32_t>(m_serial_length);
                break;
            case k_vpd_device_id: length = k_vpd_device_id_length; break;
            default:
                out.key = k_sense_key_illegal_request;
                out.asc = k_asc_invalid_field;
                return out;
        }
    }
    // SPC-3+ widened ALLOCATION LENGTH to bytes 3..4; Boot Table 1 marks byte 3 reserved
    // (zero), so the 16-bit read stays compatible with legacy 6-byte hosts.
    const uint32_t allocation = read_be16(cdb, 3U);
    out.plan = make_plan(scsi_command_plan::data_dir::in, min_u32(allocation, length));
    return out;
}

scsi_block_device::preflight_result
scsi_block_device::preflight_service_action_in(const std::span<const uint8_t> cdb) const noexcept
{
    preflight_result out{};
    // scsi_proto.h (DD-016): SERVICE ACTION IN(16) carries the service action in byte 1
    // bits 4..0; only READ CAPACITY(16) is implemented.
    if ((cdb[1] & k_service_action_mask) != k_sai_read_capacity_16)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }
    if (!m_store.medium_present() || m_store.block_count64() == 0U || m_store.block_size() == 0U)
    {
        out.key = k_sense_key_not_ready;
        out.asc = k_asc_medium_not_present;
        return out;
    }
    const uint32_t allocation = read_be32(cdb, 10U);
    out.plan =
        make_plan(scsi_command_plan::data_dir::in, min_u32(allocation, k_read_capacity_16_length));
    return out;
}

scsi_block_device::preflight_result
scsi_block_device::preflight_unmap(const std::span<const uint8_t> cdb) const noexcept
{
    preflight_result out{};
    if (!m_store.medium_present() || m_store.block_size() == 0U || m_store.block_count64() == 0U)
    {
        out.key = k_sense_key_not_ready;
        out.asc = k_asc_medium_not_present;
        return out;
    }
    if (m_store.read_only())
    {
        out.key = k_sense_key_data_protect;
        out.asc = k_asc_write_protected;
        return out;
    }
    // target_core_sbc.c sbc_execute_unmap (DD-016): ANCHOR is not supported.
    if ((cdb[1] & k_unmap_anchor_bit) != 0U)
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_invalid_field;
        return out;
    }
    // A zero PARAMETER LIST LENGTH is not an error; 1..7 cannot hold the 8-byte header, and
    // lists beyond k_max_unmap_descriptors do not fit the bounded staging buffer.
    const uint32_t length = read_be16(cdb, 7U);
    if (length != 0U && (length < k_unmap_header_length || length > k_response_capacity))
    {
        out.key = k_sense_key_illegal_request;
        out.asc = k_asc_parameter_list_length;
        return out;
    }
    out.plan = make_plan(scsi_command_plan::data_dir::out, length);
    return out;
}

scsi_block_device::preflight_result
scsi_block_device::preflight_block_io(const std::span<const uint8_t> cdb, const bool write,
                                      const bool sixteen) const noexcept
{
    preflight_result out{};
    const uint32_t block_size = m_store.block_size();
    const uint64_t block_count = m_store.block_count64();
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
    // READ(16)/WRITE(16) (scsi_proto.h, DD-016): 64-bit LBA in bytes 2..9, 32-bit
    // TRANSFER LENGTH in bytes 10..13.
    const uint64_t lba = sixteen ? read_be64(cdb, 2U) : static_cast<uint64_t>(read_be32(cdb, 2U));
    const uint32_t count = sixteen ? read_be32(cdb, 10U) : read_be16(cdb, 7U);
    if (!lba_range_valid(lba, count, block_count))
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

void scsi_block_device::stage_vpd(const uint8_t page_code) noexcept
{
    // VPD page layouts per DD-016 (target_core_spc.c spc_emulate_evpd_00/80/83).
    const std::span<uint8_t> data{m_response};
    fill_zero(data);
    data[0] = 0x00U; // PERIPHERAL QUALIFIER 0, PDT 00h.
    data[1] = page_code;
    switch (page_code)
    {
        case k_vpd_supported_pages:
            put_be16(data, 2U, k_vpd_supported_length - k_vpd_header_length);
            data[4] = k_vpd_supported_pages;
            data[5] = k_vpd_unit_serial;
            data[6] = k_vpd_device_id;
            break;
        case k_vpd_unit_serial:
            put_be16(data, 2U, static_cast<uint32_t>(m_serial_length));
            for (size_t i = 0U; i < m_serial_length; ++i)
            {
                data[k_vpd_header_length + i] = static_cast<uint8_t>(m_serial[i]);
            }
            break;
        case k_vpd_device_id:
        {
            put_be16(data, 2U, k_vpd_device_id_length - k_vpd_header_length);
            const std::span<uint8_t> designator = data.subspan(k_vpd_header_length);
            designator[0] = k_designator_code_set_ascii; // PROTOCOL IDENTIFIER 0, CODE SET 2h.
            designator[1] = k_designator_type_t10;       // PIV 0, ASSOCIATION 0 (LU), TYPE 1h.
            designator[3] = static_cast<uint8_t>(k_t10_designator_length);
            for (size_t i = 0U; i < k_vendor_id.size(); ++i)
            {
                designator[k_designator_header_length + i] = static_cast<uint8_t>(k_vendor_id[i]);
            }
            for (size_t i = 0U; i < k_product_id.size(); ++i)
            {
                designator[k_designator_header_length + k_vendor_id.size() + i] =
                    static_cast<uint8_t>(k_product_id[i]);
            }
            break;
        }
        default: break;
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
    // SBC (DD-016, f_mass_storage.c / target_core_sbc.c): a last LBA that does not fit
    // 32 bits is reported as FFFFFFFFh so the host retries with READ CAPACITY(16).
    const uint64_t last_lba = m_store.block_count64() - 1U;
    const uint64_t clamp = static_cast<uint64_t>(std::numeric_limits<uint32_t>::max());
    put_be32(data, 0U, static_cast<uint32_t>(last_lba < clamp ? last_lba : clamp));
    put_be32(data, 4U, m_store.block_size());
}

void scsi_block_device::stage_read_capacity_16() noexcept
{
    // READ CAPACITY(16) parameter data (DD-016, target_core_sbc.c sbc_emulate_readcapacity_16):
    // bytes 0..7 last LBA, 8..11 block length, 12..31 protection/exponent/provisioning = 0.
    const std::span<uint8_t> data{m_response};
    fill_zero(data.first(k_read_capacity_16_length));
    put_be64(data, 0U, m_store.block_count64() - 1U);
    put_be32(data, 8U, m_store.block_size());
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
    const uint8_t page_code = static_cast<uint8_t>(cdb[2] & 0x3FU);
    const bool changeable = static_cast<uint8_t>(cdb[2] >> 6U) == k_page_control_changeable;
    const uint32_t total = header + mode_pages_length(page_code, ten);
    fill_zero(data.first(total));

    // Pages are returned in ascending page-code order for "return all pages".
    uint32_t offset = header;
    if (page_code == k_mode_page_flexible_disk || page_code == k_mode_page_all)
    {
        offset += stage_flexible_disk_page(data.subspan(offset), changeable);
    }
    if (page_code == k_mode_page_caching || (page_code == k_mode_page_all && !ten))
    {
        offset += stage_caching_page(data.subspan(offset), changeable);
    }

    const uint8_t device_specific = m_store.read_only() ? k_mode_wp_bit : 0U;
    if (ten)
    {
        // UFI Table 16 / Boot §4.1.1: Mode Data Length excludes itself (26h for FDMP).
        put_be16(data, 0U, offset - 2U);
        data[3] = device_specific;
    }
    else
    {
        data[0] = static_cast<uint8_t>(offset - 1U);
        data[2] = device_specific;
    }
}

uint32_t scsi_block_device::stage_flexible_disk_page(const std::span<uint8_t> page,
                                                     const bool changeable) const noexcept
{
    page[0] = k_mode_page_flexible_disk;
    page[1] = static_cast<uint8_t>(k_flexible_disk_page_length - 2U);
    // Changeable values report an all-zero mask: nothing is settable via MODE SELECT.
    if (changeable || !m_store.medium_present())
    {
        return k_flexible_disk_page_length;
    }
    const uint32_t block_size = m_store.block_size();
    const uint32_t per_cylinder = k_fdmp_heads * k_fdmp_sectors_per_track;
    const uint64_t cylinders = (m_store.block_count64() + per_cylinder - 1U) / per_cylinder;
    page[4] = static_cast<uint8_t>(k_fdmp_heads);
    page[5] = static_cast<uint8_t>(k_fdmp_sectors_per_track);
    put_be16(page, 6U, min_u32(block_size, 0xFFFFU));
    put_be16(page, 8U, cylinders > 0xFFFFU ? 0xFFFFU : static_cast<uint32_t>(cylinders));
    return k_flexible_disk_page_length;
}

uint32_t scsi_block_device::stage_caching_page(const std::span<uint8_t> page,
                                               const bool changeable) const noexcept
{
    // Caching mode page (DD-016, f_mass_storage.c do_mode_sense / target_core_spc.c
    // spc_modesense_caching): [08h, 12h, WCE (bit 2) | RCD (bit 0), zeros...].
    page[0] = k_mode_page_caching;
    page[1] = static_cast<uint8_t>(k_caching_page_length - 2U);
    if (!changeable && m_store.write_cache_enabled())
    {
        page[2] = k_caching_wce_bit;
    }
    return k_caching_page_length;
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

// ── UNMAP ────────────────────────────────────────────────────

core::error scsi_block_device::execute_unmap(const std::span<const uint8_t> parameters) noexcept
{
    // UNMAP parameter list (DD-016, target_core_sbc.c sbc_execute_unmap): 8-byte header
    // (UNMAP DATA LENGTH, UNMAP BLOCK DESCRIPTOR DATA LENGTH) followed by 16-byte block
    // descriptors (8-byte LBA, 4-byte NUMBER OF LOGICAL BLOCKS, 4 reserved). A descriptor
    // data length larger than the list is truncated to the bytes actually received.
    size_t available = parameters.size() - k_unmap_header_length;
    const size_t descriptor_bytes = read_be16(parameters, 2U);
    if (descriptor_bytes < available)
    {
        available = descriptor_bytes;
    }
    const size_t descriptors = available / k_unmap_descriptor_length;
    const uint64_t block_count = m_store.block_count64();

    // Validate every descriptor before deallocating anything so a bad list has no effect.
    for (size_t i = 0U; i < descriptors; ++i)
    {
        const size_t at = k_unmap_header_length + (i * k_unmap_descriptor_length);
        const uint64_t lba = read_be64(parameters, at);
        const uint32_t count = read_be32(parameters, at + 8U);
        if (count != 0U && !lba_range_valid(lba, count, block_count))
        {
            set_sense(k_sense_key_illegal_request, k_asc_lba_out_of_range);
            return core::error::malformed;
        }
    }
    for (size_t i = 0U; i < descriptors; ++i)
    {
        const size_t at = k_unmap_header_length + (i * k_unmap_descriptor_length);
        const uint32_t count = read_be32(parameters, at + 8U);
        if (count == 0U)
        {
            continue;
        }
        const core::error err = m_store.unmap_blocks(read_be64(parameters, at), count);
        if (err != core::error::ok)
        {
            map_store_error(err, true);
            return err;
        }
    }
    return core::error::ok;
}

} // namespace iris::msc
