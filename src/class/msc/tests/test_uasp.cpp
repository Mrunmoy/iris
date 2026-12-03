// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_uasp.cpp
/// @brief UASP Pipe Usage descriptor, Information Unit codecs and tagged engine (USB-UASP-001).
/// @note ANSI/INCITS 471 (T10 UAS) is paywalled; per DD-016 the expected byte layouts come from
///       the Linux kernel secondary references `include/linux/usb/uas.h`,
///       `drivers/usb/storage/uas.c` and `drivers/usb/gadget/function/f_tcm.c`.

#include "iris/class/msc/scsi_block.hpp"
#include "iris/class/msc/uasp.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "msc_test_support.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using iris::core::error;
using iris::core::result;
using iris::msc::scsi_block_device;
using iris::msc::test::cdb10;
using iris::msc::test::cdb16;
using iris::msc::test::cdb6;
using iris::msc::test::ram_store;
using iris::msc::test::unmap_list;
namespace msc = iris::msc;
namespace uasp = iris::msc::uasp;

// ── pipe usage descriptor ────────────────────────────────────

TEST(uasp_descriptor, pipe_usage_constants)
{
    EXPECT_STREQ(uasp::k_pipe_usage_descriptor_name, "Pipe Usage Class Specific Descriptor");
    EXPECT_EQ(uasp::k_pipe_usage_descriptor_type, 0x24U);
}

TEST(uasp_descriptor, pipe_usage_wire_layout_length_type_pipe_id_reserved)
{
    uasp::pipe_usage_descriptor desc{};
    desc.b_pipe_id = uasp::k_pipe_id_status;
    std::array<uint8_t, 4U> wire{0xEEU, 0xEEU, 0xEEU, 0xEEU};
    ASSERT_EQ(desc.encode(wire), error::ok);
    EXPECT_EQ(wire[0], 4U);                     // bLength
    EXPECT_EQ(wire[1], 0x24U);                  // bDescriptorType
    EXPECT_EQ(wire[2], uasp::k_pipe_id_status); // bPipeID
    EXPECT_EQ(wire[3], 0U);                     // bReserved
}

TEST(uasp_descriptor, pipe_usage_every_pipe_id)
{
    const std::array<uint8_t, 4U> ids{uasp::k_pipe_id_command, uasp::k_pipe_id_status,
                                      uasp::k_pipe_id_data_in, uasp::k_pipe_id_data_out};
    for (const uint8_t id : ids)
    {
        uasp::pipe_usage_descriptor desc{};
        desc.b_pipe_id = id;
        std::array<uint8_t, 4U> wire{};
        ASSERT_EQ(desc.encode(wire), error::ok);
        EXPECT_EQ(wire[2], id);
        EXPECT_EQ(wire[3], 0U);
    }
}

TEST(uasp_descriptor, pipe_usage_rejects_short_buffer)
{
    const uasp::pipe_usage_descriptor desc{};
    std::array<uint8_t, 3U> wire{};
    EXPECT_EQ(desc.encode(wire), error::invalid_length);
}

// ── IU codecs (DD-016: uas.h) ────────────────────────────────

TEST(uasp_codec, iu_ids_match_uas_h)
{
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::command), 0x01U);
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::sense), 0x03U);
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::response), 0x04U);
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::task_mgmt), 0x05U);
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::read_ready), 0x06U);
    EXPECT_EQ(static_cast<uint8_t>(uasp::iu_id::write_ready), 0x07U);
}

TEST(uasp_codec, command_iu_round_trip_and_layout)
{
    uasp::command_iu iu{};
    iu.tag = 0x1234U;
    iu.prio_attr = 0x0AU;
    iu.lun = {0x00U, 0x01U, 0U, 0U, 0U, 0U, 0U, 0U};
    for (size_t i = 0U; i < iu.cdb.size(); ++i)
    {
        iu.cdb[i] = static_cast<uint8_t>(0xC0U + i);
    }
    std::array<uint8_t, 40U> wire{};
    wire.fill(0xEEU);
    const result<size_t> n = iu.encode(wire);
    ASSERT_TRUE(n);
    ASSERT_EQ(n.value(), 32U);
    EXPECT_EQ(wire[0], 0x01U);
    EXPECT_EQ(wire[1], 0x00U);
    EXPECT_EQ(wire[2], 0x12U); // Tag big-endian.
    EXPECT_EQ(wire[3], 0x34U);
    EXPECT_EQ(wire[4], 0x0AU);
    EXPECT_EQ(wire[6], 0x00U); // Additional CDB length.
    EXPECT_EQ(wire[9], 0x01U); // LUN byte 1.
    EXPECT_EQ(wire[16], 0xC0U);
    EXPECT_EQ(wire[31], 0xCFU);
    EXPECT_EQ(wire[32], 0xEEU);

    const result<uasp::command_iu> back = uasp::command_iu::decode(wire);
    ASSERT_TRUE(back);
    EXPECT_EQ(back.value().tag, iu.tag);
    EXPECT_EQ(back.value().prio_attr, iu.prio_attr);
    EXPECT_EQ(back.value().add_cdb_len, 0U);
    EXPECT_EQ(back.value().cdb_len, 16U);
    EXPECT_EQ(back.value().lun, iu.lun);
    EXPECT_EQ(back.value().cdb, iu.cdb);
}

