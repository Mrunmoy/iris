// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uasp.cpp
/// @brief UASP Information Unit codecs and 4-pipe tagged command engine (USB-UASP-001).
/// @note ANSI/INCITS 471 (T10 UAS) is paywalled. Per DD-016 every IU wire layout, IU ID, task
///       management function and response code below follows the Linux kernel secondary
///       references `include/linux/usb/uas.h`, `drivers/usb/storage/uas.c` and
///       `drivers/usb/gadget/function/f_tcm.c`; SCSI status values follow
///       `include/scsi/scsi_proto.h`.

#include "iris/class/msc/uasp.hpp"

namespace iris::msc::uasp
{

// ── file-local ───────────────────────────────────────────────

namespace
{

// Common IU header (DD-016: uas.h `struct iu`): [0] IU ID, [1] reserved, [2..3] tag (BE).
constexpr size_t k_iu_header_size = 4U;
constexpr size_t k_offset_iu_id = 0U;
constexpr size_t k_offset_tag = 2U;

// COMMAND IU (uas.h `struct command_iu`).
constexpr size_t k_cmd_offset_prio_attr = 4U;
constexpr size_t k_cmd_offset_len = 6U;
constexpr size_t k_cmd_offset_lun = 8U;
constexpr size_t k_cmd_offset_cdb = 16U;
// f_tcm.c: `cmd_len = (cmd_iu->len & ~0x3) + 16` — bits 1..0 are reserved.
constexpr uint8_t k_cmd_len_mask = 0xFCU;

// SENSE IU (uas.h `struct sense_iu`).
constexpr size_t k_sense_offset_qualifier = 4U;
constexpr size_t k_sense_offset_status = 6U;
constexpr size_t k_sense_offset_length = 14U;

// RESPONSE IU (uas.h `struct response_iu`).
constexpr size_t k_resp_offset_info = 4U;
constexpr size_t k_resp_offset_code = 7U;

// TASK MANAGEMENT IU (uas.h `struct task_mgmt_iu`).
constexpr size_t k_tm_offset_function = 4U;
constexpr size_t k_tm_offset_task_tag = 6U;
constexpr size_t k_tm_offset_lun = 8U;

// Fixed-format sense data, matching scsi_block_device REQUEST SENSE staging.
constexpr uint8_t k_sense_response_code = 0x70U;
constexpr uint8_t k_sense_additional_length = 10U;

// SAM LUN addressing (DD-016: Linux `scsilun_to_int`): byte 0 bits 7..6 select the method.
constexpr uint8_t k_lun_method_peripheral = 0x00U;
constexpr uint8_t k_lun_method_flat = 0x01U;

[[nodiscard]] uint16_t read_be16(const std::span<const uint8_t> bytes, const size_t offset) noexcept
{
    return static_cast<uint16_t>((static_cast<uint32_t>(bytes[offset]) << 8U) |
                                 static_cast<uint32_t>(bytes[offset + 1U]));
}

void put_be16(const std::span<uint8_t> bytes, const size_t offset, const uint16_t value) noexcept
{
    bytes[offset] = static_cast<uint8_t>((value >> 8U) & 0xFFU);
    bytes[offset + 1U] = static_cast<uint8_t>(value & 0xFFU);
}

void fill_zero(const std::span<uint8_t> bytes) noexcept
{
    for (uint8_t& b : bytes)
    {
        b = 0U;
    }
}

[[nodiscard]] bool id_matches(const std::span<const uint8_t> bytes, const iu_id id) noexcept
{
    return bytes[k_offset_iu_id] == static_cast<uint8_t>(id);
}

// Encodes the 4-byte header shared by READ READY / WRITE READY.
[[nodiscard]] core::result<size_t> encode_ready(const std::span<uint8_t> out, const iu_id id,
                                                const uint16_t tag) noexcept
{
    if (out.size() < k_iu_header_size)
    {
        return core::error::invalid_length;
    }
    out[k_offset_iu_id] = static_cast<uint8_t>(id);
    out[1] = 0U;
    put_be16(out, k_offset_tag, tag);
    return k_iu_header_size;
}

[[nodiscard]] core::result<uint16_t> decode_ready(const std::span<const uint8_t> bytes,
                                                  const iu_id id) noexcept
{
    if (bytes.size() < k_iu_header_size)
    {
        return core::error::invalid_length;
    }
    if (!id_matches(bytes, id))
    {
        return core::error::malformed;
    }
    return read_be16(bytes, k_offset_tag);
}

static_assert(uasp_device::k_status_queue_depth >= 2U * uasp_device::k_max_tags + 1U,
              "every active tag needs a ready IU and a reserved SENSE IU");

} // namespace

// ── command_iu ───────────────────────────────────────────────

core::result<size_t> command_iu::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (!tag_valid(tag))
    {
        return core::error::invalid_argument;
    }
    if (add_cdb_len != 0U)
    {
        return core::error::unsupported;
    }
    fill_zero(out.first(k_size));
    out[k_offset_iu_id] = static_cast<uint8_t>(iu_id::command);
    put_be16(out, k_offset_tag, tag);
    out[k_cmd_offset_prio_attr] = prio_attr;
    out[k_cmd_offset_len] = 0U;
    for (size_t i = 0U; i < lun.size(); ++i)
    {
        out[k_cmd_offset_lun + i] = lun[i];
    }
    for (size_t i = 0U; i < cdb.size(); ++i)
    {
        out[k_cmd_offset_cdb + i] = cdb[i];
    }
    return k_size;
}

