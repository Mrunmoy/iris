// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file scsi_block.cpp
/// @brief SCSI block command set for BOT (USB-SCSI-001).
/// @note Opcodes: T10-SCSI-OPCODES. Sense ASC/ASCQ: T10-SCSI-ASC.

#include "iris/class/msc/scsi_block.hpp"

namespace iris::msc
{
namespace
{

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

void write_be32(const std::span<uint8_t> bytes, const size_t offset, const uint32_t value) noexcept
{
    bytes[offset] = static_cast<uint8_t>((value >> 24U) & 0xFFU);
    bytes[offset + 1U] = static_cast<uint8_t>((value >> 16U) & 0xFFU);
    bytes[offset + 2U] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    bytes[offset + 3U] = static_cast<uint8_t>(value & 0xFFU);
}

} // namespace

scsi_block_device::scsi_block_device(block_store& store) noexcept
    : m_store(store)
{
}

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

scsi_command_result scsi_block_device::fail(const uint8_t key, const uint8_t asc,
                                            const uint8_t ascq) noexcept
{
    set_sense(key, asc, ascq);
    return scsi_command_result{false, false, 0U};
}

scsi_command_result scsi_block_device::execute(const std::span<const uint8_t> cdb,
                                               const std::span<uint8_t> data) noexcept
{
    if (cdb.empty())
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_command);
    }
    switch (cdb[0])
    {
        case k_scsi_test_unit_ready:
            if (!m_store.medium_present())
            {
                return fail(k_sense_key_not_ready, k_asc_medium_not_present);
            }
            clear_sense();
            return scsi_command_result{true, false, 0U};
        case k_scsi_request_sense: return request_sense(data);
        case k_scsi_inquiry: return inquiry(data);
        case k_scsi_mode_sense_6: return mode_sense6(cdb, data);
        case k_scsi_start_stop_unit:
        case k_scsi_synchronize_cache_10:
            clear_sense();
            return scsi_command_result{true, false, 0U};
        case k_scsi_prevent_allow:
            m_prevent_removal = cdb.size() > 4U && (cdb[4] & 0x01U) != 0U;
            clear_sense();
            return scsi_command_result{true, false, 0U};
        case k_scsi_read_format_capacities: return read_format_capacities(data);
        case k_scsi_read_capacity_10: return read_capacity10(data);
        case k_scsi_read_10: return read10(cdb, data);
        case k_scsi_write_10: return write10(cdb, data);
        default: return fail(k_sense_key_illegal_request, k_asc_invalid_command);
    }
}

scsi_command_result scsi_block_device::inquiry(const std::span<uint8_t> data) noexcept
{
    constexpr size_t k_len = 36U;
    // Empty buffer: announce Di intent for BOT matrix probing (Hn/Di, Ho/Di).
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, true, static_cast<uint32_t>(k_len)};
    }
    if (data.size() < 5U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    const size_t n = data.size() < k_len ? data.size() : k_len;
    for (size_t i = 0U; i < n; ++i)
    {
        data[i] = 0U;
    }
    data[0] = 0x00U;
    data[2] = 0x02U;
    data[3] = 0x02U;
    data[4] = 31U;
    constexpr char vendor[] = "IRIS    ";
    constexpr char product[] = "VIRTUAL DISK   ";
    constexpr char rev[] = "1.00";
    for (size_t i = 0U; i < 8U && 8U + i < n; ++i)
    {
        data[8U + i] = static_cast<uint8_t>(vendor[i]);
    }
    for (size_t i = 0U; i < 16U && 16U + i < n; ++i)
    {
        data[16U + i] = static_cast<uint8_t>(product[i]);
    }
    for (size_t i = 0U; i < 4U && 32U + i < n; ++i)
    {
        data[32U + i] = static_cast<uint8_t>(rev[i]);
    }
    clear_sense();
    return scsi_command_result{true, true, static_cast<uint32_t>(n)};
}

