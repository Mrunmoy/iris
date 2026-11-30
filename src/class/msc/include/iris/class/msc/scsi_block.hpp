// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file scsi_block.hpp
/// @brief SCSI block command engine for BOT (USB-SCSI-001).
/// @note Opcodes from T10-SCSI-OPCODES (`t10_scsi_op_num.txt`); sense ASC/ASCQ from
///       T10-SCSI-ASC. Boot profile commands per USB-MSC-BOOT-1.0.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc
{

inline constexpr uint8_t k_scsi_test_unit_ready = 0x00U;
inline constexpr uint8_t k_scsi_request_sense = 0x03U;
inline constexpr uint8_t k_scsi_inquiry = 0x12U;
inline constexpr uint8_t k_scsi_mode_sense_6 = 0x1AU;
inline constexpr uint8_t k_scsi_start_stop_unit = 0x1BU;
inline constexpr uint8_t k_scsi_prevent_allow = 0x1EU;
inline constexpr uint8_t k_scsi_read_format_capacities = 0x23U;
inline constexpr uint8_t k_scsi_read_capacity_10 = 0x25U;
inline constexpr uint8_t k_scsi_read_10 = 0x28U;
inline constexpr uint8_t k_scsi_write_10 = 0x2AU;
inline constexpr uint8_t k_scsi_synchronize_cache_10 = 0x35U;

inline constexpr uint8_t k_sense_key_no_sense = 0x00U;
inline constexpr uint8_t k_sense_key_not_ready = 0x02U;
inline constexpr uint8_t k_sense_key_illegal_request = 0x05U;
inline constexpr uint8_t k_asc_no_additional = 0x00U;
inline constexpr uint8_t k_asc_medium_not_present = 0x3AU;
inline constexpr uint8_t k_asc_invalid_command = 0x20U;
inline constexpr uint8_t k_asc_invalid_field = 0x24U;
inline constexpr uint8_t k_asc_lba_out_of_range = 0x21U;

/// @brief Caller-owned block storage backend.
class block_store
{
public:
    [[nodiscard]] virtual uint32_t block_count() const noexcept = 0;
    [[nodiscard]] virtual uint32_t block_size() const noexcept = 0;
    [[nodiscard]] virtual bool medium_present() const noexcept
    {
        return true;
    }
    [[nodiscard]] virtual core::error read_blocks(uint32_t lba, uint32_t count,
                                                  std::span<uint8_t> out) noexcept = 0;
    [[nodiscard]] virtual core::error write_blocks(uint32_t lba, uint32_t count,
                                                   std::span<const uint8_t> in) noexcept = 0;

protected:
    ~block_store() noexcept = default;
};

struct scsi_command_result
{
    bool success{true};
    bool data_in{false};
    uint32_t data_length{0U}; ///< Bytes placed in / expected from the data buffer.
};

/// @brief Processes a CDB against a @ref block_store and maintains REQUEST SENSE state.
class scsi_block_device
{
public:
    explicit scsi_block_device(block_store& store) noexcept;

    /// @brief Execute @p cdb; for data-in fill @p data; for data-out consume @p data.
    [[nodiscard]] scsi_command_result execute(std::span<const uint8_t> cdb,
                                              std::span<uint8_t> data) noexcept;

    [[nodiscard]] uint8_t sense_key() const noexcept
    {
        return m_sense_key;
    }
    [[nodiscard]] uint8_t asc() const noexcept
    {
        return m_asc;
    }
    [[nodiscard]] uint8_t ascq() const noexcept
    {
        return m_ascq;
    }

private:
    void set_sense(uint8_t key, uint8_t asc, uint8_t ascq = 0U) noexcept;
    void clear_sense() noexcept;
    [[nodiscard]] scsi_command_result fail(uint8_t key, uint8_t asc, uint8_t ascq = 0U) noexcept;
    [[nodiscard]] scsi_command_result inquiry(std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result request_sense(std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result read_capacity10(std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result mode_sense6(std::span<const uint8_t> cdb,
                                                  std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result read_format_capacities(std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result read10(std::span<const uint8_t> cdb,
                                             std::span<uint8_t> data) noexcept;
    [[nodiscard]] scsi_command_result write10(std::span<const uint8_t> cdb,
                                              std::span<uint8_t> data) noexcept;

    block_store& m_store;
    uint8_t m_sense_key{k_sense_key_no_sense};
    uint8_t m_asc{k_asc_no_additional};
    uint8_t m_ascq{0U};
    bool m_prevent_removal{false};
};

} // namespace iris::msc