core::result<command_iu> command_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (!id_matches(bytes, iu_id::command))
    {
        return core::error::malformed;
    }
    command_iu iu{};
    iu.tag = read_be16(bytes, k_offset_tag);
    if (!tag_valid(iu.tag))
    {
        return core::error::malformed;
    }
    iu.prio_attr = bytes[k_cmd_offset_prio_attr];
    iu.add_cdb_len = static_cast<uint8_t>(bytes[k_cmd_offset_len] & k_cmd_len_mask);
    if (iu.add_cdb_len != 0U)
    {
        // Variable-length CDBs beyond 16 bytes are not supported by the SCSI engine.
        return core::error::unsupported;
    }
    iu.cdb_len = static_cast<uint8_t>(k_cdb_size + iu.add_cdb_len);
    for (size_t i = 0U; i < iu.lun.size(); ++i)
    {
        iu.lun[i] = bytes[k_cmd_offset_lun + i];
    }
    for (size_t i = 0U; i < iu.cdb.size(); ++i)
    {
        iu.cdb[i] = bytes[k_cmd_offset_cdb + i];
    }
    return iu;
}

// ── sense_iu ─────────────────────────────────────────────────

core::result<size_t> sense_iu::encode(const std::span<uint8_t> out) const noexcept
{
    if (length > k_sense_data_length)
    {
        return core::error::invalid_argument;
    }
    const size_t total = k_header_size + length;
    if (out.size() < total)
    {
        return core::error::invalid_length;
    }
    fill_zero(out.first(k_header_size));
    out[k_offset_iu_id] = static_cast<uint8_t>(iu_id::sense);
    put_be16(out, k_offset_tag, tag);
    put_be16(out, k_sense_offset_qualifier, status_qualifier);
    out[k_sense_offset_status] = status;
    put_be16(out, k_sense_offset_length, length);
    for (size_t i = 0U; i < length; ++i)
    {
        out[k_header_size + i] = sense_data[i];
    }
    return total;
}

core::result<sense_iu> sense_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_header_size)
    {
        return core::error::invalid_length;
    }
    if (!id_matches(bytes, iu_id::sense))
    {
        return core::error::malformed;
    }
    sense_iu iu{};
    iu.tag = read_be16(bytes, k_offset_tag);
    iu.status_qualifier = read_be16(bytes, k_sense_offset_qualifier);
    iu.status = bytes[k_sense_offset_status];
    iu.length = read_be16(bytes, k_sense_offset_length);
    if (iu.length > k_sense_data_length)
    {
        return core::error::unsupported;
    }
    if (bytes.size() < k_header_size + iu.length)
    {
        return core::error::invalid_length;
    }
    for (size_t i = 0U; i < iu.length; ++i)
    {
        iu.sense_data[i] = bytes[k_header_size + i];
    }
    return iu;
}

// ── response_iu ──────────────────────────────────────────────

core::result<size_t> response_iu::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    out[k_offset_iu_id] = static_cast<uint8_t>(iu_id::response);
    out[1] = 0U;
    put_be16(out, k_offset_tag, tag);
    for (size_t i = 0U; i < add_response_info.size(); ++i)
    {
        out[k_resp_offset_info + i] = add_response_info[i];
    }
    out[k_resp_offset_code] = response_code;
    return k_size;
}

