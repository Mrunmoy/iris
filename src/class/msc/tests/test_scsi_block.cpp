// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_scsi_block.cpp
/// @brief SCSI block engine tests (USB-SCSI-001).
/// @note Specs: USB-MSC-BOOT-1.0 §3–§4, USB-MSC-UFI-1.0 §4.5/§4.10, T10-SCSI-OPCODES,
///       T10-SCSI-ASC. SPC/SBC extras (VPD, Caching page, LBA64, UNMAP) are checked against the
///       DD-016 secondary references (`include/scsi/scsi_proto.h`, `f_mass_storage.c`,
///       `f_tcm.c` / target core) because ANSI/INCITS SPC and SBC are paywalled.

#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "msc_test_support.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <string_view>
#include <utility>
#include <vector>

using iris::core::error;
using iris::msc::scsi_block_device;
using iris::msc::scsi_command_plan;
using iris::msc::scsi_command_result;
using iris::msc::test::be32;
using iris::msc::test::be64;
using iris::msc::test::cdb10;
using iris::msc::test::cdb16;
using iris::msc::test::cdb6;
using iris::msc::test::ram_store;
using iris::msc::test::sparse_store;
using iris::msc::test::unmap_list;
namespace msc = iris::msc;

using data_dir = scsi_command_plan::data_dir;

class scsi_block_test : public ::testing::Test
{
protected:
    void expect_sense(const uint8_t key, const uint8_t asc, const uint8_t ascq = 0U) const
    {
        EXPECT_EQ(scsi.sense_key(), key);
        EXPECT_EQ(scsi.asc(), asc);
        EXPECT_EQ(scsi.ascq(), ascq);
    }

    void raise_invalid_opcode()
    {
        const std::array<uint8_t, 6U> bad{0xFFU, 0U, 0U, 0U, 0U, 0U};
        const scsi_command_result result = scsi.execute(bad, {});
        ASSERT_FALSE(result.success);
    }

    ram_store store{};
    scsi_block_device scsi{store};
};

// ── planning ─────────────────────────────────────────────────

TEST_F(scsi_block_test, plan_reports_direction_and_exact_length)
{
    struct row
    {
        std::vector<uint8_t> cdb;
        data_dir dir;
        uint32_t length;
    };
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    const std::array<uint8_t, 6U> inq36 = cdb6(msc::k_scsi_inquiry, 36U);
    const std::array<uint8_t, 6U> inq255 = cdb6(msc::k_scsi_inquiry, 255U);
    const std::array<uint8_t, 6U> inq5 = cdb6(msc::k_scsi_inquiry, 5U);
    const std::array<uint8_t, 6U> inq0 = cdb6(msc::k_scsi_inquiry, 0U);
    const std::array<uint8_t, 6U> sense18 = cdb6(msc::k_scsi_request_sense, 18U);
    const std::array<uint8_t, 6U> sense252 = cdb6(msc::k_scsi_request_sense, 252U);
    const std::array<uint8_t, 6U> ms6 = cdb6(msc::k_scsi_mode_sense_6, 192U, 0x3FU);
    const std::array<uint8_t, 10U> ms10 = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x200U, 0x3FU);
    const std::array<uint8_t, 10U> rfc = cdb10(msc::k_scsi_read_format_capacities, 0U, 0xFCU);
    const std::array<uint8_t, 10U> rc = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 4U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 8U, 8U);
    const std::array<uint8_t, 10U> rd0 = cdb10(msc::k_scsi_read_10, 0U, 0U);
    const std::array<uint8_t, 10U> sync = cdb10(msc::k_scsi_synchronize_cache_10, 0U, 0U);
    const std::array<uint8_t, 6U> prevent = cdb6(msc::k_scsi_prevent_allow, 1U);
    const std::array<uint8_t, 6U> start = cdb6(msc::k_scsi_start_stop_unit, 1U);

    const std::array<row, 17U> rows{{
        {{tur.begin(), tur.end()}, data_dir::none, 0U},
        {{inq36.begin(), inq36.end()}, data_dir::in, 36U},
        {{inq255.begin(), inq255.end()}, data_dir::in, 36U},
        {{inq5.begin(), inq5.end()}, data_dir::in, 5U},
        {{inq0.begin(), inq0.end()}, data_dir::none, 0U},
        {{sense18.begin(), sense18.end()}, data_dir::in, 18U},
        {{sense252.begin(), sense252.end()}, data_dir::in, 18U},
        {{ms6.begin(), ms6.end()}, data_dir::in, 56U},   // 4 + 32 (05h) + 20 (08h).
        {{ms10.begin(), ms10.end()}, data_dir::in, 40U}, // Boot §4.1.1: 8 + 32 (05h).
        {{rfc.begin(), rfc.end()}, data_dir::in, 12U},
        {{rc.begin(), rc.end()}, data_dir::in, 8U},
        {{rd.begin(), rd.end()}, data_dir::in, 2048U},
        {{wr.begin(), wr.end()}, data_dir::out, 4096U},
        {{rd0.begin(), rd0.end()}, data_dir::none, 0U},
        {{sync.begin(), sync.end()}, data_dir::none, 0U},
        {{prevent.begin(), prevent.end()}, data_dir::none, 0U},
        {{start.begin(), start.end()}, data_dir::none, 0U},
    }};
    for (const row& r : rows)
    {
        const scsi_command_plan planned = scsi.plan(r.cdb);
        EXPECT_TRUE(planned.valid_cdb) << "opcode " << static_cast<int>(r.cdb[0]);
        EXPECT_EQ(planned.direction, r.dir) << "opcode " << static_cast<int>(r.cdb[0]);
        EXPECT_EQ(planned.device_length, r.length) << "opcode " << static_cast<int>(r.cdb[0]);
    }
}

