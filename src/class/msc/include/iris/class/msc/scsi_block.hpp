// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file scsi_block.hpp
/// @brief SCSI block command engine for BOT and UASP (USB-SCSI-001).
/// @note Opcodes from T10-SCSI-OPCODES (`t10_scsi_op_num.txt`); sense ASC/ASCQ from
///       T10-SCSI-ASC (`t10_scsi_asc_num.txt`). CDB and data layouts per USB-MSC-BOOT-1.0 §3–§4
///       and USB-MSC-UFI-1.0 §4 (mode parameter header, Flexible Disk Page, capacity list).
/// @note SPC/SBC extras (INQUIRY VPD pages 00h/80h/83h, Caching mode page 08h, SERVICE ACTION
///       IN(16) / READ CAPACITY(16), READ(16), WRITE(16), UNMAP) follow the DD-016 secondary
///       references because ANSI/INCITS SPC and SBC are paywalled: Linux kernel
///       `include/scsi/scsi_proto.h` (opcodes, service actions), `drivers/usb/gadget/function/
///       f_mass_storage.c` (INQUIRY / MODE SENSE / READ CAPACITY response layouts),
///       `drivers/usb/gadget/function/f_tcm.c` and `drivers/target/target_core_sbc.c` /
///       `target_core_spc.c` (VPD, READ CAPACITY(16), UNMAP parameter list handling).

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <span>
#include <string_view>

