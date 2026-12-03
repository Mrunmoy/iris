// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file chipidea_regs.hpp
/// @brief CI13xxx controller-base register map and platform DMA boundary.
/// @note Secondary provenance (DD-016): Linux drivers/usb/chipidea/bits.h and
/// Xilinx Zynq-7000 UG585 chapter 15. EHCI offsets are controller-base offsets.
#pragma once

#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>

namespace iris::drivers::chipidea
{
// ── registers ────────────────────────────────────────────────
/// @brief Controller-base register offsets, distinct from ehci_regs.hpp operational offsets.
namespace regs
{
inline constexpr uint32_t USBCMD = 0x140U;           ///< USBCMD register field.
inline constexpr uint32_t USBSTS = 0x144U;           ///< USBSTS register field.
inline constexpr uint32_t USBINTR = 0x148U;          ///< USBINTR register field.
inline constexpr uint32_t FRINDEX = 0x14CU;          ///< FRINDEX register field.
inline constexpr uint32_t DEVICEADDR = 0x154U;       ///< DEVICEADDR register field.
inline constexpr uint32_t PERIODICLISTBASE = 0x154U; ///< PERIODICLISTBASE register field.
inline constexpr uint32_t ENDPTLISTADDR = 0x158U;    ///< ENDPTLISTADDR register field.
inline constexpr uint32_t ASYNCLISTADDR = 0x158U;    ///< ASYNCLISTADDR register field.
inline constexpr uint32_t PORTSC1 = 0x184U;          ///< PORTSC1 register field.
inline constexpr uint32_t USBMODE = 0x1A8U;          ///< USBMODE register field.
inline constexpr uint32_t ENDPTSETUPSTAT = 0x1ACU;   ///< ENDPTSETUPSTAT register field.
inline constexpr uint32_t ENDPTPRIME = 0x1B0U;       ///< ENDPTPRIME register field.
inline constexpr uint32_t ENDPTFLUSH = 0x1B4U;       ///< ENDPTFLUSH register field.
inline constexpr uint32_t ENDPTSTAT = 0x1B8U;        ///< ENDPTSTAT register field.
inline constexpr uint32_t ENDPTCOMPLETE = 0x1BCU;    ///< ENDPTCOMPLETE register field.
inline constexpr uint32_t ENDPTCTRL = 0x1C0U;        ///< ENDPTCTRL register field.
inline constexpr uint32_t USBCMD_RS = 1U;            ///< USBCMD RS register field.
inline constexpr uint32_t USBCMD_RST = 1U << 1U;     ///< USBCMD RST register field.
inline constexpr uint32_t USBCMD_PSE = 1U << 4U;     ///< USBCMD PSE register field.
inline constexpr uint32_t USBCMD_ASE = 1U << 5U;     ///< USBCMD ASE register field.
inline constexpr uint32_t USBCMD_IAAD = 1U << 6U;    ///< USBCMD IAAD register field.
inline constexpr uint32_t USBCMD_SUTW = 1U << 13U;   ///< USBCMD SUTW register field.
inline constexpr uint32_t USBSTS_UI = 1U;            ///< USBSTS UI register field.
inline constexpr uint32_t USBSTS_UEI = 1U << 1U;     ///< USBSTS UEI register field.
inline constexpr uint32_t USBSTS_PCI = 1U << 2U;     ///< USBSTS PCI register field.
inline constexpr uint32_t USBSTS_AAI = 1U << 5U;     ///< USBSTS AAI register field.
inline constexpr uint32_t USBSTS_URI = 1U << 6U;     ///< USBSTS URI register field.
inline constexpr uint32_t USBSTS_SLI = 1U << 8U;     ///< USBSTS SLI register field.
inline constexpr uint32_t USBSTS_HCH = 1U << 12U;    ///< USBSTS HCH register field.
inline constexpr uint32_t PORTSC_CCS = 1U;           ///< PORTSC CCS register field.
inline constexpr uint32_t PORTSC_CSC = 1U << 1U;     ///< PORTSC CSC register field.
inline constexpr uint32_t PORTSC_PE = 1U << 2U;      ///< PORTSC PE register field.
inline constexpr uint32_t PORTSC_OCA = 1U << 4U;     ///< PORTSC OCA register field.
inline constexpr uint32_t PORTSC_OCC = 1U << 5U;     ///< PORTSC OCC register field.
inline constexpr uint32_t PORTSC_PR = 1U << 8U;      ///< PORTSC PR register field.
inline constexpr uint32_t PORTSC_PP = 1U << 12U;     ///< PORTSC PP register field.
inline constexpr uint32_t PORTSC_PSPD_SHIFT = 26U;   ///< PORTSC PSPD SHIFT register field.
inline constexpr uint32_t PORTSC_PSPD_MASK =
    3U << PORTSC_PSPD_SHIFT;                      ///< PORTSC PSPD MASK register field.
inline constexpr uint32_t PORTSC_PTC_SHIFT = 16U; ///< PORTSC PTC SHIFT register field.
inline constexpr uint32_t PORTSC_W1C =
    PORTSC_CSC | (1U << 3U) | PORTSC_OCC;                 ///< PORTSC W1C register field.
inline constexpr uint32_t USBMODE_CM_DEVICE = 2U;         ///< USBMODE CM DEVICE register field.
inline constexpr uint32_t USBMODE_CM_HOST = 3U;           ///< USBMODE CM HOST register field.
inline constexpr uint32_t USBMODE_SLOM = 1U << 3U;        ///< USBMODE SLOM register field.
inline constexpr uint32_t DEVICEADDR_USBADRA = 1U << 24U; ///< DEVICEADDR USBADRA register field.
inline constexpr uint32_t ENDPTCTRL_RXS = 1U;             ///< ENDPTCTRL RXS register field.
inline constexpr uint32_t ENDPTCTRL_RXR = 1U << 6U;       ///< ENDPTCTRL RXR register field.
inline constexpr uint32_t ENDPTCTRL_RXE = 1U << 7U;       ///< ENDPTCTRL RXE register field.
inline constexpr uint32_t ENDPTCTRL_TXS = 1U << 16U;      ///< ENDPTCTRL TXS register field.
inline constexpr uint32_t ENDPTCTRL_TXR = 1U << 22U;      ///< ENDPTCTRL TXR register field.
inline constexpr uint32_t ENDPTCTRL_TXE = 1U << 23U;      ///< ENDPTCTRL TXE register field.
} // namespace regs

// ── platform boundary ────────────────────────────────────────
/// @brief Lightweight MMIO/DMA interface; owned by the platform, never allocated by drivers.
/// @note Cache hooks must include platform DMA barriers. Serialize all driver calls, including
/// handle_irq, in one context. Descriptor memory must be little-endian and DMA accessible.
class mmio_bus
{
public:
    /// @brief Read a controller-base byte offset.
    [[nodiscard]] virtual uint32_t read32(uint32_t offset) noexcept = 0;
    /// @brief Write a controller-base byte offset with native register semantics.
    virtual void write32(uint32_t offset, uint32_t value) noexcept = 0;
    /// @brief Translate a CPU pointer into a contiguous 32-bit DMA address.
    [[nodiscard]] virtual uint32_t to_dma(const void* pointer) noexcept = 0;
    /// @brief Publish CPU writes and order them before subsequent MMIO.
    virtual void cache_clean(const void* pointer, size_t length) noexcept = 0;
    /// @brief Acquire DMA writes before reading descriptor or payload memory.
    virtual void cache_invalidate(const void* pointer, size_t length) noexcept = 0;

protected:
    ~mmio_bus() = default;
};

/// @brief Bare-metal register bus with mandatory platform translation and cache callbacks.
/// @note Callbacks implement ARM cache maintenance and DSB barriers, or barriers alone for
/// coherent/noncacheable memory. No identity mapping or cache coherence is assumed.
class volatile_mmio_bus final : public mmio_bus
{
public:
    /// @brief Platform DMA address translation callback.
    using dma_hook = uint32_t (*)(const void*) noexcept;
    /// @brief Platform cache maintenance and DMA barrier callback.
    using cache_hook = void (*)(const void*, size_t) noexcept;
    /// @brief Bind a controller window and non-null platform callbacks; all outlive this bus.
    volatile_mmio_bus(volatile uint32_t* base, dma_hook dma, cache_hook clean,
                      cache_hook invalidate) noexcept
        : m_base(base)
        , m_dma(dma)
        , m_clean(clean)
        , m_invalidate(invalidate)
    {
    }
    /// @copydoc mmio_bus::read32
    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        return m_base[offset / 4U];
    }
    /// @copydoc mmio_bus::write32
    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        m_base[offset / 4U] = value;
    }
    /// @copydoc mmio_bus::to_dma
    [[nodiscard]] uint32_t to_dma(const void* pointer) noexcept override
    {
        return m_dma(pointer);
    }
    /// @copydoc mmio_bus::cache_clean
    void cache_clean(const void* pointer, size_t length) noexcept override
    {
        m_clean(pointer, length);
    }
    /// @copydoc mmio_bus::cache_invalidate
    void cache_invalidate(const void* pointer, size_t length) noexcept override
    {
        m_invalidate(pointer, length);
    }

private:
    volatile uint32_t* m_base;
    dma_hook m_dma;
    cache_hook m_clean;
    cache_hook m_invalidate;
};

/// @brief Decode CI13xxx PORTSC.PSPD (00 full, 01 low, 10 high).
[[nodiscard]] inline usb::speed port_speed(uint32_t portsc) noexcept
{
    const uint32_t speed = (portsc & regs::PORTSC_PSPD_MASK) >> regs::PORTSC_PSPD_SHIFT;
    return speed == 2U ? usb::speed::high : speed == 1U ? usb::speed::low : usb::speed::full;
}
/// @brief Bounded controller reset; false means hardware did not acknowledge reset.
[[nodiscard]] inline bool reset_controller(mmio_bus& bus) noexcept
{
    bus.write32(regs::USBCMD, 0U);
    bus.write32(regs::USBCMD, regs::USBCMD_RST);
    for (uint32_t attempt = 0U; attempt < 10000U; ++attempt)
    {
        if ((bus.read32(regs::USBCMD) & regs::USBCMD_RST) == 0U)
        {
            return true;
        }
    }
    return false;
}
} // namespace iris::drivers::chipidea
