// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_bot_device.cpp
/// @brief BOT device class requests, thirteen-case matrix, streaming, and Reset Recovery
///        (USB-BOT-001..003).
/// @note Spec: USB-MSC-BOT-1.0 §3.1–§3.2, §5.3.4, §6.2, §6.6.1, §6.7 (Table 6.1).

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"
#include "msc_test_support.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

using iris::core::error;
using iris::core::result;
using iris::msc::bot_device;
using iris::msc::cbw;
using iris::msc::csw;
using iris::msc::csw_status;
using iris::msc::k_bot_bm_request_type_in;
using iris::msc::k_bot_bm_request_type_out;
using iris::msc::k_bot_request_get_max_lun;
using iris::msc::k_bot_request_reset;
using iris::msc::k_cbw_signature;
using iris::msc::k_csw_size;
using iris::msc::scsi_block_device;
using iris::msc::test::cdb10;
using iris::msc::test::cdb6;
using iris::msc::test::fake_endpoints;
using iris::msc::test::ram_store;
using iris::usb::endpoint_address;
using iris::usb::setup_packet;
namespace msc = iris::msc;

using bot_state = bot_device::bot_state;

namespace
{

constexpr uint8_t k_dir_in = 0x80U;
constexpr uint8_t k_dir_out = 0x00U;
const endpoint_address k_bulk_in{0x81U};
const endpoint_address k_bulk_out{0x02U};

std::array<uint8_t, 31U> make_cbw(const uint32_t tag, const uint32_t length, const uint8_t flags,
                                  const std::span<const uint8_t> cdb, const uint8_t lun = 0U)
{
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = tag;
    command.d_cbw_data_transfer_length = length;
    command.bm_cbw_flags = flags;
    command.b_cbw_lun = lun;
    command.b_cbw_cb_length = static_cast<uint8_t>(cdb.size());
    for (size_t i = 0U; i < cdb.size(); ++i)
    {
        command.cbwcb[i] = cdb[i];
    }
    std::array<uint8_t, 31U> wire{};
    EXPECT_EQ(command.encode(wire), error::ok);
    return wire;
}

std::vector<uint8_t> pattern(const size_t length, const uint8_t seed)
{
    std::vector<uint8_t> out(length);
    for (size_t i = 0U; i < length; ++i)
    {
        out[i] = static_cast<uint8_t>(seed + (i * 13U) + (i >> 9U));
    }
    return out;
}

} // namespace

class bot_device_test : public ::testing::Test
{
protected:
    /// Pull the CSW, acknowledge it, and decode it.
    csw take_csw()
    {
        std::array<uint8_t, 13U> wire{};
        const result<size_t> n = bot.pull_bulk_in(wire);
        EXPECT_TRUE(n.has_value());
        if (!n.has_value())
        {
            return csw{};
        }
        EXPECT_EQ(n.value(), k_csw_size);
        EXPECT_EQ(bot.on_csw_sent(), error::ok);
        const result<csw> decoded = csw::decode(wire);
        EXPECT_TRUE(decoded.has_value());
        return decoded.has_value() ? decoded.value() : csw{};
    }

    /// Pull Di bytes in chunks of @p chunk until the device leaves the data phase.
    std::vector<uint8_t> take_data(const size_t chunk)
    {
        std::vector<uint8_t> got;
        std::vector<uint8_t> buf(chunk);
        for (int guard = 0; guard < 1024 && bot.state() == bot_state::data_in; ++guard)
        {
            const result<size_t> n = bot.pull_bulk_in(buf);
            EXPECT_TRUE(n.has_value());
            if (!n.has_value())
            {
                break;
            }
            got.insert(got.end(), buf.begin(), buf.begin() + static_cast<long>(n.value()));
            EXPECT_EQ(bot.on_data_in_sent(n.value()), error::ok);
        }
        return got;
    }

    /// Feed @p bytes as Bulk-OUT packets of @p packet bytes.
    void feed_packets(const std::span<const uint8_t> bytes, const size_t packet)
    {
        for (size_t pos = 0U; pos < bytes.size(); pos += packet)
        {
            const size_t n = (bytes.size() - pos) < packet ? (bytes.size() - pos) : packet;
            ASSERT_EQ(bot.feed_bulk_out(bytes.subspan(pos, n)), error::ok) << "offset " << pos;
        }
    }