TEST_F(scsi_block_test, plan_is_side_effect_free)
{
    raise_invalid_opcode();
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    const std::array<uint8_t, 10U> sync = cdb10(msc::k_scsi_synchronize_cache_10, 0U, 0U);
    const std::array<uint8_t, 6U> prevent = cdb6(msc::k_scsi_prevent_allow, 1U);
    const std::array<uint8_t, 6U> sense = cdb6(msc::k_scsi_request_sense, 18U);
    for (int i = 0; i < 3; ++i)
    {
        EXPECT_EQ(scsi.plan(wr).direction, data_dir::out);
        EXPECT_EQ(scsi.plan(sync).direction, data_dir::none);
        EXPECT_EQ(scsi.plan(prevent).direction, data_dir::none);
        EXPECT_EQ(scsi.plan(sense).direction, data_dir::in);
    }
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_command);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.flush_calls, 0);
    EXPECT_EQ(store.prevent_calls, 0);
    EXPECT_FALSE(scsi.prevent_removal());
}

TEST_F(scsi_block_test, plan_rejects_short_cdb_and_unknown_opcode)
{
    const std::array<uint8_t, 6U> short_read{msc::k_scsi_read_10, 0U, 0U, 0U, 0U, 1U};
    scsi_command_plan planned = scsi.plan(short_read);
    EXPECT_FALSE(planned.valid_cdb);
    EXPECT_EQ(planned.direction, data_dir::none);
    EXPECT_EQ(planned.device_length, 0U);

    const std::array<uint8_t, 5U> short_inquiry{msc::k_scsi_inquiry, 0U, 0U, 0U, 36U};
    EXPECT_FALSE(scsi.plan(short_inquiry).valid_cdb);

    const std::array<uint8_t, 6U> unknown{0xC7U, 0U, 0U, 0U, 0U, 0U};
    EXPECT_FALSE(scsi.plan(unknown).valid_cdb);
    EXPECT_FALSE(scsi.plan({}).valid_cdb);

    std::array<uint8_t, 512U> buf{};
    EXPECT_FALSE(scsi.execute(short_read, buf).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);
    EXPECT_FALSE(scsi.execute(unknown, buf).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_command);
}

TEST_F(scsi_block_test, padded_twelve_byte_cdb_accepted)
{
    // USB-MSC-BOOT-1.0 Table 1: CDBs carry PAD up to byte 11.
    std::array<uint8_t, 12U> padded{};
    padded[0] = msc::k_scsi_inquiry;
    padded[4] = 36U;
    const scsi_command_plan planned = scsi.plan(padded);
    EXPECT_TRUE(planned.valid_cdb);
    EXPECT_EQ(planned.device_length, 36U);
}

// ── INQUIRY ──────────────────────────────────────────────────

TEST_F(scsi_block_test, inquiry_product_id_is_sixteen_ascii_chars)
{
    std::array<uint8_t, 36U> data{};
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_inquiry, 36U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_TRUE(result.data_in);
    EXPECT_EQ(result.data_length, 36U);
    EXPECT_EQ(data[0], 0x00U); // PDT direct access.
    EXPECT_EQ(data[4], 31U);   // Additional length.
    const std::array<uint8_t, 16U> product{'V', 'I', 'R', 'T', 'U', 'A', 'L', ' ',
                                           'D', 'I', 'S', 'K', ' ', ' ', ' ', ' '};
    for (size_t i = 0U; i < product.size(); ++i)
    {
        EXPECT_EQ(data[16U + i], product[i]) << "byte " << (16U + i);
    }
    EXPECT_EQ(data[31], static_cast<uint8_t>(' ')); // No NUL terminator on the wire.
    for (size_t i = 8U; i < 36U; ++i)
    {
        // USB-MSC-BOOT-1.0 §3.1: ASCII graphic codes 20h..7Eh.
        EXPECT_GE(data[i], 0x20U) << "byte " << i;
        EXPECT_LE(data[i], 0x7EU) << "byte " << i;
    }
}

TEST_F(scsi_block_test, inquiry_honours_allocation_length)
{
    std::array<uint8_t, 64U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_inquiry, 8U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 8U);
    EXPECT_EQ(data[8], 0xEEU); // Untouched beyond the allocation length.
}

TEST_F(scsi_block_test, inquiry_page_code_without_evpd_rejected)
{
    // SPC (DD-016, target_core_spc.c): PAGE CODE must be zero when EVPD is zero.
    std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_inquiry, 36U);
    cdb[2] = msc::k_vpd_unit_serial;
    EXPECT_FALSE(scsi.plan(cdb).valid_cdb);
    std::array<uint8_t, 36U> data{};
    EXPECT_FALSE(scsi.execute(cdb, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);
}

// ── REQUEST SENSE ────────────────────────────────────────────

TEST_F(scsi_block_test, short_request_sense_returns_prefix_and_preserves_sense)
{
    raise_invalid_opcode();
    std::array<uint8_t, 18U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 6U> short_cdb = cdb6(msc::k_scsi_request_sense, 3U);
    const scsi_command_result short_result = scsi.execute(short_cdb, data);
    ASSERT_TRUE(short_result.success);
    EXPECT_EQ(short_result.data_length, 3U);
    EXPECT_EQ(data[0], 0x70U);
    EXPECT_EQ(data[2], msc::k_sense_key_illegal_request);
    EXPECT_EQ(data[3], 0xEEU);
    // Not overwritten with INVALID FIELD IN CDB, and not consumed by a truncated read.
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_command);

    data.fill(0xEEU);
    const std::array<uint8_t, 6U> full_cdb = cdb6(msc::k_scsi_request_sense, 18U);
    const scsi_command_result full = scsi.execute(full_cdb, data);
    ASSERT_TRUE(full.success);
    EXPECT_EQ(full.data_length, 18U);
    EXPECT_EQ(data[0], 0x70U);
    EXPECT_EQ(data[2], msc::k_sense_key_illegal_request);
    EXPECT_EQ(data[7], 10U); // Additional Sense Length.
    EXPECT_EQ(data[12], msc::k_asc_invalid_command);
    EXPECT_EQ(data[13], 0U);
    expect_sense(msc::k_sense_key_no_sense, msc::k_asc_no_additional);
}

TEST_F(scsi_block_test, truncated_request_sense_keeps_additional_length_field)
{
    raise_invalid_opcode();
    std::array<uint8_t, 18U> data{};
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_request_sense, 8U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 8U);
    EXPECT_EQ(data[7], 10U); // Not adjusted for truncation (Boot §3.3).
}

