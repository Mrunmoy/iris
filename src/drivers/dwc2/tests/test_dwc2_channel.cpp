// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_dwc2_channel.cpp
/// @brief DWC2 host-channel programming over fake MMIO.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. See the module README.md.

#include "iris/core/error.hpp"
#include "iris/drivers/dwc2/dwc2_host_channel.hpp"
#include "iris/drivers/dwc2/dwc2_regs.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>

using iris::core::error;
using iris::drivers::dwc2::hcchar;
using iris::drivers::dwc2::hctsiz;
using iris::drivers::dwc2::host_channel_config;
using iris::drivers::dwc2::k_hcchar_chena;
using iris::drivers::dwc2::k_hcchar_epdir_in;
using iris::drivers::dwc2::program_host_channel;
using iris::usb::endpoint_address;
using iris::usb::transfer_type;

TEST(dwc2_channel, programs_bulk_in)
{
    std::array<uint32_t, 0x800U> regs{};
    host_channel_config cfg{};
    cfg.channel = 1U;
    cfg.device_address = 7U;
    cfg.endpoint = endpoint_address{0x81U};
    cfg.type = transfer_type::bulk;
    cfg.max_packet_size = 64U;
    cfg.transfer_length = 128U;
    cfg.data_pid = iris::drivers::dwc2::pid::data0;
    cfg.dma_address = 0x20000000U;
    ASSERT_EQ(program_host_channel(regs, cfg), error::ok);
    const uint32_t ch = regs[hcchar(1U) / 4U];
    EXPECT_NE(ch & k_hcchar_chena, 0U);
    EXPECT_NE(ch & k_hcchar_epdir_in, 0U);
    EXPECT_EQ(ch & 0x7FFU, 64U);
    const uint32_t tsiz = regs[hctsiz(1U) / 4U];
    EXPECT_EQ(tsiz & 0x7FFFFU, 128U);
    EXPECT_EQ((tsiz >> 19U) & 0x3FFU, 2U);
}

TEST(dwc2_channel, rejects_bad_config)
{
    std::array<uint32_t, 16U> regs{};
    host_channel_config cfg{};
    cfg.max_packet_size = 0U;
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
}

// ── register validation regressions ───────────────────────────
TEST(dwc2_channel, pid_encodings_zlp_and_limits)
{
    using iris::drivers::dwc2::pid;
    EXPECT_EQ(static_cast<uint8_t>(pid::data0), 0U);
    EXPECT_EQ(static_cast<uint8_t>(pid::data2), 1U);
    EXPECT_EQ(static_cast<uint8_t>(pid::data1), 2U);
    EXPECT_EQ(static_cast<uint8_t>(pid::setup_mdata), 3U);
    std::array<uint32_t, 0x800U> regs{};
    host_channel_config cfg{};
    cfg.max_packet_size = 64U;
    cfg.data_pid = pid::data1;
    ASSERT_EQ(program_host_channel(regs, cfg), error::ok);
    EXPECT_EQ((regs[hctsiz(0U) / 4U] >> 19U) & 0x3FFU, 1U);
    EXPECT_EQ(regs[hctsiz(0U) / 4U] >> 29U, 2U);
    cfg.device_address = 128U;
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
    cfg.device_address = 127U;
    cfg.max_packet_size = 2048U;
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
    cfg.max_packet_size = 1U;
    cfg.transfer_length = 1024U;
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
    cfg.max_packet_size = 2047U;
    cfg.transfer_length = 0x80000U;
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
    cfg.transfer_length = 0x7FFFFU;
    ASSERT_EQ(program_host_channel(regs, cfg), error::ok);
    cfg.endpoint = endpoint_address{0x71U};
    EXPECT_EQ(program_host_channel(regs, cfg), error::invalid_argument);
}

TEST(dwc2_channel, enables_only_after_size_and_dma)
{
    struct trace
    {
        std::array<uint32_t, 3U> offsets{};
        size_t count{0U};
    } observed;
    std::array<uint32_t, 0x800U> regs{};
    iris::drivers::dwc2::register_window window{
        regs, &observed,
        [](void* context, uint32_t offset, uint32_t) noexcept
        {
            trace& value = *static_cast<trace*>(context);
            if (value.count < value.offsets.size())
            {
                value.offsets[value.count++] = offset;
            }
        }};
    host_channel_config cfg{};
    cfg.max_packet_size = 64U;
    ASSERT_EQ(program_host_channel(window, cfg), error::ok);
    ASSERT_EQ(observed.count, 3U);
    EXPECT_EQ(observed.offsets[0], hctsiz(0U));
    EXPECT_EQ(observed.offsets[1], iris::drivers::dwc2::hcdma(0U));
    EXPECT_EQ(observed.offsets[2], hcchar(0U));
}