TEST(uasp_codec, command_iu_rejects_malformed)
{
    uasp::command_iu iu{};
    std::array<uint8_t, 32U> wire{};
    ASSERT_TRUE(iu.encode(wire));

    EXPECT_EQ(uasp::command_iu::decode(std::span<const uint8_t>{wire}.first(31U)).err(),
              error::invalid_length);
    std::array<uint8_t, 32U> bad = wire;
    bad[0] = 0x05U;
    EXPECT_EQ(uasp::command_iu::decode(bad).err(), error::malformed);
    bad = wire;
    bad[2] = 0x00U;
    bad[3] = 0x00U; // Tag 0 is reserved.
    EXPECT_EQ(uasp::command_iu::decode(bad).err(), error::malformed);
    bad[2] = 0xFFU;
    bad[3] = 0xFFU; // Tag FFFFh is reserved.
    EXPECT_EQ(uasp::command_iu::decode(bad).err(), error::malformed);
    bad = wire;
    bad[6] = 0x04U; // Additional CDB bytes are not supported.
    EXPECT_EQ(uasp::command_iu::decode(bad).err(), error::unsupported);
    bad[6] = 0x03U; // Reserved low bits are ignored (f_tcm.c masks them).
    EXPECT_TRUE(uasp::command_iu::decode(bad));

    std::array<uint8_t, 31U> small{};
    EXPECT_EQ(iu.encode(small).err(), error::invalid_length);
    iu.tag = 0U;
    EXPECT_EQ(iu.encode(wire).err(), error::invalid_argument);
    iu.tag = 1U;
    iu.add_cdb_len = 4U;
    EXPECT_EQ(iu.encode(wire).err(), error::unsupported);
}

TEST(uasp_codec, sense_iu_round_trip_and_layout)
{
    uasp::sense_iu iu{};
    iu.tag = 0x0102U;
    iu.status_qualifier = 0xA0B0U;
    iu.status = uasp::k_status_check_condition;
    iu.length = 18U;
    for (size_t i = 0U; i < iu.sense_data.size(); ++i)
    {
        iu.sense_data[i] = static_cast<uint8_t>(i + 1U);
    }
    std::array<uint8_t, 40U> wire{};
    const result<size_t> n = iu.encode(wire);
    ASSERT_TRUE(n);
    ASSERT_EQ(n.value(), 34U);
    EXPECT_EQ(wire[0], 0x03U);
    EXPECT_EQ(wire[2], 0x01U);
    EXPECT_EQ(wire[3], 0x02U);
    EXPECT_EQ(wire[4], 0xA0U);
    EXPECT_EQ(wire[5], 0xB0U);
    EXPECT_EQ(wire[6], 0x02U);
    for (size_t i = 7U; i < 14U; ++i)
    {
        EXPECT_EQ(wire[i], 0U) << "reserved byte " << i;
    }
    EXPECT_EQ(wire[14], 0x00U);
    EXPECT_EQ(wire[15], 18U);
    EXPECT_EQ(wire[16], 1U);
    EXPECT_EQ(wire[33], 18U);

    const result<uasp::sense_iu> back =
        uasp::sense_iu::decode(std::span<const uint8_t>{wire}.first(34U));
    ASSERT_TRUE(back);
    EXPECT_EQ(back.value().tag, iu.tag);
    EXPECT_EQ(back.value().status_qualifier, iu.status_qualifier);
    EXPECT_EQ(back.value().status, iu.status);
    EXPECT_EQ(back.value().length, 18U);
    EXPECT_EQ(back.value().sense_data, iu.sense_data);

    // GOOD status without sense data is the 16-byte header only.
    uasp::sense_iu good{};
    good.tag = 7U;
    const result<size_t> g = good.encode(wire);
    ASSERT_TRUE(g);
    EXPECT_EQ(g.value(), 16U);
}

TEST(uasp_codec, sense_iu_rejects_malformed)
{
    uasp::sense_iu iu{};
    iu.length = 18U;
    std::array<uint8_t, 34U> wire{};
    ASSERT_TRUE(iu.encode(wire));
    EXPECT_EQ(uasp::sense_iu::decode(std::span<const uint8_t>{wire}.first(15U)).err(),
              error::invalid_length);
    EXPECT_EQ(uasp::sense_iu::decode(std::span<const uint8_t>{wire}.first(33U)).err(),
              error::invalid_length);
    std::array<uint8_t, 34U> bad = wire;
    bad[0] = 0x04U;
    EXPECT_EQ(uasp::sense_iu::decode(bad).err(), error::malformed);
    bad = wire;
    bad[15] = 19U;
    EXPECT_EQ(uasp::sense_iu::decode(bad).err(), error::unsupported);

    std::array<uint8_t, 33U> small{};
    EXPECT_EQ(iu.encode(small).err(), error::invalid_length);
    iu.length = 19U;
    EXPECT_EQ(iu.encode(wire).err(), error::invalid_argument);
}