scsi_command_result scsi_block_device::request_sense(const std::span<uint8_t> data) noexcept
{
    constexpr size_t k_len = 18U;
    if (data.empty())
    {
        return scsi_command_result{true, true, static_cast<uint32_t>(k_len)};
    }
    if (data.size() < k_len)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    for (size_t i = 0U; i < k_len; ++i)
    {
        data[i] = 0U;
    }
    data[0] = 0x70U;
    data[2] = m_sense_key;
    data[7] = 10U;
    data[12] = m_asc;
    data[13] = m_ascq;
    clear_sense();
    return scsi_command_result{true, true, static_cast<uint32_t>(k_len)};
}

scsi_command_result scsi_block_device::read_capacity10(const std::span<uint8_t> data) noexcept
{
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, true, 8U};
    }
    if (data.size() < 8U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    if (!m_store.medium_present() || m_store.block_count() == 0U)
    {
        return fail(k_sense_key_not_ready, k_asc_medium_not_present);
    }
    write_be32(data, 0U, m_store.block_count() - 1U);
    write_be32(data, 4U, m_store.block_size());
    clear_sense();
    return scsi_command_result{true, true, 8U};
}

scsi_command_result scsi_block_device::mode_sense6(const std::span<const uint8_t> /*cdb*/,
                                                   const std::span<uint8_t> data) noexcept
{
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, true, 4U};
    }
    if (data.size() < 4U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    data[0] = 3U;
    data[1] = 0U;
    data[2] = 0U;
    data[3] = 0U;
    clear_sense();
    return scsi_command_result{true, true, 4U};
}

scsi_command_result
scsi_block_device::read_format_capacities(const std::span<uint8_t> data) noexcept
{
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, true, 12U};
    }
    if (data.size() < 12U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    data[0] = 0U;
    data[1] = 0U;
    data[2] = 0U;
    data[3] = 8U;
    write_be32(data, 4U, m_store.block_count());
    data[8] = 0x02U;
    data[9] = static_cast<uint8_t>((m_store.block_size() >> 16U) & 0xFFU);
    data[10] = static_cast<uint8_t>((m_store.block_size() >> 8U) & 0xFFU);
    data[11] = static_cast<uint8_t>(m_store.block_size() & 0xFFU);
    clear_sense();
    return scsi_command_result{true, true, 12U};
}

scsi_command_result scsi_block_device::read10(const std::span<const uint8_t> cdb,
                                              const std::span<uint8_t> data) noexcept
{
    if (cdb.size() < 10U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_command);
    }
    const uint32_t lba = read_be32(cdb, 2U);
    const uint32_t count = read_be16(cdb, 7U);
    if (count == 0U)
    {
        clear_sense();
        return scsi_command_result{true, true, 0U};
    }
    if (lba >= m_store.block_count() || count > m_store.block_count() - lba)
    {
        return fail(k_sense_key_illegal_request, k_asc_lba_out_of_range);
    }
    const uint32_t bytes = count * m_store.block_size();
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, true, bytes};
    }
    if (data.size() < bytes)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    if (m_store.read_blocks(lba, count, data.first(bytes)) != core::error::ok)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    clear_sense();
    return scsi_command_result{true, true, bytes};
}

scsi_command_result scsi_block_device::write10(const std::span<const uint8_t> cdb,
                                               const std::span<uint8_t> data) noexcept
{
    if (cdb.size() < 10U)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_command);
    }
    const uint32_t lba = read_be32(cdb, 2U);
    const uint32_t count = read_be16(cdb, 7U);
    if (count == 0U)
    {
        clear_sense();
        return scsi_command_result{true, false, 0U};
    }
    if (lba >= m_store.block_count() || count > m_store.block_count() - lba)
    {
        return fail(k_sense_key_illegal_request, k_asc_lba_out_of_range);
    }
    const uint32_t bytes = count * m_store.block_size();
    if (data.empty())
    {
        clear_sense();
        return scsi_command_result{true, false, bytes};
    }
    if (data.size() < bytes)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    if (m_store.write_blocks(lba, count, data.first(bytes)) != core::error::ok)
    {
        return fail(k_sense_key_illegal_request, k_asc_invalid_field);
    }
    clear_sense();
    return scsi_command_result{true, false, bytes};
}

} // namespace iris::msc
