// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_ehci_mmio.cpp
/// @brief Fake-MMIO EHCI doorbell / register access (USB-HC-001).

#include "iris/core/error.hpp"
#include "iris/drivers/chipidea/ehci_mmio.hpp"
#include "iris/drivers/chipidea/ehci_regs.hpp"

#include <gtest/gtest.h>

#include <array>

// ── implementation ───────────────────────────────────────────

using iris::core::error;
using iris::drivers::chipidea::ehci_mmio;
using iris::drivers::chipidea::k_usbcmd;
using iris::drivers::chipidea::k_usbcmd_async_enable;
using iris::drivers::chipidea::k_usbcmd_doorbell;

TEST(ehci_mmio, read_write_and_doorbell)
{
    std::array<uint32_t, 32U> regs{};
    ehci_mmio mmio{regs.data(), static_cast<uint32_t>(regs.size())};
    ASSERT_EQ(mmio.write32(k_usbcmd, k_usbcmd_async_enable), error::ok);
    uint32_t value = 0U;
    ASSERT_EQ(mmio.read32(k_usbcmd, value), error::ok);
    EXPECT_EQ(value, k_usbcmd_async_enable);
    ASSERT_EQ(mmio.ring_async_doorbell(), error::ok);
    ASSERT_EQ(mmio.read32(k_usbcmd, value), error::ok);
    EXPECT_EQ(value, k_usbcmd_async_enable | k_usbcmd_doorbell);
}

TEST(ehci_mmio, rejects_oob)
{
    std::array<uint32_t, 4U> regs{};
    ehci_mmio mmio{regs.data(), static_cast<uint32_t>(regs.size())};
    EXPECT_EQ(mmio.write32(0x100U, 1U), error::invalid_argument);
}

TEST(ehci_mmio, doorbell_requires_async_schedule)
{
    std::array<uint32_t, 4U> regs{};
    ehci_mmio mmio{regs.data(), 4U};
    EXPECT_EQ(mmio.ring_async_doorbell(), error::invalid_state);
    EXPECT_EQ(regs[0], 0U);
}