// ── MODE SENSE ───────────────────────────────────────────────

TEST_F(scsi_block_test, mode_sense_10_header_and_flexible_disk_page)
{
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x28U, 0x05U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 40U);
    // Boot §4.1.1: byte 0 = 00h, byte 1 = 26h.
    EXPECT_EQ(data[0], 0x00U);
    EXPECT_EQ(data[1], 0x26U);
    EXPECT_EQ(data[3] & 0x80U, 0U); // Write enabled.
    EXPECT_EQ(data[6], 0U);         // Block descriptor length.
    EXPECT_EQ(data[7], 0U);
    EXPECT_EQ(data[8], msc::k_mode_page_flexible_disk);
    EXPECT_EQ(data[9], 0x1EU);
    EXPECT_EQ(data[8 + 6], 0x02U); // 512 bytes per sector.
    EXPECT_EQ(data[8 + 7], 0x00U);
    EXPECT_NE(data[8 + 4], 0U); // Heads.
    EXPECT_NE(data[8 + 5], 0U); // Sectors per track.
}

TEST_F(scsi_block_test, mode_sense_10_write_protect_bit)
{
    store.write_protected = true;
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x28U, 0x05U);
    ASSERT_TRUE(scsi.execute(cdb, data).success);
    EXPECT_EQ(data[3], 0x80U);
}

TEST_F(scsi_block_test, mode_sense_10_honours_allocation_length)
{
    std::array<uint8_t, 64U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 8U, 0x3FU);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 8U);
    EXPECT_EQ(data[1], 0x26U); // Mode Data Length still reports the full page.
    EXPECT_EQ(data[8], 0xEEU);
}

TEST_F(scsi_block_test, mode_sense_unsupported_page_and_saved_values)
{
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 10U> control = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x40U, 0x0AU);
    EXPECT_FALSE(scsi.plan(control).valid_cdb);
    EXPECT_FALSE(scsi.execute(control, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);

    const std::array<uint8_t, 10U> saved = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x40U, 0xFFU);
    EXPECT_FALSE(scsi.execute(saved, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_saving_not_supported);
}

TEST_F(scsi_block_test, mode_sense_changeable_values_are_zero)
{
    std::array<uint8_t, 64U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 0x28U, 0x45U);
    ASSERT_TRUE(scsi.execute(cdb, data).success);
    EXPECT_EQ(data[8], msc::k_mode_page_flexible_disk);
    for (size_t i = 10U; i < 40U; ++i)
    {
        EXPECT_EQ(data[i], 0U) << "byte " << i;
    }
}

TEST_F(scsi_block_test, mode_sense_6_write_protect_and_allocation)
{
    store.write_protected = true;
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_mode_sense_6, 4U, 0x3FU);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 4U);
    EXPECT_EQ(data[0], 55U); // 4 + 32 + 20 - 1.
    EXPECT_EQ(data[2], 0x80U);
}

// ── capacity ─────────────────────────────────────────────────

TEST_F(scsi_block_test, read_capacity_10)
{
    std::array<uint8_t, 8U> capacity{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    const scsi_command_result result = scsi.execute(cdb, capacity);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(capacity[3], 15U); // Last LBA.
    EXPECT_EQ(capacity[6], 0x02U);
    EXPECT_EQ(capacity[7], 0x00U);
}

TEST_F(scsi_block_test, read_capacity_rejects_empty_geometry)
{
    ram_store empty{0U, 512U};
    scsi_block_device engine{empty};
    std::array<uint8_t, 8U> capacity{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    EXPECT_FALSE(engine.execute(cdb, capacity).success);
    EXPECT_EQ(engine.sense_key(), msc::k_sense_key_not_ready);
    EXPECT_EQ(engine.asc(), msc::k_asc_medium_not_present);

    ram_store zero_block{16U, 0U, false};
    scsi_block_device engine2{zero_block};
    EXPECT_FALSE(engine2.execute(cdb, capacity).success);
    EXPECT_EQ(engine2.sense_key(), msc::k_sense_key_not_ready);
}

TEST_F(scsi_block_test, read_format_capacities_formatted_and_truncated)
{
    std::array<uint8_t, 12U> data{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_read_format_capacities, 0U, 0xFCU);
    ASSERT_TRUE(scsi.execute(cdb, data).success);
    EXPECT_EQ(data[3], 8U);
    EXPECT_EQ(data[7], 16U);
    EXPECT_EQ(data[8], 0x02U); // Formatted media.
    EXPECT_EQ(data[10], 0x02U);

    std::array<uint8_t, 12U> partial{};
    partial.fill(0xEEU);
    const std::array<uint8_t, 10U> short_cdb = cdb10(msc::k_scsi_read_format_capacities, 0U, 4U);
    const scsi_command_result result = scsi.execute(short_cdb, partial);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 4U);
    EXPECT_EQ(partial[3], 8U); // Capacity List Length not adjusted (UFI §4.10).
    EXPECT_EQ(partial[4], 0xEEU);
}

// ── missing medium ───────────────────────────────────────────

TEST_F(scsi_block_test, missing_medium)
{
    store.present = false;
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    EXPECT_FALSE(scsi.execute(tur, {}).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);

    std::array<uint8_t, 512U> data{};
    const std::array<uint8_t, 10U> rc = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    EXPECT_FALSE(scsi.execute(rc, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);

    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 1U);
    EXPECT_EQ(scsi.plan(rd).direction, data_dir::none);
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);
    EXPECT_EQ(store.read_calls, 0);

    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    EXPECT_FALSE(scsi.execute(wr, data).success);
    EXPECT_EQ(store.write_calls, 0);

    // READ FORMAT CAPACITIES reports No Cartridge with the maximum capacity (UFI Table 33).
    const std::array<uint8_t, 10U> rfc = cdb10(msc::k_scsi_read_format_capacities, 0U, 12U);
    ASSERT_TRUE(scsi.execute(rfc, data).success);
    EXPECT_EQ(data[8], 0x03U);

    // INQUIRY works without a medium (Boot §3.1).
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    EXPECT_TRUE(scsi.execute(inq, data).success);
}