namespace iris::msc
{

// ── operation codes (T10-SCSI-OPCODES) ──────────────────────

inline constexpr uint8_t k_scsi_test_unit_ready = 0x00U;        ///< TEST UNIT READY.
inline constexpr uint8_t k_scsi_request_sense = 0x03U;          ///< REQUEST SENSE.
inline constexpr uint8_t k_scsi_inquiry = 0x12U;                ///< INQUIRY.
inline constexpr uint8_t k_scsi_mode_sense_6 = 0x1AU;           ///< MODE SENSE(6).
inline constexpr uint8_t k_scsi_start_stop_unit = 0x1BU;        ///< START STOP UNIT.
inline constexpr uint8_t k_scsi_prevent_allow = 0x1EU;          ///< PREVENT ALLOW MEDIUM REMOVAL.
inline constexpr uint8_t k_scsi_read_format_capacities = 0x23U; ///< READ FORMAT CAPACITIES.
inline constexpr uint8_t k_scsi_read_capacity_10 = 0x25U;       ///< READ CAPACITY(10).
inline constexpr uint8_t k_scsi_read_10 = 0x28U;                ///< READ(10).
inline constexpr uint8_t k_scsi_write_10 = 0x2AU;               ///< WRITE(10).
inline constexpr uint8_t k_scsi_synchronize_cache_10 = 0x35U;   ///< SYNCHRONIZE CACHE(10).
inline constexpr uint8_t k_scsi_unmap = 0x42U;                  ///< UNMAP (DD-016).
inline constexpr uint8_t k_scsi_mode_sense_10 = 0x5AU;          ///< MODE SENSE(10).
inline constexpr uint8_t k_scsi_read_16 = 0x88U;                ///< READ(16) (DD-016).
inline constexpr uint8_t k_scsi_write_16 = 0x8AU;               ///< WRITE(16) (DD-016).
inline constexpr uint8_t k_scsi_service_action_in_16 = 0x9EU;   ///< SERVICE ACTION IN(16).
/// @brief READ CAPACITY(16) service action of SERVICE ACTION IN(16) (DD-016:
///        `scsi_proto.h` `SAI_READ_CAPACITY_16`).
inline constexpr uint8_t k_sai_read_capacity_16 = 0x10U;

// ── sense keys (USB-MSC-UFI-1.0 Table 50) ───────────────────

inline constexpr uint8_t k_sense_key_no_sense = 0x00U;        ///< NO SENSE.
inline constexpr uint8_t k_sense_key_not_ready = 0x02U;       ///< NOT READY.
inline constexpr uint8_t k_sense_key_medium_error = 0x03U;    ///< MEDIUM ERROR.
inline constexpr uint8_t k_sense_key_illegal_request = 0x05U; ///< ILLEGAL REQUEST.
inline constexpr uint8_t k_sense_key_data_protect = 0x07U;    ///< DATA PROTECT.

// ── additional sense codes (T10-SCSI-ASC) ───────────────────

inline constexpr uint8_t k_asc_no_additional = 0x00U;          ///< 00h/00h.
inline constexpr uint8_t k_asc_not_ready = 0x04U;              ///< 04h/00h cause not reportable.
inline constexpr uint8_t k_asc_write_error = 0x0CU;            ///< 0Ch/00h WRITE ERROR.
inline constexpr uint8_t k_asc_unrecovered_read = 0x11U;       ///< 11h/00h UNRECOVERED READ ERROR.
inline constexpr uint8_t k_asc_parameter_list_length = 0x1AU;  ///< 1Ah/00h PARAM LIST LENGTH ERROR.
inline constexpr uint8_t k_asc_invalid_command = 0x20U;        ///< 20h/00h INVALID OPERATION CODE.
inline constexpr uint8_t k_asc_lba_out_of_range = 0x21U;       ///< 21h/00h LBA OUT OF RANGE.
inline constexpr uint8_t k_asc_invalid_field = 0x24U;          ///< 24h/00h INVALID FIELD IN CDB.
inline constexpr uint8_t k_asc_invalid_parameter = 0x26U;      ///< 26h/00h INVALID FIELD IN PARAM.
inline constexpr uint8_t k_asc_write_protected = 0x27U;        ///< 27h/00h WRITE PROTECTED.
inline constexpr uint8_t k_asc_saving_not_supported = 0x39U;   ///< 39h/00h SAVING NOT SUPPORTED.
inline constexpr uint8_t k_asc_medium_not_present = 0x3AU;     ///< 3Ah/00h MEDIUM NOT PRESENT.
inline constexpr uint8_t k_asc_medium_removal_prevent = 0x53U; ///< 53h/02h REMOVAL PREVENTED.
inline constexpr uint8_t k_ascq_medium_removal_prevent = 0x02U; ///< ASCQ paired with 53h.

// ── response sizes ───────────────────────────────────────────

inline constexpr uint32_t k_inquiry_data_length = 36U;       ///< USB-MSC-BOOT-1.0 Table 2.
inline constexpr uint32_t k_request_sense_length = 18U;      ///< USB-MSC-BOOT-1.0 §3.3.
inline constexpr uint32_t k_read_capacity_10_length = 8U;    ///< USB-MSC-BOOT-1.0 Table 13.
inline constexpr uint32_t k_format_capacity_length = 12U;    ///< UFI Tables 31–32 (header + 1).
inline constexpr uint32_t k_flexible_disk_page_length = 32U; ///< UFI Table 19 (05h, 1Eh + 2).
inline constexpr uint8_t k_mode_page_flexible_disk = 0x05U;  ///< Flexible Disk Page code.
inline constexpr uint8_t k_mode_page_caching = 0x08U;        ///< Caching mode page (DD-016).
inline constexpr uint8_t k_mode_page_all = 0x3FU;            ///< "Return all pages".
inline constexpr uint32_t k_caching_page_length = 20U;       ///< 08h, 12h + 2 (DD-016).
inline constexpr uint8_t k_caching_wce_bit = 0x04U;          ///< Caching page byte 2 bit 2.
inline constexpr uint8_t k_caching_rcd_bit = 0x01U;          ///< Caching page byte 2 bit 0.
inline constexpr uint32_t k_read_capacity_16_length = 32U;   ///< READ CAPACITY(16) data (DD-016).

// ── vital product data (DD-016: SPC via target_core_spc.c) ──

inline constexpr uint8_t k_vpd_supported_pages = 0x00U;       ///< Supported VPD Pages.
inline constexpr uint8_t k_vpd_unit_serial = 0x80U;           ///< Unit Serial Number.
inline constexpr uint8_t k_vpd_device_id = 0x83U;             ///< Device Identification.
inline constexpr uint32_t k_vpd_header_length = 4U;           ///< Common VPD page header.
inline constexpr size_t k_max_serial_length = 32U;            ///< Serial number capacity (chars).
inline constexpr uint8_t k_designator_code_set_ascii = 0x02U; ///< CODE SET 2h (ASCII).
inline constexpr uint8_t k_designator_type_t10 = 0x01U;       ///< DESIGNATOR TYPE 1h (T10 vendor).

// ── UNMAP (DD-016: SBC via target_core_sbc.c sbc_execute_unmap) ──

inline constexpr uint32_t k_unmap_header_length = 8U;      ///< UNMAP parameter list header.
inline constexpr uint32_t k_unmap_descriptor_length = 16U; ///< UNMAP block descriptor.
inline constexpr uint32_t k_max_unmap_descriptors = 8U;    ///< Descriptors per UNMAP command.

/// @brief Caller-owned block storage backend.
/// @note Error mapping applied by @ref scsi_block_device to every fallible hook:
///       `disconnected` / `not_configured` → NOT READY, MEDIUM NOT PRESENT;
///       `busy` / `would_block` / `timeout` → NOT READY, LOGICAL UNIT NOT READY;
///       `unsupported` → DATA PROTECT, WRITE PROTECTED;
///       `invalid_argument` / `not_found` / `overflow` → ILLEGAL REQUEST, LBA OUT OF RANGE;
///       anything else (e.g. `io_error`) → MEDIUM ERROR (read: 11h, write/flush: 0Ch).
class block_store
{
public:
    // ── geometry ─────────────────────────────────────────────