    void clear_in()
    {
        bot.on_endpoint_halt_cleared(k_bulk_in);
    }

    void clear_out()
    {
        bot.on_endpoint_halt_cleared(k_bulk_out);
    }

    void send_reset()
    {
        const setup_packet setup{k_bot_bm_request_type_out, k_bot_request_reset, 0U, 0U, 0U};
        const result<size_t> got = bot.handle_request(setup, {});
        ASSERT_TRUE(got.has_value());
    }

    void expect_csw(const csw& status, const uint32_t tag, const csw_status code,
                    const uint32_t residue)
    {
        EXPECT_EQ(status.d_csw_signature, msc::k_csw_signature);
        EXPECT_EQ(status.d_csw_tag, tag);
        EXPECT_EQ(status.b_csw_status, code);
        EXPECT_EQ(status.d_csw_data_residue, residue);
    }

    ram_store store{};
    scsi_block_device scsi{store};
    fake_endpoints eps{};
    bot_device bot{scsi, eps, 0U};
};

// ── class requests ───────────────────────────────────────────

TEST_F(bot_device_test, get_max_lun_and_reset)
{
    setup_packet setup{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 0U, 1U};
    std::array<uint8_t, 1U> lun{0xEEU};
    const result<size_t> got = bot.handle_request(setup, lun);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(got.value(), 1U);
    EXPECT_EQ(lun[0], 0U);

    setup = {k_bot_bm_request_type_out, k_bot_request_reset, 0U, 0U, 0U};
    const result<size_t> reset = bot.handle_request(setup, {});
    ASSERT_TRUE(reset.has_value());
    EXPECT_EQ(reset.value(), 0U);
}

TEST_F(bot_device_test, class_requests_require_full_16_bit_interface_index)
{
    std::array<uint8_t, 1U> lun{};
    // wIndex low byte matches interface 0 but the high byte is non-zero.
    const setup_packet max_lun{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 0x0100U,
                               1U};
    EXPECT_EQ(bot.handle_request(max_lun, lun).err(), error::unsupported);
    const setup_packet reset{k_bot_bm_request_type_out, k_bot_request_reset, 0U, 0x0100U, 0U};
    EXPECT_EQ(bot.handle_request(reset, {}).err(), error::unsupported);
    // Other malformed fields.
    const setup_packet bad_value{k_bot_bm_request_type_out, k_bot_request_reset, 1U, 0U, 0U};
    EXPECT_EQ(bot.handle_request(bad_value, {}).err(), error::unsupported);
    const setup_packet bad_length{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 0U, 2U};
    EXPECT_EQ(bot.handle_request(bad_length, lun).err(), error::unsupported);
    const setup_packet other_if{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 1U, 1U};
    EXPECT_EQ(bot.handle_request(other_if, lun).err(), error::unsupported);
}

TEST_F(bot_device_test, multi_lun_routes_to_independent_engines)
{
    ram_store second_store{8U, 512U};
    scsi_block_device second{second_store};
    const std::array<scsi_block_device*, 2U> luns{&scsi, &second};
    bot_device multi{luns, eps, 0U};
    EXPECT_EQ(multi.lun_count(), 2U);

    const setup_packet setup{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 0U, 1U};
    std::array<uint8_t, 1U> lun{};
    const result<size_t> got = multi.handle_request(setup, lun);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(lun[0], 1U);

    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(multi.feed_bulk_out(make_cbw(1U, 512U, k_dir_out, wr, 1U)), error::ok);
    const std::vector<uint8_t> payload = pattern(512U, 0x40U);
    ASSERT_EQ(multi.feed_bulk_out(payload), error::ok);
    EXPECT_EQ(second_store.write_calls, 1);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(second_store.data[0], payload[0]);

    std::array<uint8_t, 13U> wire{};
    ASSERT_TRUE(multi.pull_bulk_in(wire).has_value());
    ASSERT_EQ(multi.on_csw_sent(), error::ok);

    // LUN 2 does not exist (§3.2) → non-meaningful CBW.
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    EXPECT_EQ(multi.feed_bulk_out(make_cbw(2U, 0U, k_dir_out, tur, 2U)), error::malformed);
    EXPECT_TRUE(multi.needs_reset());
}

// ── Hn: cases 1–3 (§6.7.1) ───────────────────────────────────

