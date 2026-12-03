// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ehci_mmio.hpp
/// @brief Thin EHCI operational-register MMIO facade for unit tests and bring-up.

#pragma once

#include "iris/core/error.hpp"
#include "iris/drivers/chipidea/ehci_regs.hpp"

#include <cstdint>

namespace iris::drivers::chipidea
{

/// @brief Read/write facade over a caller-owned operational register block.
class ehci_mmio
{
public:
    /// @brief Bind to a volatile 32-bit register window (operational base).
    /// @param regs Caller-owned register storage; must outlive this facade.
    /// @param words Number of 32-bit words in @p regs.
    explicit ehci_mmio(volatile uint32_t* regs, uint32_t words) noexcept;

    [[nodiscard]] core::error write32(uint32_t offset, uint32_t value) noexcept;
    [[nodiscard]] core::error read32(uint32_t offset, uint32_t& value) const noexcept;

    /// @brief Set USBCMD Interrupt on Async Advance Doorbell (EHCI §2.3.1 / Table 2-9 bit 6).
    [[nodiscard]] core::error ring_async_doorbell() noexcept;

private:
    volatile uint32_t* m_regs{nullptr};
    uint32_t m_words{0U};
};

} // namespace iris::drivers::chipidea
