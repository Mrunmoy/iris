// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uasp.hpp
/// @brief USB Attached SCSI (UASP) Information Unit codecs and 4-pipe tagged engine
///        (USB-UASP-001).
/// @note Local `UASP Rev 1.0.pdf` Table 1 names "Pipe Usage Class Specific Descriptor" and
///       `Mass_Storage_Specification_Overview` Table 4 allocates `24h` for it.
/// @note Information Unit IDs, field offsets, task management function codes and response codes
///       are defined by T10 UAS (ANSI/INCITS 471), which is paywalled. Per DD-016 every IU layout
///       in this file follows the Linux kernel secondary references `include/linux/usb/uas.h`
///       (`struct command_iu`, `sense_iu`, `response_iu`, `task_mgmt_iu`, `IU_ID_*`, `TMF_*`,
///       `RC_*`), cross-checked against `drivers/usb/storage/uas.c` (host side) and
///       `drivers/usb/gadget/function/f_tcm.c` (device side). SCSI status codes follow
///       `include/scsi/scsi_proto.h`. All multi-byte IU fields are big-endian.

#pragma once

#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc::uasp
{

// ── pipe usage descriptor ────────────────────────────────────

/// @brief Descriptor name from UASP Rev 1.0 Table 1.
inline constexpr char k_pipe_usage_descriptor_name[] = "Pipe Usage Class Specific Descriptor";

/// @brief `bDescriptorType` for Pipe Usage (Mass Storage Overview v1.4 Table 4: `24h`).
inline constexpr uint8_t k_pipe_usage_descriptor_type = 0x24U;

/// @brief Pipe ID values (UASP CTS DS_01..DS_04; DD-016 `uas.h` `CMD_PIPE_ID` ...).
inline constexpr uint8_t k_pipe_id_command = 0x01U;
inline constexpr uint8_t k_pipe_id_status = 0x02U;
inline constexpr uint8_t k_pipe_id_data_in = 0x03U;
inline constexpr uint8_t k_pipe_id_data_out = 0x04U;

/// @brief Pipe Usage class-specific descriptor.
/// @note Wire layout `[bLength = 4, bDescriptorType = 24h, bPipeID, bReserved = 0]`
///       (DD-016: `uas.h` `struct usb_pipe_usage_descriptor`).
struct pipe_usage_descriptor
{
    static constexpr uint8_t k_size = 4U;           ///< bLength.
    static constexpr size_t k_offset_length = 0U;   ///< bLength offset.
    static constexpr size_t k_offset_type = 1U;     ///< bDescriptorType offset.
    static constexpr size_t k_offset_pipe_id = 2U;  ///< bPipeID offset.
    static constexpr size_t k_offset_reserved = 3U; ///< bReserved offset.

    uint8_t b_pipe_id{k_pipe_id_command}; ///< One of the `k_pipe_id_*` values.

    /// @brief Encode the 4-byte descriptor.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return @ref core::error::ok or @ref core::error::invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept
    {
        if (out.size() < k_size)
        {
            return core::error::invalid_length;
        }
        out[k_offset_length] = k_size;
        out[k_offset_type] = k_pipe_usage_descriptor_type;
        out[k_offset_pipe_id] = b_pipe_id;
        out[k_offset_reserved] = 0U;
        return core::error::ok;
    }
};

// ── information unit identifiers ─────────────────────────────

/// @brief IU ID carried in byte 0 of every Information Unit (DD-016: `uas.h` `IU_ID_*`).
enum class iu_id : uint8_t
{
    command = 0x01U,     ///< COMMAND IU (host → device, Command pipe).
    sense = 0x03U,       ///< SENSE IU (`IU_ID_STATUS`, device → host, Status pipe).
    response = 0x04U,    ///< RESPONSE IU (device → host, Status pipe).
    task_mgmt = 0x05U,   ///< TASK MANAGEMENT IU (host → device, Command pipe).
    read_ready = 0x06U,  ///< READ READY IU (device → host, Status pipe).
    write_ready = 0x07U, ///< WRITE READY IU (device → host, Status pipe).
};

/// @brief First tag value usable by the host (DD-016: `uas.c` allocates tags from 1).
inline constexpr uint16_t k_min_tag = 0x0001U;
/// @brief Last tag value usable by the host; FFFFh is reserved.
inline constexpr uint16_t k_max_tag = 0xFFFEU;

/// @brief Whether @p tag is a valid host-assigned IU tag.
/// @param tag Tag value.
/// @return true for `1..0xFFFE`.
[[nodiscard]] constexpr bool tag_valid(const uint16_t tag) noexcept
{
    return tag >= k_min_tag && tag <= k_max_tag;
}

// ── SCSI status / task management codes ─────────────────────

/// @brief SCSI status codes carried in SENSE IU (DD-016: `scsi_proto.h` `SAM_STAT_*`).
inline constexpr uint8_t k_status_good = 0x00U;
inline constexpr uint8_t k_status_check_condition = 0x02U;
inline constexpr uint8_t k_status_busy = 0x08U;
inline constexpr uint8_t k_status_reservation_conflict = 0x18U;
inline constexpr uint8_t k_status_task_set_full = 0x28U;

/// @brief Task management function codes (DD-016: `uas.h` `TMF_*`).
inline constexpr uint8_t k_tmf_abort_task = 0x01U;
inline constexpr uint8_t k_tmf_abort_task_set = 0x02U;
inline constexpr uint8_t k_tmf_clear_task_set = 0x04U;
inline constexpr uint8_t k_tmf_logical_unit_reset = 0x08U;
inline constexpr uint8_t k_tmf_i_t_nexus_reset = 0x10U;
inline constexpr uint8_t k_tmf_clear_aca = 0x40U;
inline constexpr uint8_t k_tmf_query_task = 0x80U;
inline constexpr uint8_t k_tmf_query_task_set = 0x81U;
inline constexpr uint8_t k_tmf_query_async_event = 0x82U;

/// @brief RESPONSE IU response codes (DD-016: `uas.h` `RC_*`).
inline constexpr uint8_t k_rc_tmf_complete = 0x00U;
inline constexpr uint8_t k_rc_invalid_iu = 0x02U;
inline constexpr uint8_t k_rc_tmf_not_supported = 0x04U;
inline constexpr uint8_t k_rc_tmf_failed = 0x05U;
inline constexpr uint8_t k_rc_tmf_succeeded = 0x08U;
inline constexpr uint8_t k_rc_incorrect_lun = 0x09U;
inline constexpr uint8_t k_rc_overlapped_tag = 0x0AU;

/// @brief Fixed-format sense data length embedded in a CHECK CONDITION SENSE IU.
inline constexpr uint16_t k_sense_data_length = 18U;

// ── information units ────────────────────────────────────────

/// @brief COMMAND IU (DD-016: `uas.h` `struct command_iu`).
/// @note Wire layout (32 bytes + additional CDB bytes): `[0] IU ID 01h, [1] reserved,
///       [2..3] tag (BE), [4] task priority (bits 6..3) / attribute (bits 2..0), [5] reserved,
///       [6] additional CDB length in bytes (bits 7..2, multiple of 4), [7] reserved,
///       [8..15] LUN, [16..31] CDB`. Only 16-byte CDBs are carried; a non-zero additional
///       CDB length is rejected with @ref core::error::unsupported.
struct command_iu
{
    static constexpr size_t k_size = 32U;     ///< Header (16) + 16-byte CDB.
    static constexpr size_t k_cdb_size = 16U; ///< Base CDB field length.

    uint16_t tag{k_min_tag};        ///< Command tag (1..FFFEh).
    uint8_t prio_attr{0U};          ///< Task priority / attribute byte.
    uint8_t add_cdb_len{0U};        ///< Additional CDB length in bytes (multiple of 4).
    std::array<uint8_t, 8U> lun{};  ///< SAM 8-byte LUN.
    std::array<uint8_t, 16U> cdb{}; ///< CDB, zero-padded to 16 bytes.
    uint8_t cdb_len{k_cdb_size};    ///< Effective CDB length (16 + @ref add_cdb_len).

    /// @brief Encode the IU.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return Bytes written, @ref core::error::invalid_length, @ref core::error::invalid_argument
    ///         for a reserved tag, or @ref core::error::unsupported for additional CDB bytes.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a COMMAND IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length when truncated,
    ///         @ref core::error::malformed for a wrong IU ID or reserved tag, or
    ///         @ref core::error::unsupported for additional CDB bytes.
    [[nodiscard]] static core::result<command_iu> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief SENSE IU (DD-016: `uas.h` `struct sense_iu`, `IU_ID_STATUS`).
/// @note Wire layout (16 + length bytes): `[0] IU ID 03h, [1] reserved, [2..3] tag,
///       [4..5] status qualifier, [6] status, [7..13] reserved, [14..15] sense length,
///       [16..] sense data`. Sense data is bounded to @ref k_sense_data_length bytes.
struct sense_iu
{
    static constexpr size_t k_header_size = 16U; ///< Fixed part before sense data.
    static constexpr size_t k_max_size = k_header_size + k_sense_data_length; ///< Max bytes.

    uint16_t tag{0U};                                      ///< Tag of the completed command.
    uint16_t status_qualifier{0U};                         ///< SAM status qualifier.
    uint8_t status{k_status_good};                         ///< SCSI status.
    uint16_t length{0U};                                   ///< Valid bytes in @ref sense_data.
    std::array<uint8_t, k_sense_data_length> sense_data{}; ///< Fixed-format sense data.

    /// @brief Encode the IU (`16 + length` bytes).
    /// @param out Destination.
    /// @return Bytes written, @ref core::error::invalid_length, or
    ///         @ref core::error::invalid_argument when @ref length exceeds the sense buffer.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a SENSE IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length when truncated,
    ///         @ref core::error::malformed for a wrong IU ID, or @ref core::error::unsupported
    ///         when the sense length exceeds @ref k_sense_data_length.
    [[nodiscard]] static core::result<sense_iu> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief RESPONSE IU (DD-016: `uas.h` `struct response_iu`).
/// @note Wire layout (8 bytes): `[0] IU ID 04h, [1] reserved, [2..3] tag,
///       [4..6] additional response information, [7] response code`.
struct response_iu
{
    static constexpr size_t k_size = 8U; ///< Wire length.

    uint16_t tag{0U};                            ///< Tag of the IU being answered.
    std::array<uint8_t, 3U> add_response_info{}; ///< Additional response information.
    uint8_t response_code{k_rc_tmf_complete};    ///< One of the `k_rc_*` values.

    /// @brief Encode the IU.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return Bytes written or @ref core::error::invalid_length.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a RESPONSE IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length, or @ref core::error::malformed.
    [[nodiscard]] static core::result<response_iu> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief TASK MANAGEMENT IU (DD-016: `uas.h` `struct task_mgmt_iu`).
/// @note Wire layout (16 bytes): `[0] IU ID 05h, [1] reserved, [2..3] tag, [4] function,
///       [5] reserved, [6..7] task tag, [8..15] LUN`.
struct task_management_iu
{
    static constexpr size_t k_size = 16U; ///< Wire length.

    uint16_t tag{k_min_tag};            ///< Tag of this task management request (1..FFFEh).
    uint8_t function{k_tmf_abort_task}; ///< One of the `k_tmf_*` values.
    uint16_t task_tag{0U};              ///< Tag of the task being managed (ABORT/QUERY TASK).
    std::array<uint8_t, 8U> lun{};      ///< SAM 8-byte LUN.

    /// @brief Encode the IU.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return Bytes written, @ref core::error::invalid_length, or
    ///         @ref core::error::invalid_argument for a reserved tag.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a TASK MANAGEMENT IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length, or @ref core::error::malformed for
    ///         a wrong IU ID or reserved tag.
    [[nodiscard]] static core::result<task_management_iu>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief READ READY IU (DD-016: `uas.h` common `struct iu` header, `IU_ID_READ_READY`).
/// @note Wire layout (4 bytes): `[0] IU ID 06h, [1] reserved, [2..3] tag`.
struct read_ready_iu
{
    static constexpr size_t k_size = 4U; ///< Wire length.

    uint16_t tag{0U}; ///< Tag of the command whose Data-In phase may start.

    /// @brief Encode the IU.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return Bytes written or @ref core::error::invalid_length.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a READ READY IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length, or @ref core::error::malformed.
    [[nodiscard]] static core::result<read_ready_iu>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief WRITE READY IU (DD-016: `uas.h` common `struct iu` header, `IU_ID_WRITE_READY`).
/// @note Wire layout (4 bytes): `[0] IU ID 07h, [1] reserved, [2..3] tag`.
struct write_ready_iu
{
    static constexpr size_t k_size = 4U; ///< Wire length.

    uint16_t tag{0U}; ///< Tag of the command whose Data-Out phase may start.

    /// @brief Encode the IU.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return Bytes written or @ref core::error::invalid_length.
    [[nodiscard]] core::result<size_t> encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode a WRITE READY IU.
    /// @param bytes Wire bytes.
    /// @return Decoded IU, @ref core::error::invalid_length, or @ref core::error::malformed.
    [[nodiscard]] static core::result<write_ready_iu>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── tagged command engine ────────────────────────────────────

/// @brief Bounded, zero-heap UASP device engine over the Command / Status / Data-In /
///        Data-Out pipes.
/// @note Flow (DD-016, modelled on `f_tcm.c` UASP mode): a COMMAND IU fed from the Command
///       pipe is planned with @ref scsi_block_device::plan. Dn commands run immediately and
///       queue a SENSE IU. Di commands queue READ READY and stream through @ref pull_data_in;
///       Do commands queue WRITE READY and stream through @ref feed_data_out. Each data phase
///       ends with a SENSE IU. All Status pipe IUs are delivered FIFO by @ref pull_status_iu.
/// @note Concurrency: up to @ref k_max_tags commands may be in their data phase at once and may
///       be serviced in any order. Block READ/WRITE data chunks must be whole logical blocks;
///       non-block Di responses and Do parameter lists (e.g. UNMAP) are staged per tag.
/// @warning Not reentrant; call from a single execution context.
class uasp_device
{
public:
    static constexpr size_t k_max_tags = 8U;  ///< Concurrent data-phase commands.
    static constexpr size_t k_max_luns = 16U; ///< Logical units addressable.
    /// @brief Status pipe queue depth: a ready IU and a final SENSE IU per tag, plus room for
    ///        task management / rejection responses.
    static constexpr size_t k_status_queue_depth = 3U * k_max_tags;
    /// @brief Per-tag staging for non-block responses and parameter lists.
    static constexpr size_t k_tag_buffer_size = scsi_block_device::k_response_capacity;

    // ── construction ─────────────────────────────────────────

    /// @brief Serve a single LUN (LUN 0).
    /// @param scsi Block device; must outlive this object.
    explicit uasp_device(scsi_block_device& scsi) noexcept;

    /// @brief Serve up to @ref k_max_luns LUNs; LUN n is @p luns[n].
    /// @param luns Contiguous LUN table; a null entry ends the table.
    explicit uasp_device(std::span<scsi_block_device* const> luns) noexcept;

    uasp_device(const uasp_device&) = delete;
    uasp_device& operator=(const uasp_device&) = delete;

    // ── command pipe ─────────────────────────────────────────

    /// @brief Consume one COMMAND or TASK MANAGEMENT IU from the Command pipe.
    /// @param bytes IU bytes.
    /// @return @ref core::error::ok when the IU was consumed (protocol rejections such as
    ///         INVALID IU, INCORRECT LUN, OVERLAPPED TAG or TASK SET FULL are reported on the
    ///         Status pipe), @ref core::error::invalid_length when shorter than the 4-byte IU
    ///         header, or @ref core::error::queue_full when the Status pipe queue cannot accept
    ///         the outcome (the IU is not processed).
    [[nodiscard]] core::error feed_command_iu(std::span<const uint8_t> bytes) noexcept;

    // ── status pipe ──────────────────────────────────────────

    /// @brief Dequeue the next Status pipe IU (READ READY / WRITE READY / SENSE / RESPONSE).
    /// @param out Destination; at least @ref sense_iu::k_max_size bytes always suffices.
    /// @return Bytes written, @ref core::error::would_block when nothing is pending, or
    ///         @ref core::error::invalid_length when @p out is too small (nothing dequeued).
    [[nodiscard]] core::result<size_t> pull_status_iu(std::span<uint8_t> out) noexcept;

    /// @brief Number of Status pipe IUs waiting.
    /// @return Queue occupancy.
    [[nodiscard]] size_t pending_status() const noexcept
    {
        return m_status_count;
    }

    // ── data pipes ───────────────────────────────────────────

    /// @brief Produce the next Data-In bytes for @p tag.
    /// @param tag Command tag in its Data-In phase.
    /// @param out Destination; block READs fill whole blocks only.
    /// @return Bytes produced; @ref core::error::not_found for an unknown tag,
    ///         @ref core::error::invalid_state when the tag is not in Data-In,
    ///         @ref core::error::invalid_length when @p out cannot hold one block, or the
    ///         backend error (CHECK CONDITION SENSE IU queued, tag released).
    [[nodiscard]] core::result<size_t> pull_data_in(uint16_t tag, std::span<uint8_t> out) noexcept;

    /// @brief Consume the next Data-Out bytes for @p tag.
    /// @param tag Command tag in its Data-Out phase.
    /// @param data Source; block WRITEs require whole blocks.
    /// @return @ref core::error::ok, @ref core::error::not_found for an unknown tag,
    ///         @ref core::error::invalid_state when the tag is not in Data-Out,
    ///         @ref core::error::invalid_length for misaligned chunks,
    ///         @ref core::error::overflow beyond the expected length, or the command failure
    ///         (CHECK CONDITION SENSE IU queued, tag released).
    [[nodiscard]] core::error feed_data_out(uint16_t tag, std::span<const uint8_t> data) noexcept;

    // ── lifecycle ────────────────────────────────────────────

    /// @brief Drop every active tag and pending Status pipe IU (bus reset / deconfigure).
    void on_bus_reset() noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Number of commands currently in a data phase.
    /// @return Active tag count.
    [[nodiscard]] size_t active_tags() const noexcept;

    /// @brief Whether @p tag is in a data phase.
    /// @param tag Command tag.
    /// @return true if active.
    [[nodiscard]] bool tag_active(uint16_t tag) const noexcept;

    /// @brief Number of logical units served.
    /// @return LUN count.
    [[nodiscard]] size_t lun_count() const noexcept
    {
        return m_lun_count;
    }

private:
    enum class phase : uint8_t
    {
        idle,
        data_in,
        data_out,
    };

    struct tag_slot
    {
        phase state{phase::idle};
        uint16_t tag{0U};
        uint8_t lun{0U};
        bool block{false};
        uint32_t length{0U};
        uint32_t offset{0U};
        std::array<uint8_t, command_iu::k_cdb_size> cdb{};
        std::array<uint8_t, k_tag_buffer_size> buffer{};
    };

    struct status_entry
    {
        iu_id id{iu_id::sense};
        uint16_t tag{0U};
        uint8_t code{0U}; ///< SCSI status (SENSE) or response code (RESPONSE).
        uint8_t sense_key{0U};
        uint8_t asc{0U};
        uint8_t ascq{0U};
    };

    [[nodiscard]] core::error handle_command(std::span<const uint8_t> bytes) noexcept;
    [[nodiscard]] core::error handle_task_management(std::span<const uint8_t> bytes) noexcept;
    [[nodiscard]] core::error start_data_phase(const command_iu& iu, uint8_t lun,
                                               const scsi_command_plan& planned) noexcept;
    [[nodiscard]] core::error finish_buffered_out(tag_slot& slot) noexcept;
    [[nodiscard]] core::error rearm(tag_slot& slot) noexcept;
    [[nodiscard]] core::result<uint8_t>
    resolve_lun(std::span<const uint8_t, 8U> lun) const noexcept;
    [[nodiscard]] tag_slot* find_slot(uint16_t tag) noexcept;
    [[nodiscard]] const tag_slot* find_slot(uint16_t tag) const noexcept;
    [[nodiscard]] tag_slot* free_slot() noexcept;
    [[nodiscard]] size_t status_free() const noexcept;
    [[nodiscard]] bool push_status(const status_entry& entry) noexcept;
    [[nodiscard]] bool push_response(uint16_t tag, uint8_t code) noexcept;
    void complete(tag_slot& slot, bool success) noexcept;
    void abort(tag_slot& slot) noexcept;
    void release(tag_slot& slot) noexcept;
    void purge_status(uint16_t tag) noexcept;

    std::array<scsi_block_device*, k_max_luns> m_luns{};
    size_t m_lun_count{0U};
    std::array<uint16_t, k_max_luns> m_owner{};
    std::array<tag_slot, k_max_tags> m_slots{};
    std::array<status_entry, k_status_queue_depth> m_status{};
    size_t m_status_head{0U};
    size_t m_status_count{0U};
    size_t m_reserved{0U};
};

} // namespace iris::msc::uasp