core::result<response_iu> response_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (!id_matches(bytes, iu_id::response))
    {
        return core::error::malformed;
    }
    response_iu iu{};
    iu.tag = read_be16(bytes, k_offset_tag);
    for (size_t i = 0U; i < iu.add_response_info.size(); ++i)
    {
        iu.add_response_info[i] = bytes[k_resp_offset_info + i];
    }
    iu.response_code = bytes[k_resp_offset_code];
    return iu;
}

// ── task_management_iu ───────────────────────────────────────

core::result<size_t> task_management_iu::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (!tag_valid(tag))
    {
        return core::error::invalid_argument;
    }
    fill_zero(out.first(k_size));
    out[k_offset_iu_id] = static_cast<uint8_t>(iu_id::task_mgmt);
    put_be16(out, k_offset_tag, tag);
    out[k_tm_offset_function] = function;
    put_be16(out, k_tm_offset_task_tag, task_tag);
    for (size_t i = 0U; i < lun.size(); ++i)
    {
        out[k_tm_offset_lun + i] = lun[i];
    }
    return k_size;
}

core::result<task_management_iu>
task_management_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_size)
    {
        return core::error::invalid_length;
    }
    if (!id_matches(bytes, iu_id::task_mgmt))
    {
        return core::error::malformed;
    }
    task_management_iu iu{};
    iu.tag = read_be16(bytes, k_offset_tag);
    if (!tag_valid(iu.tag))
    {
        return core::error::malformed;
    }
    iu.function = bytes[k_tm_offset_function];
    iu.task_tag = read_be16(bytes, k_tm_offset_task_tag);
    for (size_t i = 0U; i < iu.lun.size(); ++i)
    {
        iu.lun[i] = bytes[k_tm_offset_lun + i];
    }
    return iu;
}

// ── read_ready_iu / write_ready_iu ───────────────────────────

core::result<size_t> read_ready_iu::encode(const std::span<uint8_t> out) const noexcept
{
    return encode_ready(out, iu_id::read_ready, tag);
}

core::result<read_ready_iu> read_ready_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::result<uint16_t> tag = decode_ready(bytes, iu_id::read_ready);
    if (!tag)
    {
        return tag.err();
    }
    return read_ready_iu{tag.value()};
}

core::result<size_t> write_ready_iu::encode(const std::span<uint8_t> out) const noexcept
{
    return encode_ready(out, iu_id::write_ready, tag);
}

core::result<write_ready_iu> write_ready_iu::decode(const std::span<const uint8_t> bytes) noexcept
{
    const core::result<uint16_t> tag = decode_ready(bytes, iu_id::write_ready);
    if (!tag)
    {
        return tag.err();
    }
    return write_ready_iu{tag.value()};
}

// ── construction ─────────────────────────────────────────────

uasp_device::uasp_device(scsi_block_device& scsi) noexcept
    : m_lun_count(1U)
{
    m_luns[0] = &scsi;
}

uasp_device::uasp_device(const std::span<scsi_block_device* const> luns) noexcept
{
    for (size_t i = 0U; i < luns.size() && i < m_luns.size(); ++i)
    {
        if (luns[i] == nullptr)
        {
            break;
        }
        m_luns[i] = luns[i];
        ++m_lun_count;
    }
}

// ── command pipe ─────────────────────────────────────────────

core::error uasp_device::feed_command_iu(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_iu_header_size)
    {
        return core::error::invalid_length;
    }
    // Every outcome (including rejections) produces at least one Status pipe IU.
    if (status_free() == 0U)
    {
        return core::error::queue_full;
    }
    switch (bytes[k_offset_iu_id])
    {
        case static_cast<uint8_t>(iu_id::command): return handle_command(bytes);
        case static_cast<uint8_t>(iu_id::task_mgmt): return handle_task_management(bytes);
        default: break;
    }
    // f_tcm.c / uas.h: only COMMAND and TASK MANAGEMENT IUs travel on the Command pipe.
    if (!push_response(read_be16(bytes, k_offset_tag), k_rc_invalid_iu))
    {
        return core::error::queue_full;
    }
    return core::error::ok;
}