TEST_F(bot_device_test, case_01_hn_eq_dn)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x10U, 0U, k_dir_out, tur)), error::ok);
    ASSERT_TRUE(bot.expecting_csw());
    expect_csw(take_csw(), 0x10U, csw_status::passed, 0U);
    EXPECT_EQ(eps.halt_in, 0);
    EXPECT_EQ(eps.halt_out, 0);
    EXPECT_EQ(bot.state(), bot_state::idle);
}

TEST_F(bot_device_test, case_01_hn_eq_dn_command_failed)
{
    store.present = false;
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x11U, 0U, k_dir_in, tur)), error::ok);
    expect_csw(take_csw(), 0x11U, csw_status::failed, 0U);
    EXPECT_EQ(scsi.sense_key(), msc::k_sense_key_not_ready);
}

TEST_F(bot_device_test, case_02_hn_lt_di)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x20U, 0U, k_dir_out, inq)), error::ok);
    expect_csw(take_csw(), 0x20U, csw_status::phase_error, 0U);
    EXPECT_EQ(eps.halt_in, 0);
    EXPECT_EQ(eps.halt_out, 0);
}

TEST_F(bot_device_test, case_03_hn_lt_do_does_not_write)
{
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x30U, 0U, k_dir_out, wr)), error::ok);
    expect_csw(take_csw(), 0x30U, csw_status::phase_error, 0U);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.data, std::vector<uint8_t>(16U * 512U, 0U));
}

// ── Hi: cases 4–8 (§6.7.2) ───────────────────────────────────

TEST_F(bot_device_test, case_04_hi_gt_dn)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x40U, 16U, k_dir_in, tur)), error::ok);
    EXPECT_EQ(eps.halt_in, 1);
    EXPECT_EQ(eps.halt_out, 0);
    std::array<uint8_t, 13U> wire{};
    EXPECT_EQ(bot.pull_bulk_in(wire).err(), error::stall); // CSW waits for the host clear.
    clear_in();
    expect_csw(take_csw(), 0x40U, csw_status::passed, 16U);
}

TEST_F(bot_device_test, case_05_hi_gt_di)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x50U, 64U, k_dir_in, inq)), error::ok);
    std::array<uint8_t, 64U> data{};
    const result<size_t> n = bot.pull_bulk_in(data);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 36U);
    EXPECT_EQ(eps.halt_in, 0); // No STALL until the short data has gone out.
    ASSERT_EQ(bot.on_data_in_sent(n.value()), error::ok);
    EXPECT_EQ(eps.halt_in, 1);
    clear_in();
    expect_csw(take_csw(), 0x50U, csw_status::passed, 28U);
}

TEST_F(bot_device_test, case_06_hi_eq_di)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x60U, 36U, k_dir_in, inq)), error::ok);
    const std::vector<uint8_t> data = take_data(64U);
    ASSERT_EQ(data.size(), 36U);
    EXPECT_EQ(data[16], static_cast<uint8_t>('V'));
    EXPECT_EQ(data[31], static_cast<uint8_t>(' '));
    EXPECT_EQ(eps.halt_in, 0);
    expect_csw(take_csw(), 0x60U, csw_status::passed, 0U);
}

TEST_F(bot_device_test, case_06_read_failure_reports_residue)
{
    store.read_error = error::io_error;
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 2U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x61U, 1024U, k_dir_in, rd)), error::ok);
    std::array<uint8_t, 512U> buf{};
    EXPECT_EQ(bot.pull_bulk_in(buf).err(), error::stall);
    EXPECT_EQ(eps.halt_in, 1);
    clear_in();
    expect_csw(take_csw(), 0x61U, csw_status::failed, 1024U);
    EXPECT_EQ(scsi.sense_key(), msc::k_sense_key_medium_error);
}

TEST_F(bot_device_test, case_07_hi_lt_di)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x70U, 18U, k_dir_in, inq)), error::ok);
    EXPECT_EQ(eps.halt_in, 1);
    std::array<uint8_t, 64U> buf{};
    EXPECT_EQ(bot.pull_bulk_in(buf).err(), error::stall);
    clear_in();
    expect_csw(take_csw(), 0x70U, csw_status::phase_error, 18U);

    // READ(10) of 2 blocks against a 1-block host buffer never touches storage.
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 2U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x71U, 512U, k_dir_in, rd)), error::ok);
    clear_in();
    expect_csw(take_csw(), 0x71U, csw_status::phase_error, 512U);
    EXPECT_EQ(store.read_calls, 0);
}