TEST(uasp_codec, response_iu_round_trip_and_layout)
{
    uasp::response_iu iu{};
    iu.tag = 0xBEEFU;
    iu.add_response_info = {0x11U, 0x22U, 0x33U};
    iu.response_code = uasp::k_rc_overlapped_tag;
    std::array<uint8_t, 8U> wire{};
    const result<size_t> n = iu.encode(wire);
    ASSERT_TRUE(n);
    ASSERT_EQ(n.value(), 8U);
    const std::array<uint8_t, 8U> expected{0x04U, 0x00U, 0xBEU, 0xEFU, 0x11U, 0x22U, 0x33U, 0x0AU};
    EXPECT_EQ(wire, expected);
    const result<uasp::response_iu> back = uasp::response_iu::decode(wire);
    ASSERT_TRUE(back);
    EXPECT_EQ(back.value().tag, iu.tag);
    EXPECT_EQ(back.value().add_response_info, iu.add_response_info);
    EXPECT_EQ(back.value().response_code, iu.response_code);

    EXPECT_EQ(uasp::response_iu::decode(std::span<const uint8_t>{wire}.first(7U)).err(),
              error::invalid_length);
    std::array<uint8_t, 8U> bad = wire;
    bad[0] = 0x03U;
    EXPECT_EQ(uasp::response_iu::decode(bad).err(), error::malformed);
    std::array<uint8_t, 7U> small{};
    EXPECT_EQ(iu.encode(small).err(), error::invalid_length);
}

TEST(uasp_codec, task_management_iu_round_trip_and_layout)
{
    uasp::task_management_iu iu{};
    iu.tag = 0x0203U;
    iu.function = uasp::k_tmf_query_task;
    iu.task_tag = 0x0405U;
    iu.lun = {0x00U, 0x02U, 0U, 0U, 0U, 0U, 0U, 0U};
    std::array<uint8_t, 16U> wire{};
    const result<size_t> n = iu.encode(wire);
    ASSERT_TRUE(n);
    ASSERT_EQ(n.value(), 16U);
    EXPECT_EQ(wire[0], 0x05U);
    EXPECT_EQ(wire[2], 0x02U);
    EXPECT_EQ(wire[3], 0x03U);
    EXPECT_EQ(wire[4], 0x80U);
    EXPECT_EQ(wire[5], 0x00U);
    EXPECT_EQ(wire[6], 0x04U);
    EXPECT_EQ(wire[7], 0x05U);
    EXPECT_EQ(wire[9], 0x02U);
    const result<uasp::task_management_iu> back = uasp::task_management_iu::decode(wire);
    ASSERT_TRUE(back);
    EXPECT_EQ(back.value().tag, iu.tag);
    EXPECT_EQ(back.value().function, iu.function);
    EXPECT_EQ(back.value().task_tag, iu.task_tag);
    EXPECT_EQ(back.value().lun, iu.lun);

    EXPECT_EQ(uasp::task_management_iu::decode(std::span<const uint8_t>{wire}.first(15U)).err(),
              error::invalid_length);
    std::array<uint8_t, 16U> bad = wire;
    bad[0] = 0x01U;
    EXPECT_EQ(uasp::task_management_iu::decode(bad).err(), error::malformed);
    bad = wire;
    bad[2] = 0U;
    bad[3] = 0U;
    EXPECT_EQ(uasp::task_management_iu::decode(bad).err(), error::malformed);
    iu.tag = 0xFFFFU;
    EXPECT_EQ(iu.encode(wire).err(), error::invalid_argument);
}

TEST(uasp_codec, ready_ius_round_trip_and_layout)
{
    std::array<uint8_t, 4U> wire{};
    const uasp::read_ready_iu rr{0x0A0BU};
    ASSERT_EQ(rr.encode(wire).value_or(0U), 4U);
    EXPECT_EQ(wire, (std::array<uint8_t, 4U>{0x06U, 0x00U, 0x0AU, 0x0BU}));
    ASSERT_TRUE(uasp::read_ready_iu::decode(wire));
    EXPECT_EQ(uasp::read_ready_iu::decode(wire).value().tag, 0x0A0BU);
    EXPECT_EQ(uasp::write_ready_iu::decode(wire).err(), error::malformed);

    const uasp::write_ready_iu wr{0x0C0DU};
    ASSERT_EQ(wr.encode(wire).value_or(0U), 4U);
    EXPECT_EQ(wire, (std::array<uint8_t, 4U>{0x07U, 0x00U, 0x0CU, 0x0DU}));
    EXPECT_EQ(uasp::write_ready_iu::decode(wire).value().tag, 0x0C0DU);
    EXPECT_EQ(uasp::read_ready_iu::decode(wire).err(), error::malformed);

    std::array<uint8_t, 3U> small{};
    EXPECT_EQ(rr.encode(small).err(), error::invalid_length);
    EXPECT_EQ(wr.encode(small).err(), error::invalid_length);
    EXPECT_EQ(uasp::read_ready_iu::decode(small).err(), error::invalid_length);
    EXPECT_EQ(uasp::write_ready_iu::decode(small).err(), error::invalid_length);
}

// ── engine fixture ───────────────────────────────────────────