core::error uasp_device::handle_command(const std::span<const uint8_t> bytes) noexcept
{
    const uint16_t raw_tag = read_be16(bytes, k_offset_tag);
    const core::result<command_iu> decoded = command_iu::decode(bytes);
    if (!decoded)
    {
        return push_response(raw_tag, k_rc_invalid_iu) ? core::error::ok : core::error::queue_full;
    }
    const command_iu& iu = decoded.value();
    if (find_slot(iu.tag) != nullptr)
    {
        return push_response(iu.tag, k_rc_overlapped_tag) ? core::error::ok
                                                          : core::error::queue_full;
    }
    const core::result<uint8_t> lun = resolve_lun(iu.lun);
    if (!lun)
    {
        return push_response(iu.tag, k_rc_incorrect_lun) ? core::error::ok
                                                         : core::error::queue_full;
    }
    scsi_block_device& scsi = *m_luns[lun.value()];
    const std::span<const uint8_t> cdb{iu.cdb};
    const scsi_command_plan planned = scsi.plan(cdb);

    if (planned.direction == scsi_command_plan::data_dir::none)
    {
        const scsi_command_result result = scsi.begin(cdb);
        m_owner[lun.value()] = 0U;
        status_entry entry{};
        entry.id = iu_id::sense;
        entry.tag = iu.tag;
        entry.code = result.success ? k_status_good : k_status_check_condition;
        entry.sense_key = scsi.sense_key();
        entry.asc = scsi.asc();
        entry.ascq = scsi.ascq();
        return push_status(entry) ? core::error::ok : core::error::queue_full;
    }

    if (free_slot() == nullptr)
    {
        status_entry entry{};
        entry.id = iu_id::sense;
        entry.tag = iu.tag;
        entry.code = k_status_task_set_full;
        return push_status(entry) ? core::error::ok : core::error::queue_full;
    }
    // A ready IU now plus a SENSE IU reserved for completion.
    if (status_free() < 2U)
    {
        return core::error::queue_full;
    }
    return start_data_phase(iu, lun.value(), planned);
}

core::error uasp_device::start_data_phase(const command_iu& iu, const uint8_t lun,
                                          const scsi_command_plan& planned) noexcept
{
    tag_slot& slot = *free_slot();
    scsi_block_device& scsi = *m_luns[lun];
    slot.tag = iu.tag;
    slot.lun = lun;
    slot.cdb = iu.cdb;
    slot.length = planned.device_length;
    slot.offset = 0U;
    slot.state =
        planned.direction == scsi_command_plan::data_dir::in ? phase::data_in : phase::data_out;
    ++m_reserved;
    const std::span<const uint8_t> cdb{slot.cdb};

    if (slot.state == phase::data_in)
    {
        const scsi_command_result started = scsi.begin(cdb);
        if (!started.success)
        {
            complete(slot, false);
            return core::error::ok;
        }
        slot.block = scsi.streaming_blocks();
        if (slot.block)
        {
            m_owner[lun] = slot.tag;
        }
        else
        {
            // Non-block responses are captured now so other tags on this LUN can reuse the
            // engine's single staging buffer while this tag waits for the host.
            m_owner[lun] = 0U;
            const core::error err =
                slot.length <= slot.buffer.size()
                    ? scsi.read_chunk(0U, std::span<uint8_t>{slot.buffer}.first(slot.length))
                    : core::error::overflow;
            if (err != core::error::ok)
            {
                complete(slot, false);
                return core::error::ok;
            }
        }
    }
    else
    {
        // Block WRITEs stream straight to the store; parameter lists (UNMAP) are staged in the
        // tag buffer and executed atomically once complete (finish_buffered_out).
        const scsi_command_result started = scsi.begin(cdb);
        slot.block = scsi.streaming_blocks();
        if (!started.success || (!slot.block && slot.length > slot.buffer.size()))
        {
            complete(slot, false);
            return core::error::ok;
        }
        m_owner[lun] = slot.block ? slot.tag : 0U;
    }

    status_entry ready{};
    ready.id = slot.state == phase::data_in ? iu_id::read_ready : iu_id::write_ready;
    ready.tag = slot.tag;
    return push_status(ready) ? core::error::ok : core::error::queue_full;
}

