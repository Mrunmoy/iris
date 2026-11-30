// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_bot_device.cpp
/// @brief BOT device class requests and thin-diagonal transfers (USB-BOT-001..003).

#include "iris/class/msc/bot.hpp"
#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

using iris::core::error;
using iris::msc::block_store;
using iris::msc::bot_device;
using iris::msc::bot_endpoint_control;
using iris::msc::cbw;
using iris::msc::csw;
using iris::msc::csw_status;
using iris::msc::k_bot_bm_request_type_in;
using iris::msc::k_bot_bm_request_type_out;
using iris::msc::k_bot_request_get_max_lun;
using iris::msc::k_bot_request_reset;
using iris::msc::k_cbw_signature;
using iris::msc::k_csw_size;
using iris::msc::k_scsi_inquiry;
using iris::msc::k_scsi_test_unit_ready;
using iris::msc::scsi_block_device;
using iris::usb::setup_packet;

namespace
{

class ram_store final : public block_store
{
public:
    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return 8U;
    }
    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return 512U;
    }
    [[nodiscard]] error read_blocks(uint32_t, uint32_t, std::span<uint8_t>) noexcept override
    {
        return error::ok;
    }
    [[nodiscard]] error write_blocks(uint32_t, uint32_t, std::span<const uint8_t>) noexcept override
    {
        return error::ok;
    }
};

class fake_eps final : public bot_endpoint_control
{
public:
    [[nodiscard]] error halt_bulk_in() noexcept override
    {
        ++halt_in;
        return error::ok;
    }
    [[nodiscard]] error halt_bulk_out() noexcept override
    {
        ++halt_out;
        return error::ok;
    }
    [[nodiscard]] error clear_bulk_in() noexcept override
    {
        return error::ok;
    }
    [[nodiscard]] error clear_bulk_out() noexcept override
    {
        return error::ok;
    }
    int halt_in{0};
    int halt_out{0};
};

} // namespace

class bot_device_test : public ::testing::Test
{
protected:
    ram_store store{};
    scsi_block_device scsi{store};
    fake_eps eps{};
    bot_device bot{scsi, eps, 0U, 0U};
};

TEST_F(bot_device_test, get_max_lun_and_reset)
{
    setup_packet setup{k_bot_bm_request_type_in, k_bot_request_get_max_lun, 0U, 0U, 1U};
    std::array<uint8_t, 1U> lun{};
    const auto got = bot.handle_request(setup, lun);
    ASSERT_TRUE(got.has_value());
    EXPECT_EQ(got.value(), 1U);
    EXPECT_EQ(lun[0], 0U);

    setup = {k_bot_bm_request_type_out, k_bot_request_reset, 0U, 0U, 0U};
    const auto reset = bot.handle_request(setup, {});
    ASSERT_TRUE(reset.has_value());
}

TEST_F(bot_device_test, hn_dn_test_unit_ready)
{
    // USB-BOT-003 thin diagonal Hn/Dn.
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x10U;
    command.d_cbw_data_transfer_length = 0U;
    command.bm_cbw_flags = 0U;
    command.b_cbw_lun = 0U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = k_scsi_test_unit_ready;
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    ASSERT_TRUE(bot.expecting_csw());
    std::array<uint8_t, 13U> status{};
    const auto n = bot.pull_bulk_in(status);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), k_csw_size);
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().d_csw_tag, 0x10U);
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::passed);
}

TEST_F(bot_device_test, hi_di_inquiry)
{
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x20U;
    command.d_cbw_data_transfer_length = 36U;
    command.bm_cbw_flags = 0x80U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = k_scsi_inquiry;
    command.cbwcb[4] = 36U;
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    std::array<uint8_t, 36U> data{};
    const auto n = bot.pull_bulk_in(data);
    ASSERT_TRUE(n.has_value());
    EXPECT_EQ(n.value(), 36U);
    std::array<uint8_t, 13U> status{};
    const auto csw_n = bot.pull_bulk_in(status);
    ASSERT_TRUE(csw_n.has_value());
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::passed);
}

TEST_F(bot_device_test, invalid_cbw_requires_reset)
{
    std::array<uint8_t, 31U> bad{};
    bad.fill(0U); // bad signature
    EXPECT_EQ(bot.feed_bulk_out(bad), error::malformed);
    EXPECT_TRUE(bot.needs_reset());
    EXPECT_GT(eps.halt_in, 0);
    EXPECT_GT(eps.halt_out, 0);
}

TEST_F(bot_device_test, hn_di_phase_error)
{
    // Case (2): host expects none, device INQUIRY wants Di → phase error.
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x30U;
    command.d_cbw_data_transfer_length = 0U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = k_scsi_inquiry;
    command.cbwcb[4] = 36U;
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    std::array<uint8_t, 13U> status{};
    const auto n = bot.pull_bulk_in(status);
    ASSERT_TRUE(n.has_value());
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::phase_error);
}

TEST_F(bot_device_test, hi_dn_passed_with_residue)
{
    // Case (4): host expects IN, TEST UNIT READY is Dn → passed + residue, stall IN.
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x40U;
    command.d_cbw_data_transfer_length = 16U;
    command.bm_cbw_flags = 0x80U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = k_scsi_test_unit_ready;
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    EXPECT_GT(eps.halt_in, 0);
    std::array<uint8_t, 13U> status{};
    const auto n = bot.pull_bulk_in(status);
    ASSERT_TRUE(n.has_value());
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::passed);
    EXPECT_EQ(decoded.value().d_csw_data_residue, 16U);
}

TEST_F(bot_device_test, ho_do_write)
{
    // Case (12): thin diagonal Ho = Do for WRITE(10) of one block.
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x50U;
    command.d_cbw_data_transfer_length = 512U;
    command.bm_cbw_flags = 0x00U;
    command.b_cbw_cb_length = 10U;
    command.cbwcb[0] = iris::msc::k_scsi_write_10;
    command.cbwcb[8] = 1U; // 1 block
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    std::array<uint8_t, 512U> payload{};
    payload.fill(0x5AU);
    ASSERT_EQ(bot.feed_bulk_out(payload), error::ok);
    std::array<uint8_t, 13U> status{};
    const auto n = bot.pull_bulk_in(status);
    ASSERT_TRUE(n.has_value());
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::passed);
    EXPECT_EQ(decoded.value().d_csw_data_residue, 0U);
}

TEST_F(bot_device_test, ho_di_phase_error)
{
    // Case (10): host expects Out, INQUIRY wants In → phase error.
    cbw command{};
    command.d_cbw_signature = k_cbw_signature;
    command.d_cbw_tag = 0x60U;
    command.d_cbw_data_transfer_length = 36U;
    command.bm_cbw_flags = 0x00U;
    command.b_cbw_cb_length = 6U;
    command.cbwcb[0] = k_scsi_inquiry;
    command.cbwcb[4] = 36U;
    std::array<uint8_t, 31U> wire{};
    ASSERT_EQ(command.encode(wire), error::ok);
    ASSERT_EQ(bot.feed_bulk_out(wire), error::ok);
    EXPECT_GT(eps.halt_out, 0);
    std::array<uint8_t, 13U> status{};
    const auto n = bot.pull_bulk_in(status);
    ASSERT_TRUE(n.has_value());
    const auto decoded = csw::decode(status);
    ASSERT_TRUE(decoded.has_value());
    EXPECT_EQ(decoded.value().b_csw_status, csw_status::phase_error);
}
