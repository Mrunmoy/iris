// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ehci_mmio.cpp
/// @brief EHCI MMIO facade (USB-HC-001).

#include "iris/drivers/chipidea/ehci_mmio.hpp"

// ── implementation ───────────────────────────────────────────

namespace iris::drivers::chipidea
{

ehci_mmio::ehci_mmio(volatile uint32_t* const regs, const uint32_t words) noexcept
    : m_regs(regs)
    , m_words(words)
{
}

core::error ehci_mmio::write32(const uint32_t offset, const uint32_t value) noexcept
{
    if (m_regs == nullptr || (offset % 4U) != 0U || (offset / 4U) >= m_words)
    {
        return core::error::invalid_argument;
    }
    m_regs[offset / 4U] = value;
    return core::error::ok;
}

core::error ehci_mmio::read32(const uint32_t offset, uint32_t& value) const noexcept
{
    if (m_regs == nullptr || (offset % 4U) != 0U || (offset / 4U) >= m_words)
    {
        return core::error::invalid_argument;
    }
    value = m_regs[offset / 4U];
    return core::error::ok;
}

core::error ehci_mmio::ring_async_doorbell() noexcept
{
    uint32_t cmd = 0U;
    const core::error err = read32(k_usbcmd, cmd);
    if (err != core::error::ok)
    {
        return err;
    }
    if ((cmd & k_usbcmd_async_enable) == 0U)
    {
        return core::error::invalid_state;
    }
    return write32(k_usbcmd, cmd | k_usbcmd_doorbell);
}

} // namespace iris::drivers::chipidea