    /// @brief Number of addressable logical blocks.
    /// @return Block count; zero means no usable medium.
    [[nodiscard]] virtual uint32_t block_count() const noexcept = 0;

    /// @brief Logical block length in bytes.
    /// @return Block size; zero means no usable medium.
    [[nodiscard]] virtual uint32_t block_size() const noexcept = 0;

    /// @brief Whether a medium is currently present.
    /// @return true by default (fixed medium).
    [[nodiscard]] virtual bool medium_present() const noexcept
    {
        return true;
    }

    /// @brief Whether the medium is write protected.
    /// @return false by default.
    [[nodiscard]] virtual bool read_only() const noexcept
    {
        return false;
    }

    // ── data ─────────────────────────────────────────────────

    /// @brief Read @p count whole blocks starting at @p lba.
    /// @param lba First logical block.
    /// @param count Number of blocks; `out.size() == count * block_size()`.
    /// @param out Destination.
    /// @return @ref core::error::ok or a backend error (see class note for sense mapping).
    [[nodiscard]] virtual core::error read_blocks(uint32_t lba, uint32_t count,
                                                  std::span<uint8_t> out) noexcept = 0;

    /// @brief Write @p count whole blocks starting at @p lba.
    /// @param lba First logical block.
    /// @param count Number of blocks; `in.size() == count * block_size()`.
    /// @param in Source.
    /// @return @ref core::error::ok or a backend error (see class note for sense mapping).
    [[nodiscard]] virtual core::error write_blocks(uint32_t lba, uint32_t count,
                                                   std::span<const uint8_t> in) noexcept = 0;

    // ── optional hooks ───────────────────────────────────────

    /// @brief Number of addressable logical blocks for 64-bit (LBA64) addressing.
    /// @return @ref block_count by default; override for media beyond 2^32 blocks.
    [[nodiscard]] virtual uint64_t block_count64() const noexcept
    {
        return block_count();
    }