TEST_F(bot_device_test, case_08_hi_ne_do_does_not_write)
{
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x80U, 512U, k_dir_in, wr)), error::ok);
    EXPECT_EQ(eps.halt_in, 1);
    EXPECT_EQ(eps.halt_out, 0);
    clear_in();
    expect_csw(take_csw(), 0x80U, csw_status::phase_error, 512U);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.data, std::vector<uint8_t>(16U * 512U, 0U));
}

// ── Ho: cases 9–13 (§6.7.3) ──────────────────────────────────

TEST_F(bot_device_test, case_09_ho_gt_dn)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x90U, 16U, k_dir_out, tur)), error::ok);
    EXPECT_EQ(eps.halt_out, 1);
    EXPECT_EQ(eps.halt_in, 0);
    // Data the host had queued is discarded while Bulk-OUT is halted.
    const std::array<uint8_t, 16U> junk{};
    EXPECT_EQ(bot.feed_bulk_out(junk), error::stall);
    clear_out();
    expect_csw(take_csw(), 0x90U, csw_status::passed, 16U);
}

TEST_F(bot_device_test, case_10_ho_ne_di)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xA0U, 36U, k_dir_out, inq)), error::ok);
    EXPECT_EQ(eps.halt_out, 1);
    EXPECT_EQ(eps.halt_in, 0);
    clear_out();
    expect_csw(take_csw(), 0xA0U, csw_status::phase_error, 36U);
}

TEST_F(bot_device_test, case_11_ho_gt_do)
{
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 3U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xB0U, 1024U, k_dir_out, wr)), error::ok);
    const std::vector<uint8_t> payload = pattern(512U, 0x11U);
    ASSERT_EQ(bot.feed_bulk_out(payload), error::ok);
    EXPECT_EQ(eps.halt_out, 1); // Host still has 512 bytes to send.
    EXPECT_EQ(store.write_calls, 1);
    for (size_t i = 0U; i < payload.size(); ++i)
    {
        ASSERT_EQ(store.data[(3U * 512U) + i], payload[i]);
    }
    clear_out();
    expect_csw(take_csw(), 0xB0U, csw_status::passed, 512U);
}

TEST_F(bot_device_test, case_12_ho_eq_do)
{
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xC0U, 512U, k_dir_out, wr)), error::ok);
    const std::vector<uint8_t> payload = pattern(512U, 0x5AU);
    feed_packets(payload, 64U);
    EXPECT_EQ(eps.halt_out, 0);
    EXPECT_EQ(eps.halt_in, 0);
    expect_csw(take_csw(), 0xC0U, csw_status::passed, 0U);
    EXPECT_TRUE(std::equal(payload.begin(), payload.end(), store.data.begin()));
}

TEST_F(bot_device_test, case_12_failed_write_reports_full_residue)
{
    store.write_error = error::io_error;
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xC1U, 512U, k_dir_out, wr)), error::ok);
    const std::vector<uint8_t> payload = pattern(512U, 0x77U);
    ASSERT_EQ(bot.feed_bulk_out(payload), error::ok);
    expect_csw(take_csw(), 0xC1U, csw_status::failed, 512U);
    EXPECT_EQ(scsi.sense_key(), msc::k_sense_key_medium_error);
    EXPECT_EQ(scsi.asc(), msc::k_asc_write_error);
}

TEST_F(bot_device_test, case_12_failure_mid_stream_stalls_and_counts_processed)
{
    // Two 512-byte chunks; the second write fails after the first succeeded.
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 4U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xC2U, 2048U, k_dir_out, wr)), error::ok);
    const std::vector<uint8_t> payload = pattern(2048U, 0x01U);
    ASSERT_EQ(bot.feed_bulk_out(std::span<const uint8_t>{payload}.first(512U)), error::ok);
    store.write_error = error::io_error;
    ASSERT_EQ(bot.feed_bulk_out(std::span<const uint8_t>{payload}.subspan(512U, 512U)), error::ok);
    EXPECT_EQ(eps.halt_out, 1); // Ended early: 1024 bytes still pending from the host.
    clear_out();
    expect_csw(take_csw(), 0xC2U, csw_status::failed, 1536U);
}