// ── READ(10) / WRITE(10) ─────────────────────────────────────

TEST_F(scsi_block_test, read_write_round_trip)
{
    std::array<uint8_t, 512U> pattern{};
    pattern.fill(0xA5U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 1U, 1U);
    ASSERT_TRUE(scsi.execute(wr, pattern).success);

    std::array<uint8_t, 512U> readback{};
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 1U, 1U);
    ASSERT_TRUE(scsi.execute(rd, readback).success);
    EXPECT_EQ(readback, pattern);
}

TEST_F(scsi_block_test, streamed_multi_block_read_in_chunks)
{
    for (size_t i = 0U; i < store.data.size(); ++i)
    {
        store.data[i] = static_cast<uint8_t>(i * 7U);
    }
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 2U, 4U);
    const scsi_command_result started = scsi.begin(rd);
    ASSERT_TRUE(started.success);
    EXPECT_EQ(started.data_length, 2048U);
    EXPECT_EQ(scsi.transfer_granularity(), 512U);
    std::vector<uint8_t> got(2048U);
    const std::span<uint8_t> all{got};
    ASSERT_EQ(scsi.read_chunk(0U, all.subspan(0U, 1024U)), error::ok);
    ASSERT_EQ(scsi.read_chunk(1024U, all.subspan(1024U, 1024U)), error::ok);
    for (size_t i = 0U; i < got.size(); ++i)
    {
        ASSERT_EQ(got[i], store.data[1024U + i]) << "byte " << i;
    }
    EXPECT_EQ(scsi.read_chunk(100U, all.subspan(0U, 512U)), error::invalid_argument);
    EXPECT_EQ(scsi.read_chunk(0U, all.subspan(0U, 100U)), error::invalid_argument);
    EXPECT_EQ(scsi.read_chunk(2048U, all.subspan(0U, 512U)), error::invalid_argument);
    EXPECT_EQ(scsi.write_chunk(0U, all.subspan(0U, 512U)), error::invalid_state);
}

TEST_F(scsi_block_test, lba_out_of_range)
{
    std::array<uint8_t, 1024U> data{};
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 15U, 2U);
    EXPECT_FALSE(scsi.plan(rd).valid_cdb);
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);
    EXPECT_EQ(store.read_calls, 0);
}

TEST_F(scsi_block_test, transfer_length_overflow_rejected)
{
    // 4097 × 1 MiB exceeds a 32-bit dCBWDataTransferLength.
    ram_store huge{65536U, 1U << 20U, false};
    scsi_block_device engine{huge};
    const std::array<uint8_t, 10U> overflow = cdb10(msc::k_scsi_read_10, 0U, 4097U);
    const scsi_command_plan planned = engine.plan(overflow);
    EXPECT_FALSE(planned.valid_cdb);
    EXPECT_EQ(planned.direction, data_dir::none);
    EXPECT_FALSE(engine.begin(overflow).success);
    EXPECT_EQ(engine.sense_key(), msc::k_sense_key_illegal_request);
    EXPECT_EQ(engine.asc(), msc::k_asc_invalid_field);
    EXPECT_EQ(huge.read_calls, 0);

    const std::array<uint8_t, 10U> fits = cdb10(msc::k_scsi_write_10, 0U, 4095U);
    const scsi_command_plan ok_plan = engine.plan(fits);
    EXPECT_TRUE(ok_plan.valid_cdb);
    EXPECT_EQ(ok_plan.device_length, 4095U * (1U << 20U));
}

TEST_F(scsi_block_test, write_protect_reports_data_protect)
{
    store.write_protected = true;
    std::array<uint8_t, 512U> data{};
    data.fill(0x11U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    EXPECT_EQ(scsi.plan(wr).direction, data_dir::none);
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_data_protect, msc::k_asc_write_protected);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.data[0], 0U);

    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 1U);
    EXPECT_TRUE(scsi.execute(rd, data).success);
}

TEST_F(scsi_block_test, backend_error_mapping)
{
    std::array<uint8_t, 512U> data{};
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 1U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);

    store.read_error = error::io_error;
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_medium_error, msc::k_asc_unrecovered_read);

    store.read_error = error::disconnected;
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);

    store.read_error = error::not_found;
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);

    store.write_error = error::io_error;
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_medium_error, msc::k_asc_write_error);

    store.write_error = error::unsupported;
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_data_protect, msc::k_asc_write_protected);

    store.write_error = error::busy;
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_not_ready);
}

TEST_F(scsi_block_test, execute_rejects_undersized_buffer)
{
    std::array<uint8_t, 256U> data{};
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 1U);
    EXPECT_FALSE(scsi.execute(rd, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);
    EXPECT_EQ(store.read_calls, 0);
}

// ── non-data commands ────────────────────────────────────────

TEST_F(scsi_block_test, test_unit_ready)
{
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_test_unit_ready);
    EXPECT_TRUE(scsi.execute(cdb, {}).success);
    expect_sense(msc::k_sense_key_no_sense, msc::k_asc_no_additional);
}

TEST_F(scsi_block_test, synchronize_cache_forwards_flush)
{
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_synchronize_cache_10, 0U, 0U);
    EXPECT_TRUE(scsi.execute(cdb, {}).success);
    EXPECT_EQ(store.flush_calls, 1);

    store.flush_error = error::io_error;
    EXPECT_FALSE(scsi.execute(cdb, {}).success);
    expect_sense(msc::k_sense_key_medium_error, msc::k_asc_write_error);

    const std::array<uint8_t, 6U> short_sync{msc::k_scsi_synchronize_cache_10, 0U, 0U, 0U, 0U, 0U};
    EXPECT_FALSE(scsi.plan(short_sync).valid_cdb);
}