namespace
{

/// Decoded Status pipe IU for assertions.
struct status_view
{
    uint8_t id{0U};
    uint16_t tag{0U};
    uint8_t status{0U};
    uint8_t response{0U};
    uint16_t sense_length{0U};
    std::array<uint8_t, 18U> sense{};
};

template <size_t N>
std::vector<uint8_t> to_vec(const std::array<uint8_t, N>& cdb)
{
    return std::vector<uint8_t>(cdb.begin(), cdb.end());
}

std::vector<uint8_t> command(const uint16_t tag, const std::vector<uint8_t>& cdb,
                             const uint8_t lun = 0U)
{
    uasp::command_iu iu{};
    iu.tag = tag;
    iu.lun[1] = lun;
    for (size_t i = 0U; i < cdb.size() && i < iu.cdb.size(); ++i)
    {
        iu.cdb[i] = cdb[i];
    }
    std::vector<uint8_t> wire(uasp::command_iu::k_size);
    EXPECT_TRUE(iu.encode(wire));
    return wire;
}

std::vector<uint8_t> task_mgmt(const uint16_t tag, const uint8_t function, const uint16_t task_tag,
                               const uint8_t lun = 0U)
{
    uasp::task_management_iu iu{};
    iu.tag = tag;
    iu.function = function;
    iu.task_tag = task_tag;
    iu.lun[1] = lun;
    std::vector<uint8_t> wire(uasp::task_management_iu::k_size);
    EXPECT_TRUE(iu.encode(wire));
    return wire;
}

std::vector<uint8_t> pattern(const size_t length, const uint8_t seed)
{
    std::vector<uint8_t> out(length);
    for (size_t i = 0U; i < length; ++i)
    {
        out[i] = static_cast<uint8_t>(seed + (i * 13U));
    }
    return out;
}

} // namespace

class uasp_engine_test : public ::testing::Test
{
protected:
    void SetUp() override
    {
        for (size_t i = 0U; i < store.data.size(); ++i)
        {
            store.data[i] = static_cast<uint8_t>(i * 3U);
        }
    }

    status_view pull()
    {
        std::array<uint8_t, uasp::sense_iu::k_max_size> wire{};
        const result<size_t> n = dev.pull_status_iu(wire);
        status_view v{};
        EXPECT_TRUE(n) << "no status IU pending";
        if (!n)
        {
            return v;
        }
        const std::span<const uint8_t> bytes = std::span<const uint8_t>{wire}.first(n.value());
        v.id = bytes[0];
        v.tag = static_cast<uint16_t>((bytes[2] << 8U) | bytes[3]);
        if (v.id == static_cast<uint8_t>(uasp::iu_id::sense))
        {
            const result<uasp::sense_iu> s = uasp::sense_iu::decode(bytes);
            EXPECT_TRUE(s);
            v.status = s.value().status;
            v.sense_length = s.value().length;
            v.sense = s.value().sense_data;
        }
        else if (v.id == static_cast<uint8_t>(uasp::iu_id::response))
        {
            const result<uasp::response_iu> r = uasp::response_iu::decode(bytes);
            EXPECT_TRUE(r);
            v.response = r.value().response_code;
        }
        return v;
    }

    void expect_ready(const uasp::iu_id id, const uint16_t tag)
    {
        const status_view v = pull();
        EXPECT_EQ(v.id, static_cast<uint8_t>(id));
        EXPECT_EQ(v.tag, tag);
    }

    void expect_good(const uint16_t tag)
    {
        const status_view v = pull();
        EXPECT_EQ(v.id, static_cast<uint8_t>(uasp::iu_id::sense));
        EXPECT_EQ(v.tag, tag);
        EXPECT_EQ(v.status, uasp::k_status_good);
        EXPECT_EQ(v.sense_length, 0U);
    }

    void expect_response(const uint16_t tag, const uint8_t code)
    {
        const status_view v = pull();
        EXPECT_EQ(v.id, static_cast<uint8_t>(uasp::iu_id::response));
        EXPECT_EQ(v.tag, tag);
        EXPECT_EQ(v.response, code);
    }

    ram_store store{};
    scsi_block_device scsi{store};
    uasp::uasp_device dev{scsi};
};

// ── engine: basic flows ──────────────────────────────────────

TEST_F(uasp_engine_test, non_data_command_completes_with_good_sense_iu)
{
    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb6(msc::k_scsi_test_unit_ready)))),
              error::ok);
    EXPECT_EQ(dev.active_tags(), 0U);
    expect_good(1U);
    std::array<uint8_t, 32U> wire{};
    EXPECT_EQ(dev.pull_status_iu(wire).err(), error::would_block);
}

TEST_F(uasp_engine_test, inquiry_read_ready_data_then_sense)
{
    ASSERT_EQ(dev.feed_command_iu(command(5U, to_vec(cdb6(msc::k_scsi_inquiry, 36U)))), error::ok);
    expect_ready(uasp::iu_id::read_ready, 5U);
    EXPECT_TRUE(dev.tag_active(5U));
    std::array<uint8_t, 20U> first{};
    std::array<uint8_t, 64U> rest{};
    const result<size_t> a = dev.pull_data_in(5U, first);
    ASSERT_TRUE(a);
    EXPECT_EQ(a.value(), 20U);
    EXPECT_EQ(first[8], 'I');
    const result<size_t> b = dev.pull_data_in(5U, rest);
    ASSERT_TRUE(b);
    EXPECT_EQ(b.value(), 16U);
    EXPECT_FALSE(dev.tag_active(5U));
    expect_good(5U);
}

