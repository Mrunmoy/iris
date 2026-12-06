// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 10_rtos_and_hardware_port.cpp
/// @brief Example 10: MCU Hardware MMIO (dwc2_mmio) + RTOS ISR-to-Task Integration Pattern.
///
/// This template shows the exact minimal board/RTOS glue needed to run Iris on STM32F4/F7/H7,
/// Raspberry Pi, ESP32-S2/S3, or any MCU under Bare-Metal, FreeRTOS, ThreadX, or Zephyr:
///   1. Implement `dwc2_mmio` (4 methods: read32, write32, to_dma, delay_us).
///   2. Instantiate `dwc2_dcd` + `device_stack` + class driver in static RAM (0 heap).
///   3. In your USB ISR, disable the IRQ and wake ONE USB worker task (FreeRTOS task notify,
///      ThreadX event flag, Zephyr semaphore, or bare-metal flag) that calls
///      `dcd.handle_irq()` + `stack.poll()`.

#include "iris/class/cdc/acm.hpp"
#include "iris/device/descriptor_provider.hpp"
#include "iris/device/device_stack.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"
#include "iris/drivers/dwc2/dwc2_regs.hpp"

#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;
namespace dwc2 = iris::drivers::dwc2;

// ── Step 1: Board MMIO Adapter (Swap simulated array for MCU register base) ──

class board_dwc2_mmio final : public dwc2::dwc2_mmio
{
public:
    board_dwc2_mmio() noexcept
    {
        // Hardware-like idle state: AHB idle ready.
        m_regs[dwc2::k_grstctl / 4U] = dwc2::k_grstctl_ahbidl;
    }

    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        // On a real MCU: return *reinterpret_cast<volatile uint32_t*>(k_otg_base + offset);
        const size_t idx = offset / 4U;
        return idx < m_regs.size() ? m_regs[idx] : 0U;
    }

    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        // On a real MCU: *reinterpret_cast<volatile uint32_t*>(k_otg_base + offset) = value;
        const size_t idx = offset / 4U;
        if (idx >= m_regs.size())
        {
            return;
        }
        if (offset == dwc2::k_grstctl)
        {
            // Self-clearing core/FIFO reset bits settle immediately in this stub.
            m_regs[idx] = dwc2::k_grstctl_ahbidl;
            return;
        }
        if (offset == dwc2::k_gintsts)
        {
            m_regs[idx] &= ~value; // Write-1-to-clear interrupt status.
            return;
        }
        m_regs[idx] = value;
    }

    [[nodiscard]] uint32_t to_dma(const void* ptr) noexcept override
    {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ptr));
    }

    void delay_us(uint32_t) noexcept override
    {
        // On a real MCU: busy-wait on DWT->CYCCNT or hardware microsecond timer.
    }

    void trigger_fake_usb_reset_irq() noexcept
    {
        m_regs[dwc2::k_gintsts / 4U] |= dwc2::k_gintsts_usbrst | dwc2::k_gintsts_enumdne;
        m_regs[dwc2::k_dsts / 4U] = 0U; // ENUMSPD=0 => High-Speed
    }

private:
    std::array<uint32_t, 1024U> m_regs{};
};

class minimal_descriptors final : public iris::device::descriptor_provider
{
public:
    [[nodiscard]] result<std::span<const uint8_t>>
    descriptor(uint8_t type, uint8_t index, uint16_t, iris::usb::speed) const noexcept override
    {
        if (index == 0U && type == 1U)
        {
            return std::span<const uint8_t>{m_dev};
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t) const noexcept override
    {
        return error::not_found;
    }
    [[nodiscard]] result<std::span<const iris::pal::dcd_endpoint_config>>
    endpoints(uint8_t, uint8_t, uint8_t, iris::usb::speed) const noexcept override
    {
        return error::not_found;
    }
    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }

private:
    std::array<uint8_t, 18U> m_dev{18U,   0x01U, 0x00U, 0x02U, 0x02U, 0x00U, 0x00U, 64U, 0x09U,
                                   0x12U, 0x02U, 0x49U, 0x00U, 0x01U, 0U,    0U,    0U,  1U};
};

// ── Step 2: Static Firmware Objects & ISR Notification Signal ─

std::atomic<bool> g_irq_signal{false};

/// Runs inside hardware USB ISR (e.g. OTG_HS_IRQHandler):
/// Replace `g_irq_signal.store(true)` with:
///   - FreeRTOS: vTaskNotifyGiveFromISR(g_usb_task, &woken);
///   - ThreadX:  tx_event_flags_set(&g_usb_events, 1U, TX_OR);
///   - Zephyr:   k_sem_give(&g_usb_sem);
void simulated_usb_isr() noexcept
{
    g_irq_signal.store(true, std::memory_order_release);
}

} // namespace

int main()
{
    board_dwc2_mmio mmio{};
    minimal_descriptors descriptors{};
    dwc2::dwc2_dcd dcd{mmio, iris::usb::speed::high};
    iris::device::device_stack<2U, 2U, 256U> stack{dcd, descriptors};
    iris::cdc::acm_device acm{};

    if (stack.register_interface_handler(0U, acm) != error::ok || stack.start() != error::ok)
    {
        return 1;
    }

    // Simulate hardware USBRST followed by ENUMDNE interrupts waking the single USB worker task.
    mmio.trigger_fake_usb_reset_irq();
    for (int irq = 0; irq < 2; ++irq)
    {
        simulated_usb_isr();
        // ── Step 3: Single Serialized USB Task / Superloop ───────
        if (g_irq_signal.exchange(false, std::memory_order_acquire))
        {
            dcd.handle_irq();
        }
        if (stack.poll() != error::ok)
        {
            return 1;
        }
    }

    if (stack.state() != iris::device::device_state::default_)
    {
        return 1;
    }

    std::printf("[10_rtos_hw_port] DWC2 DCD init + ISR wake -> stack entered Default state!\n");
    return 0;
}