TEST_F(scsi_block_test, prevent_allow_and_start_stop)
{
    const std::array<uint8_t, 6U> prevent = cdb6(msc::k_scsi_prevent_allow, 1U);
    ASSERT_TRUE(scsi.execute(prevent, {}).success);
    EXPECT_TRUE(scsi.prevent_removal());
    EXPECT_EQ(store.prevent_calls, 1);
    EXPECT_TRUE(store.last_prevent);

    // LOEJ=1, START=0 (eject) while removal is prevented.
    const std::array<uint8_t, 6U> eject = cdb6(msc::k_scsi_start_stop_unit, 0x02U);
    EXPECT_FALSE(scsi.execute(eject, {}).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_medium_removal_prevent,
                 msc::k_ascq_medium_removal_prevent);
    EXPECT_EQ(store.start_stop_calls, 0);

    const std::array<uint8_t, 6U> allow = cdb6(msc::k_scsi_prevent_allow, 0U);
    ASSERT_TRUE(scsi.execute(allow, {}).success);
    EXPECT_FALSE(scsi.prevent_removal());
    ASSERT_TRUE(scsi.execute(eject, {}).success);
    EXPECT_EQ(store.start_stop_calls, 1);
    EXPECT_TRUE(store.last_load_eject);
    EXPECT_FALSE(store.last_start);
}

TEST_F(scsi_block_test, unknown_opcode_sets_sense)
{
    const std::array<uint8_t, 6U> cdb{0xFFU, 0, 0, 0, 0, 0};
    std::array<uint8_t, 1U> data{};
    const scsi_command_result result = scsi.execute(cdb, data);
    EXPECT_FALSE(result.success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_command);
}

// ── INQUIRY VPD (DD-016: target_core_spc.c) ─────────────────

namespace
{

std::array<uint8_t, 6U> vpd_cdb(const uint8_t page, const uint16_t allocation)
{
    return std::array<uint8_t, 6U>{msc::k_scsi_inquiry,
                                   0x01U,
                                   page,
                                   static_cast<uint8_t>((allocation >> 8U) & 0xFFU),
                                   static_cast<uint8_t>(allocation & 0xFFU),
                                   0U};
}

} // namespace

TEST_F(scsi_block_test, vpd_supported_pages)
{
    std::array<uint8_t, 32U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 6U> cdb = vpd_cdb(msc::k_vpd_supported_pages, 255U);
    const scsi_command_plan planned = scsi.plan(cdb);
    EXPECT_EQ(planned.direction, data_dir::in);
    EXPECT_EQ(planned.device_length, 7U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 7U);
    const std::array<uint8_t, 7U> expected{0x00U, 0x00U, 0x00U, 0x03U, 0x00U, 0x80U, 0x83U};
    for (size_t i = 0U; i < expected.size(); ++i)
    {
        EXPECT_EQ(data[i], expected[i]) << "byte " << i;
    }
    EXPECT_EQ(data[7], 0xEEU);
}

TEST_F(scsi_block_test, vpd_unit_serial_number_default_and_configured)
{
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 6U> cdb = vpd_cdb(msc::k_vpd_unit_serial, 255U);
    scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    const std::string_view def = "IRIS-MSC-0000001";
    ASSERT_EQ(result.data_length, 4U + def.size());
    EXPECT_EQ(data[0], 0x00U);
    EXPECT_EQ(data[1], 0x80U);
    EXPECT_EQ(data[2], 0x00U);
    EXPECT_EQ(data[3], def.size());
    for (size_t i = 0U; i < def.size(); ++i)
    {
        EXPECT_EQ(data[4U + i], static_cast<uint8_t>(def[i]));
    }

    ASSERT_EQ(scsi.set_serial_number("SN42"), error::ok);
    EXPECT_EQ(scsi.serial_number(), "SN42");
    EXPECT_EQ(scsi.plan(cdb).device_length, 8U);
    result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 8U);
    EXPECT_EQ(data[3], 4U);
    EXPECT_EQ(data[4], 'S');
    EXPECT_EQ(data[7], '2');
}

TEST_F(scsi_block_test, serial_number_setter_validates)
{
    EXPECT_EQ(scsi.set_serial_number(""), error::invalid_length);
    EXPECT_EQ(scsi.set_serial_number("0123456789ABCDEF0123456789ABCDEF0"), error::invalid_length);
    EXPECT_EQ(scsi.set_serial_number(std::string_view{"AB\x01", 3U}), error::invalid_argument);
    EXPECT_EQ(scsi.serial_number(), "IRIS-MSC-0000001");
    EXPECT_EQ(scsi.set_serial_number("0123456789ABCDEF0123456789ABCDEF"), error::ok);
}

TEST_F(scsi_block_test, vpd_device_identification_t10_vendor_designator)
{
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 6U> cdb = vpd_cdb(msc::k_vpd_device_id, 255U);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 32U);
    EXPECT_EQ(data[1], 0x83U);
    EXPECT_EQ(data[2], 0x00U);
    EXPECT_EQ(data[3], 28U);   // Page length.
    EXPECT_EQ(data[4], 0x02U); // Protocol 0, CODE SET 2 (ASCII).
    EXPECT_EQ(data[5], 0x01U); // PIV 0, ASSOCIATION 0, TYPE 1 (T10 vendor ID).
    EXPECT_EQ(data[6], 0x00U);
    EXPECT_EQ(data[7], 24U); // Designator length.
    const std::string_view designator = "IRIS    VIRTUAL DISK    ";
    for (size_t i = 0U; i < designator.size(); ++i)
    {
        EXPECT_EQ(data[8U + i], static_cast<uint8_t>(designator[i])) << "byte " << i;
    }
}