TEST_F(uasp_engine_test, write_ready_data_then_sense)
{
    const std::vector<uint8_t> payload = pattern(1024U, 0x21U);
    ASSERT_EQ(dev.feed_command_iu(command(9U, to_vec(cdb10(msc::k_scsi_write_10, 4U, 2U)))),
              error::ok);
    expect_ready(uasp::iu_id::write_ready, 9U);
    const std::span<const uint8_t> all{payload};
    ASSERT_EQ(dev.feed_data_out(9U, all.first(512U)), error::ok);
    EXPECT_EQ(dev.pending_status(), 0U);
    ASSERT_EQ(dev.feed_data_out(9U, all.subspan(512U)), error::ok);
    expect_good(9U);
    for (size_t i = 0U; i < payload.size(); ++i)
    {
        ASSERT_EQ(store.data[(4U * 512U) + i], payload[i]) << "byte " << i;
    }
}

// ── engine: concurrency ──────────────────────────────────────

TEST_F(uasp_engine_test, concurrent_out_of_order_tagged_read_write)
{
    const std::vector<uint8_t> original = store.data;
    const std::vector<uint8_t> payload = pattern(1024U, 0x77U);

    ASSERT_EQ(dev.feed_command_iu(command(0x10U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 4U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(0x20U, to_vec(cdb10(msc::k_scsi_write_10, 8U, 2U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(0x30U, to_vec(cdb16(msc::k_scsi_read_16, 12U, 2U)))),
              error::ok);
    EXPECT_EQ(dev.active_tags(), 3U);
    expect_ready(uasp::iu_id::read_ready, 0x10U);
    expect_ready(uasp::iu_id::write_ready, 0x20U);
    expect_ready(uasp::iu_id::read_ready, 0x30U);

    std::vector<uint8_t> read_a(2048U);
    std::vector<uint8_t> read_c(1024U);
    const std::span<uint8_t> a{read_a};
    const std::span<uint8_t> c{read_c};
    const std::span<const uint8_t> w{payload};

    // Service the tags in reverse and interleaved order.
    ASSERT_EQ(dev.pull_data_in(0x30U, c.first(512U)).value_or(0U), 512U);
    ASSERT_EQ(dev.feed_data_out(0x20U, w.first(512U)), error::ok);
    ASSERT_EQ(dev.pull_data_in(0x10U, a.first(1024U)).value_or(0U), 1024U);
    // A non-block command on the same LUN in the middle of the streams.
    ASSERT_EQ(dev.feed_command_iu(command(0x40U, to_vec(cdb6(msc::k_scsi_test_unit_ready)))),
              error::ok);
    ASSERT_EQ(dev.pull_data_in(0x30U, c.subspan(512U)).value_or(0U), 512U);
    ASSERT_EQ(dev.feed_data_out(0x20U, w.subspan(512U)), error::ok);
    ASSERT_EQ(dev.pull_data_in(0x10U, a.subspan(1024U)).value_or(0U), 1024U);

    expect_good(0x40U);
    expect_good(0x30U);
    expect_good(0x20U);
    expect_good(0x10U);
    EXPECT_EQ(dev.active_tags(), 0U);

    for (size_t i = 0U; i < read_a.size(); ++i)
    {
        ASSERT_EQ(read_a[i], original[i]) << "tag 0x10 byte " << i;
    }
    for (size_t i = 0U; i < read_c.size(); ++i)
    {
        ASSERT_EQ(read_c[i], original[(12U * 512U) + i]) << "tag 0x30 byte " << i;
    }
    for (size_t i = 0U; i < payload.size(); ++i)
    {
        ASSERT_EQ(store.data[(8U * 512U) + i], payload[i]) << "tag 0x20 byte " << i;
    }
}

TEST_F(uasp_engine_test, buffered_inquiry_survives_interleaved_block_read)
{
    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb6(msc::k_scsi_inquiry, 36U)))), error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(2U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    std::array<uint8_t, 512U> block{};
    ASSERT_EQ(dev.pull_data_in(2U, block).value_or(0U), 512U);
    std::array<uint8_t, 36U> inquiry{};
    ASSERT_EQ(dev.pull_data_in(1U, inquiry).value_or(0U), 36U);
    EXPECT_EQ(inquiry[8], 'I');
    EXPECT_EQ(inquiry[16], 'V');
}

TEST_F(uasp_engine_test, task_set_full_when_tag_table_exhausted)
{
    for (uint16_t tag = 1U; tag <= uasp::uasp_device::k_max_tags; ++tag)
    {
        ASSERT_EQ(dev.feed_command_iu(command(tag, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
                  error::ok);
    }
    EXPECT_EQ(dev.active_tags(), uasp::uasp_device::k_max_tags);
    ASSERT_EQ(dev.feed_command_iu(command(100U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    for (uint16_t tag = 1U; tag <= uasp::uasp_device::k_max_tags; ++tag)
    {
        expect_ready(uasp::iu_id::read_ready, tag);
    }
    const status_view full = pull();
    EXPECT_EQ(full.id, static_cast<uint8_t>(uasp::iu_id::sense));
    EXPECT_EQ(full.tag, 100U);
    EXPECT_EQ(full.status, uasp::k_status_task_set_full);
    EXPECT_FALSE(dev.tag_active(100U));
}

TEST_F(uasp_engine_test, status_queue_full_is_reported_not_dropped)
{
    // Dn commands each queue one SENSE IU; never pulling fills the bounded queue.
    size_t accepted = 0U;
    error last = error::ok;
    for (uint16_t tag = 1U; tag < 100U && last == error::ok; ++tag)
    {
        last = dev.feed_command_iu(command(tag, to_vec(cdb6(msc::k_scsi_test_unit_ready))));
        if (last == error::ok)
        {
            ++accepted;
        }
    }
    EXPECT_EQ(last, error::queue_full);
    EXPECT_EQ(accepted, uasp::uasp_device::k_status_queue_depth);
    expect_good(1U);
    EXPECT_EQ(dev.feed_command_iu(command(200U, to_vec(cdb6(msc::k_scsi_test_unit_ready)))),
              error::ok);
}

// ── engine: protocol rejections ──────────────────────────────

TEST_F(uasp_engine_test, overlapped_tag_rejected)
{
    ASSERT_EQ(dev.feed_command_iu(command(7U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(7U, to_vec(cdb6(msc::k_scsi_test_unit_ready)))),
              error::ok);
    expect_ready(uasp::iu_id::read_ready, 7U);
    expect_response(7U, uasp::k_rc_overlapped_tag);
    EXPECT_TRUE(dev.tag_active(7U)); // The original command is untouched.

    // A task management IU reusing an active command tag is also overlapped.
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(7U, uasp::k_tmf_query_task, 7U)), error::ok);
    expect_response(7U, uasp::k_rc_overlapped_tag);
}

TEST_F(uasp_engine_test, incorrect_lun_rejected)
{
    ASSERT_EQ(dev.feed_command_iu(command(3U, to_vec(cdb6(msc::k_scsi_test_unit_ready)), 1U)),
              error::ok);
    expect_response(3U, uasp::k_rc_incorrect_lun);

    std::vector<uint8_t> multilevel = command(4U, to_vec(cdb6(msc::k_scsi_test_unit_ready)));
    multilevel[8U + 3U] = 0x01U; // Second-level LUN addressing is not supported.
    ASSERT_EQ(dev.feed_command_iu(multilevel), error::ok);
    expect_response(4U, uasp::k_rc_incorrect_lun);

    ASSERT_EQ(dev.feed_command_iu(task_mgmt(5U, uasp::k_tmf_abort_task_set, 0U, 3U)), error::ok);
    expect_response(5U, uasp::k_rc_incorrect_lun);
}

TEST_F(uasp_engine_test, invalid_and_truncated_ius_rejected)
{
    std::vector<uint8_t> sense_on_command_pipe{0x03U, 0x00U, 0x00U, 0x2AU};
    ASSERT_EQ(dev.feed_command_iu(sense_on_command_pipe), error::ok);
    expect_response(0x2AU, uasp::k_rc_invalid_iu);

    std::vector<uint8_t> truncated = command(0x2BU, to_vec(cdb6(msc::k_scsi_test_unit_ready)));
    truncated.resize(20U);
    ASSERT_EQ(dev.feed_command_iu(truncated), error::ok);
    expect_response(0x2BU, uasp::k_rc_invalid_iu);

    std::vector<uint8_t> tm_truncated = task_mgmt(0x2CU, uasp::k_tmf_query_task, 1U);
    tm_truncated.resize(10U);
    ASSERT_EQ(dev.feed_command_iu(tm_truncated), error::ok);
    expect_response(0x2CU, uasp::k_rc_invalid_iu);

    const std::array<uint8_t, 3U> runt{0x01U, 0x00U, 0x00U};
    EXPECT_EQ(dev.feed_command_iu(runt), error::invalid_length);
    EXPECT_EQ(dev.pending_status(), 0U);
}

// ── engine: CHECK CONDITION ──────────────────────────────────

TEST_F(uasp_engine_test, check_condition_carries_18_byte_sense)
{
    ASSERT_EQ(dev.feed_command_iu(command(0x51U, to_vec(cdb10(msc::k_scsi_read_10, 15U, 4U)))),
              error::ok);
    EXPECT_FALSE(dev.tag_active(0x51U));
    const status_view v = pull();
    EXPECT_EQ(v.id, static_cast<uint8_t>(uasp::iu_id::sense));
    EXPECT_EQ(v.tag, 0x51U);
    EXPECT_EQ(v.status, uasp::k_status_check_condition);
    ASSERT_EQ(v.sense_length, 18U);
    EXPECT_EQ(v.sense[0], 0x70U);
    EXPECT_EQ(v.sense[2], msc::k_sense_key_illegal_request);
    EXPECT_EQ(v.sense[7], 10U);
    EXPECT_EQ(v.sense[12], msc::k_asc_lba_out_of_range);
    EXPECT_EQ(v.sense[13], 0U);

    ASSERT_EQ(dev.feed_command_iu(command(0x52U, std::vector<uint8_t>{0xC7U})), error::ok);
    const status_view unknown = pull();
    EXPECT_EQ(unknown.status, uasp::k_status_check_condition);
    EXPECT_EQ(unknown.sense[12], msc::k_asc_invalid_command);
}

TEST_F(uasp_engine_test, read_error_mid_stream_reports_medium_error)
{
    ASSERT_EQ(dev.feed_command_iu(command(0x60U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 2U)))),
              error::ok);
    expect_ready(uasp::iu_id::read_ready, 0x60U);
    std::array<uint8_t, 512U> block{};
    ASSERT_EQ(dev.pull_data_in(0x60U, block).value_or(0U), 512U);
    store.read_error = error::io_error;
    EXPECT_EQ(dev.pull_data_in(0x60U, block).err(), error::io_error);
    EXPECT_FALSE(dev.tag_active(0x60U));
    const status_view v = pull();
    EXPECT_EQ(v.tag, 0x60U);
    EXPECT_EQ(v.status, uasp::k_status_check_condition);
    EXPECT_EQ(v.sense[2], msc::k_sense_key_medium_error);
    EXPECT_EQ(v.sense[12], msc::k_asc_unrecovered_read);
}

TEST_F(uasp_engine_test, unmap_parameter_list_staged_per_tag)
{
    std::vector<uint8_t> list = unmap_list({{2U, 4U}});
    ASSERT_EQ(dev.feed_command_iu(command(
                  0x70U, to_vec(cdb10(msc::k_scsi_unmap, 0U, static_cast<uint16_t>(list.size()))))),
              error::ok);
    expect_ready(uasp::iu_id::write_ready, 0x70U);
    const std::span<const uint8_t> all{list};
    ASSERT_EQ(dev.feed_data_out(0x70U, all.first(3U)), error::ok);
    // Another command on the LUN while the list is partially received.
    ASSERT_EQ(dev.feed_command_iu(command(0x71U, to_vec(cdb6(msc::k_scsi_inquiry, 36U)))),
              error::ok);
    ASSERT_EQ(dev.feed_data_out(0x70U, all.subspan(3U)), error::ok);
    ASSERT_EQ(store.unmaps.size(), 1U);
    EXPECT_EQ(store.unmaps[0].first, 2U);
    EXPECT_EQ(store.unmaps[0].second, 4U);
    expect_ready(uasp::iu_id::read_ready, 0x71U);
    expect_good(0x70U);
}

// ── engine: data pipe misuse ─────────────────────────────────

TEST_F(uasp_engine_test, data_pipe_misuse_is_rejected_without_side_effects)
{
    std::array<uint8_t, 1024U> buffer{};
    EXPECT_EQ(dev.pull_data_in(0x99U, buffer).err(), error::not_found);
    EXPECT_EQ(dev.feed_data_out(0x99U, buffer), error::not_found);

    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb10(msc::k_scsi_write_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(2U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    EXPECT_EQ(dev.pull_data_in(1U, buffer).err(), error::invalid_state);
    EXPECT_EQ(dev.feed_data_out(2U, std::span<const uint8_t>{buffer}.first(512U)),
              error::invalid_state);
    EXPECT_EQ(dev.feed_data_out(1U, std::span<const uint8_t>{buffer}.first(100U)),
              error::invalid_length);
    EXPECT_EQ(dev.feed_data_out(1U, std::span<const uint8_t>{buffer}), error::overflow);
    EXPECT_EQ(dev.pull_data_in(2U, std::span<uint8_t>{buffer}.first(100U)).err(),
              error::invalid_length);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.read_calls, 0);
    EXPECT_TRUE(dev.tag_active(1U));
    EXPECT_TRUE(dev.tag_active(2U));

    std::array<uint8_t, 3U> small{};
    EXPECT_EQ(dev.pull_status_iu(small).err(), error::invalid_length);
    EXPECT_EQ(dev.pending_status(), 2U); // Nothing dequeued.
}

// ── engine: task management ──────────────────────────────────

TEST_F(uasp_engine_test, abort_task_cancels_only_matching_tag)
{
    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(2U, to_vec(cdb10(msc::k_scsi_read_10, 1U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x100U, uasp::k_tmf_abort_task, 1U)), error::ok);
    EXPECT_FALSE(dev.tag_active(1U));
    EXPECT_TRUE(dev.tag_active(2U));
    // The aborted tag's READ READY is withdrawn; no SENSE IU is produced for it.
    expect_ready(uasp::iu_id::read_ready, 2U);
    expect_response(0x100U, uasp::k_rc_tmf_complete);
    std::array<uint8_t, 512U> block{};
    EXPECT_EQ(dev.pull_data_in(1U, block).err(), error::not_found);
    ASSERT_EQ(dev.pull_data_in(2U, block).value_or(0U), 512U);
    expect_good(2U);
    EXPECT_EQ(dev.pending_status(), 0U);

    // Aborting a tag that does not exist still completes.
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x101U, uasp::k_tmf_abort_task, 0x55U)), error::ok);
    expect_response(0x101U, uasp::k_rc_tmf_complete);
}

TEST_F(uasp_engine_test, logical_unit_reset_cancels_only_that_lun)
{
    ram_store second_store{};
    scsi_block_device second{second_store};
    const std::array<scsi_block_device*, 2U> luns{&scsi, &second};
    uasp::uasp_device multi{luns};
    ASSERT_EQ(multi.lun_count(), 2U);

    ASSERT_EQ(multi.feed_command_iu(command(1U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)), 0U)),
              error::ok);
    ASSERT_EQ(multi.feed_command_iu(command(2U, to_vec(cdb10(msc::k_scsi_write_10, 0U, 1U)), 0U)),
              error::ok);
    ASSERT_EQ(multi.feed_command_iu(command(3U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)), 1U)),
              error::ok);
    ASSERT_EQ(multi.feed_command_iu(task_mgmt(0x200U, uasp::k_tmf_logical_unit_reset, 0U, 0U)),
              error::ok);
    EXPECT_FALSE(multi.tag_active(1U));
    EXPECT_FALSE(multi.tag_active(2U));
    EXPECT_TRUE(multi.tag_active(3U));
    EXPECT_EQ(multi.active_tags(), 1U);

    std::array<uint8_t, 34U> wire{};
    const result<size_t> first = multi.pull_status_iu(wire);
    ASSERT_TRUE(first);
    EXPECT_EQ(wire[0], static_cast<uint8_t>(uasp::iu_id::read_ready));
    EXPECT_EQ(wire[3], 3U);
    const result<size_t> second_iu = multi.pull_status_iu(wire);
    ASSERT_TRUE(second_iu);
    EXPECT_EQ(wire[0], static_cast<uint8_t>(uasp::iu_id::response));
    EXPECT_EQ(wire[7], uasp::k_rc_tmf_complete);

    // LUN 1 data still streams from its own store.
    second_store.data[0] = 0xABU;
    std::array<uint8_t, 512U> block{};
    ASSERT_EQ(multi.pull_data_in(3U, block).value_or(0U), 512U);
    EXPECT_EQ(block[0], 0xABU);
}