    /// @brief 64-bit LBA variant of @ref read_blocks (READ(16) and all block reads).
    /// @param lba First logical block.
    /// @param count Number of blocks; `out.size() == count * block_size()`.
    /// @param out Destination.
    /// @return Forwards to @ref read_blocks when @p lba fits 32 bits, else
    ///         @ref core::error::invalid_argument.
    [[nodiscard]] virtual core::error read_blocks64(uint64_t lba, uint32_t count,
                                                    std::span<uint8_t> out) noexcept
    {
        if (lba > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        {
            return core::error::invalid_argument;
        }
        return read_blocks(static_cast<uint32_t>(lba), count, out);
    }

    /// @brief 64-bit LBA variant of @ref write_blocks (WRITE(16) and all block writes).
    /// @param lba First logical block.
    /// @param count Number of blocks; `data.size() == count * block_size()`.
    /// @param data Source.
    /// @return Forwards to @ref write_blocks when @p lba fits 32 bits, else
    ///         @ref core::error::invalid_argument.
    [[nodiscard]] virtual core::error write_blocks64(uint64_t lba, uint32_t count,
                                                     std::span<const uint8_t> data) noexcept
    {
        if (lba > static_cast<uint64_t>(std::numeric_limits<uint32_t>::max()))
        {
            return core::error::invalid_argument;
        }
        return write_blocks(static_cast<uint32_t>(lba), count, data);
    }

    /// @brief Deallocate @p count blocks starting at @p lba (UNMAP).
    /// @return @ref core::error::ok by default (unmapping is advisory).
    [[nodiscard]] virtual core::error unmap_blocks(uint64_t /*lba*/, uint32_t /*count*/) noexcept
    {
        return core::error::ok;
    }

    /// @brief Whether a volatile write cache is enabled (Caching mode page WCE bit).
    /// @return false by default.
    [[nodiscard]] virtual bool write_cache_enabled() const noexcept
    {
        return false;
    }

    /// @brief Commit cached writes (SYNCHRONIZE CACHE).
    /// @return @ref core::error::ok by default.
    [[nodiscard]] virtual core::error flush() noexcept
    {
        return core::error::ok;
    }

    /// @brief Lock or unlock medium removal (PREVENT ALLOW MEDIUM REMOVAL).
    /// @param prevent true to prevent removal.
    /// @return @ref core::error::ok by default.
    [[nodiscard]] virtual core::error set_prevent_removal(bool /*prevent*/) noexcept
    {
        return core::error::ok;
    }

    /// @brief Start/stop or load/eject the medium (START STOP UNIT).
    /// @param start START bit.
    /// @param load_eject LOEJ bit.
    /// @return @ref core::error::ok by default.
    [[nodiscard]] virtual core::error start_stop(bool /*start*/, bool /*load_eject*/) noexcept
    {
        return core::error::ok;
    }

protected:
    ~block_store() noexcept = default;
};

/// @brief Side-effect-free description of what the device intends for a CDB.
struct scsi_command_plan
{
    /// @brief Device intent (USB-MSC-BOT-1.0 Table 6.1: Dn / Di / Do).
    enum class data_dir : uint8_t
    {
        none, ///< Dn.
        in,   ///< Di.
        out,  ///< Do.
    };

    bool valid_cdb{false}; ///< false → CHECK CONDITION before any data phase (plan is Dn).
    data_dir direction{data_dir::none}; ///< Dn whenever the command moves no data.
    uint32_t device_length{0U};         ///< Exact byte count the device intends to move.
};

/// @brief Outcome of @ref scsi_block_device::begin or @ref scsi_block_device::execute.
struct scsi_command_result
{
    bool success{true};       ///< false → CHECK CONDITION (sense updated).
    bool data_in{false};      ///< Data moves device → host.
    uint32_t data_length{0U}; ///< Bytes placed in / expected from the data buffer.
};

/// @brief Processes CDBs against a @ref block_store and maintains REQUEST SENSE state.
/// @note Commands are executed in three steps so a transport can resolve host/device
///       disagreement before any side effect: @ref plan (const), @ref begin (sense update,
///       non-data side effects, response staging), then @ref read_chunk / @ref write_chunk
///       for the data phase in bounded, block-aligned pieces.
class scsi_block_device
{
public:
    /// @brief Capacity of the internal staging buffer for non-block Di responses and Do
    ///        parameter lists (sized for a full UNMAP parameter list).
    static constexpr size_t k_response_capacity =
        k_unmap_header_length + (k_max_unmap_descriptors * k_unmap_descriptor_length);