TEST_F(bot_device_test, case_13_ho_lt_do_does_not_write)
{
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 2U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xD0U, 512U, k_dir_out, wr)), error::ok);
    EXPECT_EQ(eps.halt_out, 1);
    const std::vector<uint8_t> payload = pattern(512U, 0x99U);
    EXPECT_EQ(bot.feed_bulk_out(payload), error::stall);
    clear_out();
    expect_csw(take_csw(), 0xD0U, csw_status::phase_error, 512U);
    EXPECT_EQ(store.write_calls, 0);
    EXPECT_EQ(store.data, std::vector<uint8_t>(16U * 512U, 0U));
}

TEST_F(bot_device_test, write_protected_write_is_case_9_failed)
{
    store.write_protected = true;
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0xD1U, 512U, k_dir_out, wr)), error::ok);
    EXPECT_EQ(eps.halt_out, 1);
    clear_out();
    expect_csw(take_csw(), 0xD1U, csw_status::failed, 512U);
    EXPECT_EQ(scsi.sense_key(), msc::k_sense_key_data_protect);
    EXPECT_EQ(scsi.asc(), msc::k_asc_write_protected);
    EXPECT_EQ(store.write_calls, 0);
}

// ── multi-block streaming ────────────────────────────────────

TEST_F(bot_device_test, multi_block_write_then_read_4_blocks)
{
    const std::vector<uint8_t> payload = pattern(2048U, 0x21U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 2U, 4U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x100U, 2048U, k_dir_out, wr)), error::ok);
    feed_packets(payload, 64U);
    expect_csw(take_csw(), 0x100U, csw_status::passed, 0U);
    EXPECT_EQ(store.write_calls, 4);
    EXPECT_TRUE(std::equal(payload.begin(), payload.end(), store.data.begin() + (2 * 512)));

    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 2U, 4U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x101U, 2048U, k_dir_in, rd)), error::ok);
    const std::vector<uint8_t> readback = take_data(512U);
    EXPECT_EQ(readback, payload);
    expect_csw(take_csw(), 0x101U, csw_status::passed, 0U);
    EXPECT_EQ(eps.halt_in, 0);
    EXPECT_EQ(eps.halt_out, 0);
}

TEST_F(bot_device_test, multi_block_8_blocks_large_packets)
{
    const std::vector<uint8_t> payload = pattern(4096U, 0x33U);
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 8U, 8U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x110U, 4096U, k_dir_out, wr)), error::ok);
    // A single oversized feed still streams through the 512-byte staging buffer.
    ASSERT_EQ(bot.feed_bulk_out(payload), error::ok);
    expect_csw(take_csw(), 0x110U, csw_status::passed, 0U);
    EXPECT_TRUE(std::equal(payload.begin(), payload.end(), store.data.begin() + (8 * 512)));

    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 8U, 8U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x111U, 4096U, k_dir_in, rd)), error::ok);
    const std::vector<uint8_t> readback = take_data(4096U);
    EXPECT_EQ(readback, payload);
    expect_csw(take_csw(), 0x111U, csw_status::passed, 0U);
}

TEST_F(bot_device_test, read_chunk_needs_block_sized_buffer)
{
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 2U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x120U, 1024U, k_dir_in, rd)), error::ok);
    std::array<uint8_t, 100U> tiny{};
    EXPECT_EQ(bot.pull_bulk_in(tiny).err(), error::invalid_length);
    std::array<uint8_t, 700U> odd{};
    const result<size_t> n = bot.pull_bulk_in(odd);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 512U); // Rounded down to whole blocks.
}

// ── completion-aware lifecycle ───────────────────────────────

TEST_F(bot_device_test, unacknowledged_payloads_block_progress)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x130U, 36U, k_dir_in, inq)), error::ok);
    std::array<uint8_t, 64U> buf{};
    ASSERT_TRUE(bot.pull_bulk_in(buf).has_value());
    EXPECT_EQ(bot.pull_bulk_in(buf).err(), error::busy);
    EXPECT_EQ(bot.on_csw_sent(), error::invalid_state);
    ASSERT_EQ(bot.on_data_in_sent(36U), error::ok);
    ASSERT_TRUE(bot.pull_bulk_in(buf).has_value());
    EXPECT_EQ(bot.state(), bot_state::csw_in_flight);
    EXPECT_EQ(bot.pull_bulk_in(buf).err(), error::busy);
    ASSERT_EQ(bot.on_csw_sent(), error::ok);
    EXPECT_EQ(bot.state(), bot_state::idle);
}