TEST_F(uasp_engine_test, abort_task_set_and_i_t_nexus_reset)
{
    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x10U, uasp::k_tmf_abort_task_set, 0U)), error::ok);
    EXPECT_EQ(dev.active_tags(), 0U);
    expect_response(0x10U, uasp::k_rc_tmf_complete);

    ASSERT_EQ(dev.feed_command_iu(command(2U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x11U, uasp::k_tmf_i_t_nexus_reset, 0U)), error::ok);
    EXPECT_EQ(dev.active_tags(), 0U);
    expect_response(0x11U, uasp::k_rc_tmf_complete);
}

TEST_F(uasp_engine_test, query_task_reports_active_state)
{
    ASSERT_EQ(dev.feed_command_iu(command(4U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    expect_ready(uasp::iu_id::read_ready, 4U);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x40U, uasp::k_tmf_query_task, 4U)), error::ok);
    expect_response(0x40U, uasp::k_rc_tmf_succeeded);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x41U, uasp::k_tmf_query_task, 5U)), error::ok);
    expect_response(0x41U, uasp::k_rc_tmf_complete);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x42U, uasp::k_tmf_query_task_set, 0U)), error::ok);
    expect_response(0x42U, uasp::k_rc_tmf_succeeded);
    EXPECT_TRUE(dev.tag_active(4U)); // Queries have no side effects.

    std::array<uint8_t, 512U> block{};
    ASSERT_EQ(dev.pull_data_in(4U, block).value_or(0U), 512U);
    expect_good(4U);
    ASSERT_EQ(dev.feed_command_iu(task_mgmt(0x43U, uasp::k_tmf_query_task, 4U)), error::ok);
    expect_response(0x43U, uasp::k_rc_tmf_complete);
}