core::error uasp_device::handle_task_management(const std::span<const uint8_t> bytes) noexcept
{
    const uint16_t raw_tag = read_be16(bytes, k_offset_tag);
    const core::result<task_management_iu> decoded = task_management_iu::decode(bytes);
    if (!decoded)
    {
        return push_response(raw_tag, k_rc_invalid_iu) ? core::error::ok : core::error::queue_full;
    }
    const task_management_iu& iu = decoded.value();
    if (find_slot(iu.tag) != nullptr)
    {
        return push_response(iu.tag, k_rc_overlapped_tag) ? core::error::ok
                                                          : core::error::queue_full;
    }
    const core::result<uint8_t> lun = resolve_lun(iu.lun);
    if (!lun && iu.function != k_tmf_i_t_nexus_reset)
    {
        return push_response(iu.tag, k_rc_incorrect_lun) ? core::error::ok
                                                         : core::error::queue_full;
    }
    const uint8_t target = lun.value_or(static_cast<uint8_t>(0U));

    uint8_t code = k_rc_tmf_complete;
    switch (iu.function)
    {
        case k_tmf_abort_task:
        {
            // SAM: aborting a task that is not in the task set still completes the function.
            tag_slot* slot = find_slot(iu.task_tag);
            if (slot != nullptr && slot->lun == target)
            {
                abort(*slot);
            }
            break;
        }
        case k_tmf_abort_task_set:
        case k_tmf_clear_task_set:
        case k_tmf_logical_unit_reset:
            for (tag_slot& slot : m_slots)
            {
                if (slot.state != phase::idle && slot.lun == target)
                {
                    abort(slot);
                }
            }
            break;
        case k_tmf_i_t_nexus_reset:
            for (tag_slot& slot : m_slots)
            {
                if (slot.state != phase::idle)
                {
                    abort(slot);
                }
            }
            break;
        case k_tmf_query_task:
        {
            const tag_slot* slot = find_slot(iu.task_tag);
            code =
                (slot != nullptr && slot->lun == target) ? k_rc_tmf_succeeded : k_rc_tmf_complete;
            break;
        }
        case k_tmf_query_task_set:
            for (const tag_slot& slot : m_slots)
            {
                if (slot.state != phase::idle && slot.lun == target)
                {
                    code = k_rc_tmf_succeeded;
                }
            }
            break;
        default: code = k_rc_tmf_not_supported; break;
    }
    return push_response(iu.tag, code) ? core::error::ok : core::error::queue_full;
}

// ── status pipe ──────────────────────────────────────────────

core::result<size_t> uasp_device::pull_status_iu(const std::span<uint8_t> out) noexcept
{
    if (m_status_count == 0U)
    {
        return core::error::would_block;
    }
    const status_entry& entry = m_status[m_status_head];
    core::result<size_t> written{core::error::invalid_length};
    switch (entry.id)
    {
        case iu_id::read_ready: written = read_ready_iu{entry.tag}.encode(out); break;
        case iu_id::write_ready: written = write_ready_iu{entry.tag}.encode(out); break;
        case iu_id::response:
        {
            response_iu iu{};
            iu.tag = entry.tag;
            iu.response_code = entry.code;
            written = iu.encode(out);
            break;
        }
        default:
        {
            sense_iu iu{};
            iu.tag = entry.tag;
            iu.status = entry.code;
            if (entry.code == k_status_check_condition)
            {
                // Autosense: the same fixed-format data REQUEST SENSE would return.
                iu.length = k_sense_data_length;
                iu.sense_data[0] = k_sense_response_code;
                iu.sense_data[2] = entry.sense_key;
                iu.sense_data[7] = k_sense_additional_length;
                iu.sense_data[12] = entry.asc;
                iu.sense_data[13] = entry.ascq;
            }
            written = iu.encode(out);
            break;
        }
    }
    if (written)
    {
        m_status_head = (m_status_head + 1U) % m_status.size();
        --m_status_count;
    }
    return written;
}

// ── data pipes ───────────────────────────────────────────────

core::result<size_t> uasp_device::pull_data_in(const uint16_t tag,
                                               const std::span<uint8_t> out) noexcept
{
    tag_slot* found = find_slot(tag);
    if (found == nullptr)
    {
        return core::error::not_found;
    }
    tag_slot& slot = *found;
    if (slot.state != phase::data_in)
    {
        return core::error::invalid_state;
    }
    const uint32_t remaining = slot.length - slot.offset;
    uint32_t count = out.size() < remaining ? static_cast<uint32_t>(out.size()) : remaining;
    if (!slot.block)
    {
        if (count == 0U)
        {
            return core::error::invalid_length;
        }
        for (uint32_t i = 0U; i < count; ++i)
        {
            out[i] = slot.buffer[slot.offset + i];
        }
        slot.offset += count;
        if (slot.offset == slot.length)
        {
            complete(slot, true);
        }
        return size_t{count};
    }

    const core::error armed = rearm(slot);
    if (armed != core::error::ok)
    {
        return armed;
    }
    scsi_block_device& scsi = *m_luns[slot.lun];
    count -= count % scsi.transfer_granularity();
    if (count == 0U)
    {
        return core::error::invalid_length;
    }
    const core::error err = scsi.read_chunk(slot.offset, out.first(count));
    if (err != core::error::ok)
    {
        complete(slot, false);
        return err;
    }
    slot.offset += count;
    if (slot.offset == slot.length)
    {
        complete(slot, true);
    }
    return size_t{count};
}