TEST_F(bot_device_test, transfer_complete_events_drive_in_pipe)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(0x140U, 36U, k_dir_in, inq)), error::ok);
    std::array<uint8_t, 64U> buf{};
    ASSERT_TRUE(bot.pull_bulk_in(buf).has_value());
    iris::pal::dcd_event event{};
    event.type = iris::pal::dcd_event_type::transfer_complete;
    event.endpoint = k_bulk_in;
    event.status = iris::pal::transfer_status::completed;
    event.actual_length = 36U;
    bot.on_transfer_complete(event);
    EXPECT_EQ(bot.state(), bot_state::status);
    ASSERT_TRUE(bot.pull_bulk_in(buf).has_value());
    event.actual_length = 13U;
    bot.on_transfer_complete(event);
    EXPECT_EQ(bot.state(), bot_state::idle);
    EXPECT_EQ(bot.last_error(), error::ok);
}

TEST_F(bot_device_test, next_cbw_implies_csw_completion)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(1U, 0U, k_dir_out, tur)), error::ok);
    std::array<uint8_t, 13U> wire{};
    ASSERT_TRUE(bot.pull_bulk_in(wire).has_value());
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(2U, 0U, k_dir_out, tur)), error::ok);
    expect_csw(take_csw(), 2U, csw_status::passed, 0U);
}

TEST_F(bot_device_test, bus_reset_and_configuration_abort_command)
{
    const std::array<uint8_t, 10U> rd = cdb10(msc::k_scsi_read_10, 0U, 1U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(1U, 1024U, k_dir_in, rd)), error::ok);
    bot.on_bus_reset();
    EXPECT_EQ(bot.state(), bot_state::idle);

    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(2U, 8U, k_dir_out, tur)), error::ok);
    EXPECT_TRUE(bot.bulk_out_halted());
    bot.on_configuration_changed(1U);
    EXPECT_EQ(bot.state(), bot_state::idle);
    EXPECT_FALSE(bot.bulk_out_halted());
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(3U, 0U, k_dir_out, tur)), error::ok);
    expect_csw(take_csw(), 3U, csw_status::passed, 0U);
}

// ── halt failures ────────────────────────────────────────────

TEST_F(bot_device_test, halt_failure_is_propagated_not_ignored)
{
    eps.halt_in_result = error::io_error;
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    EXPECT_EQ(bot.feed_bulk_out(make_cbw(1U, 16U, k_dir_in, tur)), error::io_error);
    EXPECT_FALSE(bot.expecting_csw());
    EXPECT_TRUE(bot.needs_reset());
    EXPECT_FALSE(bot.bulk_in_halted());
    EXPECT_EQ(bot.last_error(), error::io_error);
}

TEST_F(bot_device_test, halt_out_failure_is_propagated)
{
    eps.halt_out_result = error::io_error;
    const std::array<uint8_t, 10U> wr = cdb10(msc::k_scsi_write_10, 0U, 2U);
    EXPECT_EQ(bot.feed_bulk_out(make_cbw(1U, 512U, k_dir_out, wr)), error::io_error);
    EXPECT_TRUE(bot.needs_reset());
    EXPECT_EQ(store.write_calls, 0);
}

// ── invalid CBW and Reset Recovery (§5.3.4, §6.6.1) ──────────