TEST_F(scsi_block_test, vpd_unknown_page_rejected)
{
    const std::array<uint8_t, 6U> cdb = vpd_cdb(0xB0U, 255U);
    EXPECT_FALSE(scsi.plan(cdb).valid_cdb);
    std::array<uint8_t, 64U> data{};
    EXPECT_FALSE(scsi.execute(cdb, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);
}

TEST_F(scsi_block_test, vpd_honours_allocation_length_in_plan_and_stream)
{
    const std::array<uint8_t, 6U> cdb = vpd_cdb(msc::k_vpd_device_id, 6U);
    const scsi_command_plan planned = scsi.plan(cdb);
    EXPECT_EQ(planned.device_length, 6U);
    const scsi_command_result started = scsi.begin(cdb);
    ASSERT_TRUE(started.success);
    EXPECT_EQ(started.data_length, 6U);
    std::array<uint8_t, 6U> data{};
    ASSERT_EQ(scsi.read_chunk(0U, std::span<uint8_t>{data}.first(4U)), error::ok);
    ASSERT_EQ(scsi.read_chunk(4U, std::span<uint8_t>{data}.subspan(4U)), error::ok);
    EXPECT_EQ(data[1], 0x83U);
    EXPECT_EQ(data[3], 28U); // Page length reports the full page despite truncation.
    EXPECT_EQ(data[5], 0x01U);
    std::array<uint8_t, 1U> extra{};
    EXPECT_EQ(scsi.read_chunk(6U, extra), error::invalid_argument);

    const std::array<uint8_t, 6U> none = vpd_cdb(msc::k_vpd_supported_pages, 0U);
    EXPECT_EQ(scsi.plan(none).direction, data_dir::none);
}

// ── Caching mode page (DD-016: f_mass_storage.c do_mode_sense) ──

TEST_F(scsi_block_test, mode_sense_caching_page_reports_wce)
{
    std::array<uint8_t, 64U> data{};
    const std::array<uint8_t, 10U> ms10 = cdb10(msc::k_scsi_mode_sense_10, 0U, 0xFFU, 0x08U);
    scsi_command_result result = scsi.execute(ms10, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 28U);
    EXPECT_EQ(data[1], 26U); // 8 + 20 - 2.
    EXPECT_EQ(data[8], 0x08U);
    EXPECT_EQ(data[9], 0x12U);
    EXPECT_EQ(data[10], 0x00U); // WCE clear, RCD clear.
    for (size_t i = 11U; i < 28U; ++i)
    {
        EXPECT_EQ(data[i], 0U) << "byte " << i;
    }

    store.write_cache = true;
    const std::array<uint8_t, 6U> ms6 = cdb6(msc::k_scsi_mode_sense_6, 0xFFU, 0x08U);
    result = scsi.execute(ms6, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 24U);
    EXPECT_EQ(data[0], 23U);
    EXPECT_EQ(data[4], 0x08U);
    EXPECT_EQ(data[5], 0x12U);
    EXPECT_EQ(data[6], msc::k_caching_wce_bit);
}

TEST_F(scsi_block_test, mode_sense_6_all_pages_in_page_code_order)
{
    store.write_cache = true;
    std::array<uint8_t, 80U> data{};
    const std::array<uint8_t, 6U> cdb = cdb6(msc::k_scsi_mode_sense_6, 0xFFU, 0x3FU);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 56U);
    EXPECT_EQ(data[0], 55U);
    EXPECT_EQ(data[3], 0U); // Block Descriptor Length.
    EXPECT_EQ(data[4], msc::k_mode_page_flexible_disk);
    EXPECT_EQ(data[5], 0x1EU);
    EXPECT_EQ(data[36], msc::k_mode_page_caching);
    EXPECT_EQ(data[37], 0x12U);
    EXPECT_EQ(data[38], msc::k_caching_wce_bit);

    // DBD set: no block descriptors are ever returned, so the layout is identical.
    std::array<uint8_t, 6U> dbd = cdb;
    dbd[1] = 0x08U;
    std::array<uint8_t, 80U> without{};
    ASSERT_TRUE(scsi.execute(dbd, without).success);
    EXPECT_EQ(without, data);
}

TEST_F(scsi_block_test, mode_sense_10_all_pages_stays_boot_conformant)
{
    // USB-MSC-BOOT-1.0 §4.1.1: 28h bytes, Mode Data Length 26h, FDMP only.
    store.write_cache = true;
    std::array<uint8_t, 80U> data{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 0xFFU, 0x3FU);
    const scsi_command_result result = scsi.execute(cdb, data);
    ASSERT_TRUE(result.success);
    ASSERT_EQ(result.data_length, 40U);
    EXPECT_EQ(data[1], 0x26U);
    EXPECT_EQ(data[8], msc::k_mode_page_flexible_disk);
}

TEST_F(scsi_block_test, mode_sense_caching_changeable_mask_is_zero)
{
    store.write_cache = true;
    std::array<uint8_t, 64U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_mode_sense_10, 0U, 0xFFU, 0x48U);
    ASSERT_TRUE(scsi.execute(cdb, data).success);
    EXPECT_EQ(data[8], 0x08U);
    EXPECT_EQ(data[9], 0x12U);
    for (size_t i = 10U; i < 28U; ++i)
    {
        EXPECT_EQ(data[i], 0U) << "byte " << i;
    }
}

// ── LBA64 (DD-016: scsi_proto.h, target_core_sbc.c) ─────────

TEST_F(scsi_block_test, read_capacity_10_clamps_beyond_32_bit_lba)
{
    sparse_store big{};
    scsi_block_device engine{big};
    std::array<uint8_t, 8U> data{};
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_read_capacity_10, 0U, 0U);
    ASSERT_TRUE(engine.execute(cdb, data).success);
    EXPECT_EQ(be32(data, 0U), 0xFFFFFFFFU);
    EXPECT_EQ(be32(data, 4U), 512U);

    // Exactly 2^32 blocks: last LBA FFFFFFFFh still needs READ CAPACITY(16).
    sparse_store edge{1ULL << 32U};
    scsi_block_device edge_engine{edge};
    ASSERT_TRUE(edge_engine.execute(cdb, data).success);
    EXPECT_EQ(be32(data, 0U), 0xFFFFFFFFU);
}