core::error uasp_device::feed_data_out(const uint16_t tag,
                                       const std::span<const uint8_t> data) noexcept
{
    tag_slot* found = find_slot(tag);
    if (found == nullptr)
    {
        return core::error::not_found;
    }
    tag_slot& slot = *found;
    if (slot.state != phase::data_out)
    {
        return core::error::invalid_state;
    }
    const uint32_t remaining = slot.length - slot.offset;
    if (data.size() > remaining)
    {
        return core::error::overflow;
    }
    if (data.empty())
    {
        return core::error::invalid_length;
    }
    const uint32_t count = static_cast<uint32_t>(data.size());
    if (!slot.block)
    {
        for (uint32_t i = 0U; i < count; ++i)
        {
            slot.buffer[slot.offset + i] = data[i];
        }
        slot.offset += count;
        return slot.offset == slot.length ? finish_buffered_out(slot) : core::error::ok;
    }

    const core::error armed = rearm(slot);
    if (armed != core::error::ok)
    {
        return armed;
    }
    scsi_block_device& scsi = *m_luns[slot.lun];
    if ((count % scsi.transfer_granularity()) != 0U)
    {
        return core::error::invalid_length;
    }
    const core::error err = scsi.write_chunk(slot.offset, data);
    if (err != core::error::ok)
    {
        complete(slot, false);
        return err;
    }
    slot.offset += count;
    if (slot.offset == slot.length)
    {
        complete(slot, true);
    }
    return core::error::ok;
}

core::error uasp_device::finish_buffered_out(tag_slot& slot) noexcept
{
    // Re-begin so the parameter list is executed against this tag's CDB even if other tags
    // used the LUN while the list was arriving.
    scsi_block_device& scsi = *m_luns[slot.lun];
    m_owner[slot.lun] = 0U;
    const std::span<const uint8_t> cdb{slot.cdb};
    const scsi_command_result started = scsi.begin(cdb);
    if (!started.success)
    {
        complete(slot, false);
        return core::error::io_error;
    }
    const core::error err =
        scsi.write_chunk(0U, std::span<const uint8_t>{slot.buffer}.first(slot.length));
    complete(slot, err == core::error::ok);
    return err;
}

core::error uasp_device::rearm(tag_slot& slot) noexcept
{
    if (m_owner[slot.lun] == slot.tag)
    {
        return core::error::ok;
    }
    // Another tag (or a Dn command) used this LUN since this tag last streamed. Block
    // READ/WRITE begin() only validates and records the LBA, so re-arming is idempotent;
    // the data offset is tracked here.
    scsi_block_device& scsi = *m_luns[slot.lun];
    const std::span<const uint8_t> cdb{slot.cdb};
    const scsi_command_result started = scsi.begin(cdb);
    if (!started.success || !scsi.streaming_blocks())
    {
        complete(slot, false);
        return core::error::io_error;
    }
    m_owner[slot.lun] = slot.tag;
    return core::error::ok;
}

// ── lifecycle ────────────────────────────────────────────────

void uasp_device::on_bus_reset() noexcept
{
    for (tag_slot& slot : m_slots)
    {
        slot.state = phase::idle;
        slot.tag = 0U;
    }
    m_owner.fill(0U);
    m_status_head = 0U;
    m_status_count = 0U;
    m_reserved = 0U;
}

// ── observers ────────────────────────────────────────────────

size_t uasp_device::active_tags() const noexcept
{
    size_t count = 0U;
    for (const tag_slot& slot : m_slots)
    {
        if (slot.state != phase::idle)
        {
            ++count;
        }
    }
    return count;
}

bool uasp_device::tag_active(const uint16_t tag) const noexcept
{
    return find_slot(tag) != nullptr;
}