    /// @brief Default Unit Serial Number (VPD 80h).
    static constexpr std::string_view k_default_serial = "IRIS-MSC-0000001";

    // ── construction ─────────────────────────────────────────

    /// @brief Bind to a storage backend.
    /// @param store Backend; must outlive this object.
    explicit scsi_block_device(block_store& store) noexcept;

    scsi_block_device(const scsi_block_device&) = delete;
    scsi_block_device& operator=(const scsi_block_device&) = delete;

    // ── planning ─────────────────────────────────────────────

    /// @brief Resolve device intent for @p cdb without touching storage or sense state.
    /// @param cdb Command descriptor block (may be padded beyond the opcode's length).
    /// @return Direction and exact byte count; Dn with zero length whenever the command
    ///         would fail before moving data.
    [[nodiscard]] scsi_command_plan plan(std::span<const uint8_t> cdb) const noexcept;

    // ── streaming execution ──────────────────────────────────

    /// @brief Start @p cdb: update sense, run non-data commands, stage Di responses.
    /// @param cdb Command descriptor block.
    /// @return Result whose direction/length equal @ref plan when successful.
    [[nodiscard]] scsi_command_result begin(std::span<const uint8_t> cdb) noexcept;

    /// @brief Byte granularity that non-final data chunks must respect.
    /// @return Block size for an active READ(10)/WRITE(10), otherwise 1.
    [[nodiscard]] uint32_t transfer_granularity() const noexcept;

    /// @brief Produce Di bytes `[offset, offset + out.size())` of the active command.
    /// @param offset Byte offset into the data phase; multiple of @ref transfer_granularity.
    /// @param out Destination; size is a multiple of @ref transfer_granularity.
    /// @return @ref core::error::ok, @ref core::error::invalid_state with no Di command,
    ///         @ref core::error::invalid_argument for misaligned/out-of-range requests, or the
    ///         backend error (sense updated, command aborted).
    [[nodiscard]] core::error read_chunk(uint32_t offset, std::span<uint8_t> out) noexcept;

    /// @brief Consume Do bytes `[offset, offset + in.size())` of the active command.
    /// @param offset Byte offset into the data phase; multiple of @ref transfer_granularity.
    /// @param in Source; size is a multiple of @ref transfer_granularity.
    /// @return @ref core::error::ok, @ref core::error::invalid_state with no Do command,
    ///         @ref core::error::invalid_argument for misaligned/out-of-range requests, or the
    ///         backend error (sense updated, command aborted).
    [[nodiscard]] core::error write_chunk(uint32_t offset, std::span<const uint8_t> in) noexcept;

    // ── single-shot execution ────────────────────────────────

    /// @brief Run @p cdb to completion with a caller buffer holding the whole data phase.
    /// @param cdb Command descriptor block.
    /// @param data Di destination or Do source; at least the planned length.
    /// @return Command outcome.
    [[nodiscard]] scsi_command_result execute(std::span<const uint8_t> cdb,
                                              std::span<uint8_t> data) noexcept;

    // ── configuration ──────────────────────────────────────

    /// @brief Set the Unit Serial Number reported by INQUIRY VPD page 80h.
    /// @param serial Printable ASCII (20h..7Eh), 1..@ref k_max_serial_length characters.
    /// @return @ref core::error::ok, @ref core::error::invalid_length for an empty or too long
    ///         serial, or @ref core::error::invalid_argument for non-printable characters.
    [[nodiscard]] core::error set_serial_number(std::string_view serial) noexcept;

    /// @brief Unit Serial Number reported by VPD page 80h.
    /// @return View into internal storage, valid while this object lives.
    [[nodiscard]] std::string_view serial_number() const noexcept
    {
        return std::string_view{m_serial.data(), m_serial_length};
    }

    // ── observers ────────────────────────────────────────────