TEST_F(uasp_engine_test, unsupported_task_management_functions)
{
    const std::array<uint8_t, 3U> functions{uasp::k_tmf_clear_aca, uasp::k_tmf_query_async_event,
                                            0x77U};
    uint16_t tag = 0x80U;
    for (const uint8_t function : functions)
    {
        ASSERT_EQ(dev.feed_command_iu(task_mgmt(tag, function, 0U)), error::ok);
        expect_response(tag, uasp::k_rc_tmf_not_supported);
        ++tag;
    }
}

// ── engine: lifecycle ────────────────────────────────────────

TEST_F(uasp_engine_test, bus_reset_clears_tags_and_status_queue)
{
    ASSERT_EQ(dev.feed_command_iu(command(1U, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
              error::ok);
    ASSERT_EQ(dev.feed_command_iu(command(2U, to_vec(cdb6(msc::k_scsi_test_unit_ready)))),
              error::ok);
    EXPECT_EQ(dev.pending_status(), 2U);
    dev.on_bus_reset();
    EXPECT_EQ(dev.active_tags(), 0U);
    EXPECT_EQ(dev.pending_status(), 0U);
    std::array<uint8_t, 512U> block{};
    EXPECT_EQ(dev.pull_data_in(1U, block).err(), error::not_found);

    // The full tag table and queue are usable again.
    for (uint16_t tag = 1U; tag <= uasp::uasp_device::k_max_tags; ++tag)
    {
        ASSERT_EQ(dev.feed_command_iu(command(tag, to_vec(cdb10(msc::k_scsi_read_10, 0U, 1U)))),
                  error::ok);
    }
    EXPECT_EQ(dev.active_tags(), uasp::uasp_device::k_max_tags);
}