// ── helpers ──────────────────────────────────────────────────

core::result<uint8_t>
uasp_device::resolve_lun(const std::span<const uint8_t, 8U> lun) const noexcept
{
    // Single-level LUN only: bytes 2..7 must be zero (second..fourth level addressing).
    for (size_t i = 2U; i < lun.size(); ++i)
    {
        if (lun[i] != 0U)
        {
            return core::error::not_found;
        }
    }
    const uint8_t method = static_cast<uint8_t>(lun[0] >> 6U);
    uint32_t index = 0U;
    if (method == k_lun_method_peripheral && lun[0] == 0U)
    {
        index = lun[1];
    }
    else if (method == k_lun_method_flat)
    {
        index = (static_cast<uint32_t>(lun[0] & 0x3FU) << 8U) | static_cast<uint32_t>(lun[1]);
    }
    else
    {
        return core::error::not_found;
    }
    if (index >= m_lun_count)
    {
        return core::error::not_found;
    }
    return static_cast<uint8_t>(index);
}

uasp_device::tag_slot* uasp_device::find_slot(const uint16_t tag) noexcept
{
    for (tag_slot& slot : m_slots)
    {
        if (slot.state != phase::idle && slot.tag == tag)
        {
            return &slot;
        }
    }
    return nullptr;
}

const uasp_device::tag_slot* uasp_device::find_slot(const uint16_t tag) const noexcept
{
    for (const tag_slot& slot : m_slots)
    {
        if (slot.state != phase::idle && slot.tag == tag)
        {
            return &slot;
        }
    }
    return nullptr;
}

uasp_device::tag_slot* uasp_device::free_slot() noexcept
{
    for (tag_slot& slot : m_slots)
    {
        if (slot.state == phase::idle)
        {
            return &slot;
        }
    }
    return nullptr;
}

size_t uasp_device::status_free() const noexcept
{
    return m_status.size() - m_status_count - m_reserved;
}

bool uasp_device::push_status(const status_entry& entry) noexcept
{
    if (m_status_count >= m_status.size())
    {
        return false;
    }
    m_status[(m_status_head + m_status_count) % m_status.size()] = entry;
    ++m_status_count;
    return true;
}

bool uasp_device::push_response(const uint16_t tag, const uint8_t code) noexcept
{
    status_entry entry{};
    entry.id = iu_id::response;
    entry.tag = tag;
    entry.code = code;
    return push_status(entry);
}

void uasp_device::complete(tag_slot& slot, const bool success) noexcept
{
    const scsi_block_device& scsi = *m_luns[slot.lun];
    status_entry entry{};
    entry.id = iu_id::sense;
    entry.tag = slot.tag;
    entry.code = success ? k_status_good : k_status_check_condition;
    entry.sense_key = scsi.sense_key();
    entry.asc = scsi.asc();
    entry.ascq = scsi.ascq();
    // Releasing first returns the reserved entry; the reservation guarantees room, so the
    // final SENSE IU is never dropped.
    release(slot);
    m_status[(m_status_head + m_status_count) % m_status.size()] = entry;
    ++m_status_count;
}

void uasp_device::abort(tag_slot& slot) noexcept
{
    // SAM: an aborted task returns no status; its pending ready IU is withdrawn too.
    purge_status(slot.tag);
    release(slot);
}

void uasp_device::release(tag_slot& slot) noexcept
{
    if (m_owner[slot.lun] == slot.tag)
    {
        m_owner[slot.lun] = 0U;
    }
    slot.state = phase::idle;
    slot.tag = 0U;
    if (m_reserved > 0U)
    {
        --m_reserved;
    }
}

void uasp_device::purge_status(const uint16_t tag) noexcept
{
    // Drop READ READY / WRITE READY IUs that would invite a data phase for a released tag;
    // SENSE and RESPONSE IUs already describe finished work and stay queued.
    size_t kept = 0U;
    const size_t count = m_status_count;
    for (size_t i = 0U; i < count; ++i)
    {
        const status_entry entry = m_status[(m_status_head + i) % m_status.size()];
        const bool ready = entry.id == iu_id::read_ready || entry.id == iu_id::write_ready;
        if (ready && entry.tag == tag)
        {
            continue;
        }
        m_status[(m_status_head + kept) % m_status.size()] = entry;
        ++kept;
    }
    m_status_count = kept;
}

} // namespace iris::msc::uasp