TEST_F(scsi_block_test, read_capacity_16_reports_64_bit_geometry)
{
    sparse_store big{};
    scsi_block_device engine{big};
    std::array<uint8_t, 32U> data{};
    data.fill(0xEEU);
    const std::array<uint8_t, 16U> cdb =
        cdb16(msc::k_scsi_service_action_in_16, 0U, 32U, msc::k_sai_read_capacity_16);
    const scsi_command_plan planned = engine.plan(cdb);
    EXPECT_EQ(planned.direction, data_dir::in);
    EXPECT_EQ(planned.device_length, 32U);
    ASSERT_TRUE(engine.execute(cdb, data).success);
    EXPECT_EQ(be64(data, 0U), (1ULL << 33U) - 1U);
    EXPECT_EQ(be32(data, 8U), 512U);
    for (size_t i = 12U; i < 32U; ++i)
    {
        EXPECT_EQ(data[i], 0U) << "byte " << i;
    }

    // Small store through the default block_count64() forwarding.
    ASSERT_TRUE(scsi.execute(cdb, data).success);
    EXPECT_EQ(be64(data, 0U), 15U);
}

TEST_F(scsi_block_test, read_capacity_16_allocation_and_validation)
{
    const std::array<uint8_t, 16U> short_alloc =
        cdb16(msc::k_scsi_service_action_in_16, 0U, 12U, msc::k_sai_read_capacity_16);
    EXPECT_EQ(scsi.plan(short_alloc).device_length, 12U);
    const std::array<uint8_t, 16U> huge_alloc =
        cdb16(msc::k_scsi_service_action_in_16, 0U, 0x10000U, msc::k_sai_read_capacity_16);
    EXPECT_EQ(scsi.plan(huge_alloc).device_length, 32U);
    const std::array<uint8_t, 16U> zero =
        cdb16(msc::k_scsi_service_action_in_16, 0U, 0U, msc::k_sai_read_capacity_16);
    EXPECT_EQ(scsi.plan(zero).direction, data_dir::none);

    std::array<uint8_t, 32U> data{};
    const std::array<uint8_t, 16U> bad_sa = cdb16(msc::k_scsi_service_action_in_16, 0U, 32U, 0x11U);
    EXPECT_FALSE(scsi.plan(bad_sa).valid_cdb);
    EXPECT_FALSE(scsi.execute(bad_sa, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);

    const std::array<uint8_t, 10U> short_cdb{msc::k_scsi_service_action_in_16, 0x10U};
    EXPECT_FALSE(scsi.plan(short_cdb).valid_cdb);

    store.present = false;
    const std::array<uint8_t, 16U> ok =
        cdb16(msc::k_scsi_service_action_in_16, 0U, 32U, msc::k_sai_read_capacity_16);
    EXPECT_FALSE(scsi.execute(ok, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);
}

TEST_F(scsi_block_test, read_16_write_16_round_trip)
{
    std::vector<uint8_t> payload(1024U);
    for (size_t i = 0U; i < payload.size(); ++i)
    {
        payload[i] = static_cast<uint8_t>(i * 7U);
    }
    const std::array<uint8_t, 16U> wr = cdb16(msc::k_scsi_write_16, 3U, 2U);
    EXPECT_EQ(scsi.plan(wr).direction, data_dir::out);
    ASSERT_TRUE(scsi.execute(wr, payload).success);
    EXPECT_EQ(store.data[3U * 512U], payload[0]);
    EXPECT_EQ(store.data[(5U * 512U) - 1U], payload[1023]);

    std::vector<uint8_t> back(1024U);
    const std::array<uint8_t, 16U> rd = cdb16(msc::k_scsi_read_16, 3U, 2U);
    const scsi_command_result result = scsi.execute(rd, back);
    ASSERT_TRUE(result.success);
    EXPECT_EQ(result.data_length, 1024U);
    EXPECT_EQ(back, payload);
}

TEST_F(scsi_block_test, read_16_write_16_beyond_32_bit_lba_use_lba64_hooks)
{
    sparse_store big{};
    scsi_block_device engine{big};
    const uint64_t lba = 0x123456789ULL;
    std::vector<uint8_t> payload(1024U, 0x5AU);
    payload[600] = 0xA5U;
    const std::array<uint8_t, 16U> wr = cdb16(msc::k_scsi_write_16, lba, 2U);
    ASSERT_TRUE(engine.execute(wr, payload).success);
    ASSERT_EQ(big.blocks.count(lba + 1U), 1U);
    EXPECT_EQ(big.blocks[lba + 1U][600U - 512U], 0xA5U);

    // Streamed in two block-sized chunks.
    const std::array<uint8_t, 16U> rd = cdb16(msc::k_scsi_read_16, lba, 2U);
    const scsi_command_result started = engine.begin(rd);
    ASSERT_TRUE(started.success);
    EXPECT_TRUE(engine.streaming_blocks());
    std::vector<uint8_t> back(1024U);
    const std::span<uint8_t> all{back};
    ASSERT_EQ(engine.read_chunk(0U, all.first(512U)), error::ok);
    ASSERT_EQ(engine.read_chunk(512U, all.subspan(512U)), error::ok);
    EXPECT_EQ(back, payload);

    // The last addressable block is reachable; one past it is not.
    const uint64_t last = big.block_count64() - 1U;
    std::array<uint8_t, 512U> block{};
    EXPECT_TRUE(engine.execute(cdb16(msc::k_scsi_read_16, last, 1U), block).success);
    EXPECT_FALSE(engine.execute(cdb16(msc::k_scsi_read_16, last, 2U), block).success);
    EXPECT_EQ(engine.asc(), msc::k_asc_lba_out_of_range);
}

TEST_F(scsi_block_test, read_16_rejects_lba_overflow_and_range)
{
    std::array<uint8_t, 2048U> data{};
    // LBA + count wraps 64 bits: must not pass the bounds check.
    const std::array<uint8_t, 16U> wrap = cdb16(msc::k_scsi_read_16, 0xFFFFFFFFFFFFFFFEULL, 4U);
    EXPECT_FALSE(scsi.plan(wrap).valid_cdb);
    EXPECT_FALSE(scsi.execute(wrap, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);

    const std::array<uint8_t, 16U> high = cdb16(msc::k_scsi_read_16, 1ULL << 32U, 1U);
    EXPECT_FALSE(scsi.execute(high, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);
    EXPECT_EQ(store.read_calls, 0);

    const std::array<uint8_t, 10U> short_cdb{
        msc::k_scsi_read_16, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 0U, 1U};
    EXPECT_FALSE(scsi.plan(short_cdb).valid_cdb);

    const std::array<uint8_t, 16U> zero = cdb16(msc::k_scsi_read_16, 0U, 0U);
    EXPECT_EQ(scsi.plan(zero).direction, data_dir::none);
    EXPECT_TRUE(scsi.plan(zero).valid_cdb);
}

TEST_F(scsi_block_test, write_16_write_protect_and_medium)
{
    std::array<uint8_t, 512U> data{};
    const std::array<uint8_t, 16U> wr = cdb16(msc::k_scsi_write_16, 0U, 1U);
    store.write_protected = true;
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_data_protect, msc::k_asc_write_protected);
    store.write_protected = false;
    store.present = false;
    EXPECT_FALSE(scsi.execute(wr, data).success);
    expect_sense(msc::k_sense_key_not_ready, msc::k_asc_medium_not_present);
    EXPECT_EQ(store.write_calls, 0);
}

// ── UNMAP (DD-016: target_core_sbc.c sbc_execute_unmap) ─────

TEST_F(scsi_block_test, unmap_calls_store_per_descriptor)
{
    std::vector<uint8_t> list = unmap_list({{2U, 3U}, {9U, 0U}, {10U, 6U}});
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    const scsi_command_plan planned = scsi.plan(cdb);
    EXPECT_EQ(planned.direction, data_dir::out);
    EXPECT_EQ(planned.device_length, 56U);
    ASSERT_TRUE(scsi.execute(cdb, list).success);
    ASSERT_EQ(store.unmaps.size(), 2U); // Zero-count descriptor is skipped.
    EXPECT_EQ(store.unmaps[0], (std::pair<uint64_t, uint32_t>{2U, 3U}));
    EXPECT_EQ(store.unmaps[1], (std::pair<uint64_t, uint32_t>{10U, 6U}));
}

TEST_F(scsi_block_test, unmap_streams_parameter_list_in_pieces)
{
    std::vector<uint8_t> list = unmap_list({{1U, 1U}});
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    const scsi_command_result started = scsi.begin(cdb);
    ASSERT_TRUE(started.success);
    EXPECT_FALSE(started.data_in);
    EXPECT_EQ(scsi.transfer_granularity(), 1U);
    const std::span<const uint8_t> all{list};
    ASSERT_EQ(scsi.write_chunk(0U, all.first(5U)), error::ok);
    EXPECT_TRUE(store.unmaps.empty());
    ASSERT_EQ(scsi.write_chunk(5U, all.subspan(5U)), error::ok);
    ASSERT_EQ(store.unmaps.size(), 1U);
    EXPECT_EQ(scsi.write_chunk(0U, all.first(1U)), error::invalid_state);
}

TEST_F(scsi_block_test, unmap_zero_length_is_dn_and_succeeds)
{
    const std::array<uint8_t, 10U> cdb = cdb10(msc::k_scsi_unmap, 0U, 0U);
    const scsi_command_plan planned = scsi.plan(cdb);
    EXPECT_TRUE(planned.valid_cdb);
    EXPECT_EQ(planned.direction, data_dir::none);
    EXPECT_TRUE(scsi.execute(cdb, {}).success);
    EXPECT_TRUE(store.unmaps.empty());
}

TEST_F(scsi_block_test, unmap_write_protected)
{
    store.write_protected = true;
    std::vector<uint8_t> list = unmap_list({{0U, 1U}});
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    EXPECT_FALSE(scsi.plan(cdb).valid_cdb);
    EXPECT_FALSE(scsi.execute(cdb, list).success);
    expect_sense(msc::k_sense_key_data_protect, msc::k_asc_write_protected);
    EXPECT_TRUE(store.unmaps.empty());
}

TEST_F(scsi_block_test, unmap_lba_out_of_range_has_no_effect)
{
    // Second descriptor runs past the 16-block store; the first must not be applied either.
    std::vector<uint8_t> list = unmap_list({{0U, 2U}, {15U, 2U}});
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    EXPECT_TRUE(scsi.plan(cdb).valid_cdb); // Only detectable after the data phase.
    EXPECT_FALSE(scsi.execute(cdb, list).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);
    EXPECT_TRUE(store.unmaps.empty());

    std::vector<uint8_t> wrap = unmap_list({{0xFFFFFFFFFFFFFFFFULL, 2U}});
    const std::array<uint8_t, 10U> wrap_cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(wrap.size()));
    EXPECT_FALSE(scsi.execute(wrap_cdb, wrap).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_lba_out_of_range);
}

TEST_F(scsi_block_test, unmap_parameter_list_validation)
{
    std::array<uint8_t, 256U> data{};
    const std::array<uint8_t, 10U> tiny = cdb10(msc::k_scsi_unmap, 0U, 7U);
    EXPECT_FALSE(scsi.execute(tiny, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_parameter_list_length);

    const std::array<uint8_t, 10U> huge = cdb10(
        msc::k_scsi_unmap, 0U, static_cast<uint16_t>(scsi_block_device::k_response_capacity + 1U));
    EXPECT_FALSE(scsi.plan(huge).valid_cdb);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_parameter_list_length);

    std::array<uint8_t, 10U> anchor = cdb10(msc::k_scsi_unmap, 0U, 24U);
    anchor[1] = 0x01U;
    EXPECT_FALSE(scsi.execute(anchor, data).success);
    expect_sense(msc::k_sense_key_illegal_request, msc::k_asc_invalid_field);

    // Descriptor data length larger than the list is truncated to the bytes received.
    std::vector<uint8_t> list = unmap_list({{4U, 1U}});
    list[3] = 0xF0U;
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    EXPECT_TRUE(scsi.execute(cdb, list).success);
    ASSERT_EQ(store.unmaps.size(), 1U);
}

TEST_F(scsi_block_test, unmap_backend_error_maps_to_sense)
{
    store.unmap_error = error::io_error;
    std::vector<uint8_t> list = unmap_list({{0U, 1U}});
    const std::array<uint8_t, 10U> cdb =
        cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()));
    EXPECT_FALSE(scsi.execute(cdb, list).success);
    expect_sense(msc::k_sense_key_medium_error, msc::k_asc_write_error);
}