    /// @brief Whether the active command streams whole logical blocks (READ/WRITE 10/16).
    /// @return true after a successful @ref begin of a block READ/WRITE with data.
    [[nodiscard]] bool streaming_blocks() const noexcept
    {
        return m_active == active_kind::read || m_active == active_kind::write;
    }

    /// @brief Current sense key.
    /// @return Sense key reported by the next REQUEST SENSE.
    [[nodiscard]] uint8_t sense_key() const noexcept
    {
        return m_sense_key;
    }

    /// @brief Current additional sense code.
    /// @return ASC reported by the next REQUEST SENSE.
    [[nodiscard]] uint8_t asc() const noexcept
    {
        return m_asc;
    }

    /// @brief Current additional sense code qualifier.
    /// @return ASCQ reported by the next REQUEST SENSE.
    [[nodiscard]] uint8_t ascq() const noexcept
    {
        return m_ascq;
    }

    /// @brief Whether PREVENT ALLOW MEDIUM REMOVAL currently prevents removal.
    /// @return Prevent state.
    [[nodiscard]] bool prevent_removal() const noexcept
    {
        return m_prevent_removal;
    }

private:
    enum class active_kind : uint8_t
    {
        none,
        response,
        read,
        write,
        parameter,
    };

    /// Sense to raise when the command fails preflight; key == NO SENSE means proceed.
    struct preflight_result
    {
        scsi_command_plan plan{};
        uint8_t key{k_sense_key_no_sense};
        uint8_t asc{k_asc_no_additional};
        uint8_t ascq{0U};
    };

    [[nodiscard]] preflight_result preflight(std::span<const uint8_t> cdb) const noexcept;
    [[nodiscard]] preflight_result preflight_mode_sense(std::span<const uint8_t> cdb,
                                                        bool ten) const noexcept;
    [[nodiscard]] preflight_result preflight_block_io(std::span<const uint8_t> cdb, bool write,
                                                      bool sixteen) const noexcept;
    [[nodiscard]] preflight_result preflight_inquiry(std::span<const uint8_t> cdb) const noexcept;
    [[nodiscard]] preflight_result
    preflight_service_action_in(std::span<const uint8_t> cdb) const noexcept;
    [[nodiscard]] preflight_result preflight_unmap(std::span<const uint8_t> cdb) const noexcept;
    [[nodiscard]] uint32_t mode_pages_length(uint8_t page_code, bool ten) const noexcept;

    void set_sense(uint8_t key, uint8_t asc, uint8_t ascq = 0U) noexcept;
    void clear_sense() noexcept;
    void map_store_error(core::error err, bool write) noexcept;
    void stage_inquiry() noexcept;
    void stage_vpd(uint8_t page_code) noexcept;
    void stage_read_capacity_16() noexcept;
    [[nodiscard]] uint32_t stage_flexible_disk_page(std::span<uint8_t> page,
                                                    bool changeable) const noexcept;
    [[nodiscard]] uint32_t stage_caching_page(std::span<uint8_t> page,
                                              bool changeable) const noexcept;
    [[nodiscard]] core::error execute_unmap(std::span<const uint8_t> parameters) noexcept;
    void stage_request_sense() noexcept;
    void stage_read_capacity() noexcept;
    void stage_read_format_capacities() noexcept;
    void stage_mode_sense(std::span<const uint8_t> cdb, bool ten) noexcept;
    [[nodiscard]] bool run_non_data(std::span<const uint8_t> cdb) noexcept;

    block_store& m_store;
    uint8_t m_sense_key{k_sense_key_no_sense};
    uint8_t m_asc{k_asc_no_additional};
    uint8_t m_ascq{0U};
    bool m_prevent_removal{false};
    active_kind m_active{active_kind::none};
    uint64_t m_active_lba{0U};
    uint32_t m_active_length{0U};
    uint32_t m_active_block_size{0U};
    std::array<uint8_t, k_response_capacity> m_response{};
    std::array<char, k_max_serial_length> m_serial{};
    size_t m_serial_length{0U};
};

} // namespace iris::msc