TEST_F(bot_device_test, invalid_cbw_full_reset_recovery_sequence)
{
    const std::array<uint8_t, 31U> bad{}; // Signature 0.
    EXPECT_EQ(bot.feed_bulk_out(bad), error::malformed);
    EXPECT_EQ(bot.state(), bot_state::recovery_wait_reset);
    EXPECT_EQ(eps.halt_in, 1);
    EXPECT_EQ(eps.halt_out, 1);

    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    const std::array<uint8_t, 31U> good = make_cbw(7U, 0U, k_dir_out, tur);
    std::array<uint8_t, 13U> wire{};

    // Before the reset: CBWs are rejected and early clears are undone.
    EXPECT_EQ(bot.feed_bulk_out(good), error::stall);
    EXPECT_EQ(bot.pull_bulk_in(wire).err(), error::stall);
    clear_in();
    EXPECT_EQ(eps.halt_in, 2);
    EXPECT_EQ(bot.state(), bot_state::recovery_wait_reset);

    send_reset();
    EXPECT_EQ(bot.state(), bot_state::recovery_wait_halt_clear);
    EXPECT_EQ(bot.feed_bulk_out(good), error::stall);

    clear_in();
    EXPECT_EQ(bot.state(), bot_state::recovery_wait_halt_clear);
    EXPECT_EQ(bot.feed_bulk_out(good), error::stall);

    clear_out();
    EXPECT_EQ(bot.state(), bot_state::idle);
    EXPECT_FALSE(bot.needs_reset());
    ASSERT_EQ(bot.feed_bulk_out(good), error::ok);
    expect_csw(take_csw(), 7U, csw_status::passed, 0U);
}

TEST_F(bot_device_test, out_then_in_clear_order_also_completes_recovery)
{
    const std::array<uint8_t, 30U> short_cbw{};
    EXPECT_EQ(bot.feed_bulk_out(short_cbw), error::malformed);
    send_reset();
    clear_out();
    EXPECT_TRUE(bot.needs_reset());
    clear_in();
    EXPECT_FALSE(bot.needs_reset());
}

TEST_F(bot_device_test, non_meaningful_cbws_enter_recovery)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    std::vector<std::array<uint8_t, 31U>> cases;
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur, 1U); // LUN 1 absent.
        cases.push_back(w);
    }
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur);
        w[14] = 0U; // bCBWCBLength = 0.
        cases.push_back(w);
    }
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur);
        w[14] = 17U; // bCBWCBLength > 16.
        cases.push_back(w);
    }
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur);
        w[12] = 0x01U; // Reserved flag bit.
        cases.push_back(w);
    }
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur);
        w[13] = 0x10U; // Reserved LUN bits.
        cases.push_back(w);
    }
    {
        std::array<uint8_t, 31U> w = make_cbw(1U, 0U, k_dir_out, tur);
        w[0] = 0x00U; // Bad signature.
        cases.push_back(w);
    }
    for (size_t i = 0U; i < cases.size(); ++i)
    {
        bot.on_configuration_changed(1U);
        eps.halt_in = 0;
        eps.halt_out = 0;
        EXPECT_EQ(bot.feed_bulk_out(cases[i]), error::malformed) << "case " << i;
        EXPECT_EQ(bot.state(), bot_state::recovery_wait_reset) << "case " << i;
        EXPECT_EQ(eps.halt_in, 1) << "case " << i;
        EXPECT_EQ(eps.halt_out, 1) << "case " << i;
    }
}

TEST_F(bot_device_test, cbw_during_data_in_is_out_of_phase)
{
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(1U, 36U, k_dir_in, inq)), error::ok);
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    EXPECT_EQ(bot.feed_bulk_out(make_cbw(2U, 0U, k_dir_out, tur)), error::malformed);
    EXPECT_EQ(bot.state(), bot_state::recovery_wait_reset);
    EXPECT_EQ(eps.halt_in, 1);
    EXPECT_EQ(eps.halt_out, 1);
}

TEST_F(bot_device_test, cbw_while_csw_pending_is_out_of_phase)
{
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(1U, 0U, k_dir_out, tur)), error::ok);
    EXPECT_EQ(bot.feed_bulk_out(make_cbw(2U, 0U, k_dir_out, tur)), error::malformed);
    EXPECT_TRUE(bot.needs_reset());
}

TEST_F(bot_device_test, phase_error_recovery_preserves_then_clears_halts)
{
    // Case (7) halts IN; a Reset Recovery returns the transport to idle.
    const std::array<uint8_t, 6U> inq = cdb6(msc::k_scsi_inquiry, 36U);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(1U, 8U, k_dir_in, inq)), error::ok);
    clear_in();
    expect_csw(take_csw(), 1U, csw_status::phase_error, 8U);
    send_reset();
    clear_in();
    clear_out();
    const std::array<uint8_t, 6U> tur = cdb6(msc::k_scsi_test_unit_ready);
    ASSERT_EQ(bot.feed_bulk_out(make_cbw(2U, 0U, k_dir_out, tur)), error::ok);
    expect_csw(take_csw(), 2U, csw_status::passed, 0U);
}
