// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_dwc2_channel.cpp
/// @brief DWC2 host-channel programming over fake MMIO.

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
    cfg.data_pid = 0U;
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
