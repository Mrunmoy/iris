// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief STM32F407 Zephyr RTOS static USB CDC ACM qualification harness (bcdDevice=0x0203).

#include "rtos_cdc_acm.hpp"

#include <atomic>
#include <cstdint>
#include <cstring>
#include <zephyr/device.h>
#include <zephyr/drivers/uart.h>
#include <zephyr/irq.h>
#include <zephyr/kernel.h>
#include <zephyr/sys/printk.h>

namespace
{

constexpr uint16_t k_bcd_zephyr = 0x0203U;
constexpr unsigned int k_otg_fs_irqn = 67U;
constexpr size_t k_usb_stack_bytes = 4096U;
constexpr uintptr_t k_rcc_base = 0x4002'3800U;
constexpr uintptr_t k_gpioa_base = 0x4002'0000U;
constexpr uintptr_t k_otg_fs_base = 0x5000'0000U;
constexpr uintptr_t k_coredebug_demcr = 0xE000'EDFCU;
constexpr uintptr_t k_dwt_ctrl = 0xE000'1000U;
constexpr uintptr_t k_dwt_cyccnt = 0xE000'1004U;

inline volatile uint32_t& reg32(uintptr_t addr) noexcept
{
    return *reinterpret_cast<volatile uint32_t*>(addr);
}

inline uint32_t dwt_cycles() noexcept
{
    return reg32(k_dwt_cyccnt);
}

void init_dwt() noexcept
{
    reg32(k_coredebug_demcr) |= (1U << 24U); // TRCENA
    reg32(k_dwt_cyccnt) = 0U;
    reg32(k_dwt_ctrl) |= 1U; // CYCCNTENA
}

void zephyr_delay_us(uint32_t us) noexcept
{
    k_busy_wait(us);
}

void init_otg_fs_hw() noexcept
{
    // Enable GPIOA (AHB1 bit 0) and OTG_FS (AHB2 bit 7).
    reg32(k_rcc_base + 0x30U) |= (1U << 0U);
    reg32(k_rcc_base + 0x34U) |= (1U << 7U);

    // PA11 (DM) & PA12 (DP) -> AF10, Push-Pull, Very High Speed, No Pull.
    uint32_t moder = reg32(k_gpioa_base + 0x00U);
    moder = (moder & ~(0xFU << 22U)) | (0xAU << 22U);
    reg32(k_gpioa_base + 0x00U) = moder;

    uint32_t otyper = reg32(k_gpioa_base + 0x04U);
    otyper &= ~(3U << 11U);
    reg32(k_gpioa_base + 0x04U) = otyper;

    uint32_t ospeedr = reg32(k_gpioa_base + 0x08U);
    ospeedr |= (0xFU << 22U);
    reg32(k_gpioa_base + 0x08U) = ospeedr;

    uint32_t pupdr = reg32(k_gpioa_base + 0x0CU);
    pupdr &= ~(0xFU << 22U);
    reg32(k_gpioa_base + 0x0CU) = pupdr;

    uint32_t afrh = reg32(k_gpioa_base + 0x24U);
    afrh = (afrh & ~(0xFFU << 12U)) | (0xAAU << 12U); // PA11=AF10, PA12=AF10
    reg32(k_gpioa_base + 0x24U) = afrh;

    // Power up embedded FS PHY and disable VBUS sensing (PA9 is USART1_TX).
    reg32(k_otg_fs_base + 0x38U) = (1U << 16U) | (1U << 21U);

    // Select internal FS PHY (PHYSEL = bit 6) and TRDT = 6 for 168 MHz AHB.
    reg32(k_otg_fs_base + 0x0CU) = (1U << 6U) | (6U << 10U);
    k_busy_wait(1000U);
}

iris::drivers::dwc2::volatile_dwc2_mmio g_mmio{k_otg_fs_base, &zephyr_delay_us};
iris::drivers::dwc2::dwc2_dcd g_dcd{g_mmio, rtos_usb::stm32f407_dcd_cfg()};
rtos_usb::cdc_acm_loopback<k_bcd_zephyr> g_cdc{g_dcd};

K_SEM_DEFINE(g_usb_sem, 0, 1);

std::atomic<uint32_t> g_isr_count{0U};
std::atomic<uint32_t> g_worker_wakes{0U};
uint64_t g_worker_cycles_total{0U};
std::atomic<uint32_t> g_worker_cycles_min{0xFFFF'FFFFU};
std::atomic<uint32_t> g_worker_cycles_max{0U};

void reset_stats() noexcept
{
    const unsigned int key = irq_lock();
    g_isr_count.store(0U, std::memory_order_relaxed);
    g_worker_wakes.store(0U, std::memory_order_relaxed);
    g_worker_cycles_total = 0U;
    g_worker_cycles_min.store(0xFFFF'FFFFU, std::memory_order_relaxed);
    g_worker_cycles_max.store(0U, std::memory_order_relaxed);
    g_cdc.reset_counters();
    irq_unlock(key);
}

void record_worker_cycles(uint32_t cycles) noexcept
{
    const unsigned int key = irq_lock();
    g_worker_wakes.fetch_add(1U, std::memory_order_relaxed);
    g_worker_cycles_total += cycles;
    uint32_t cur_min = g_worker_cycles_min.load(std::memory_order_relaxed);
    if (cycles < cur_min)
    {
        g_worker_cycles_min.store(cycles, std::memory_order_relaxed);
    }
    uint32_t cur_max = g_worker_cycles_max.load(std::memory_order_relaxed);
    if (cycles > cur_max)
    {
        g_worker_cycles_max.store(cycles, std::memory_order_relaxed);
    }
    irq_unlock(key);
}

void otg_fs_isr(const void* /*arg*/)
{
    // Level-triggered OTG_FS IRQ: mask at NVIC until worker drains GINTSTS.
    irq_disable(k_otg_fs_irqn);
    g_isr_count.fetch_add(1U, std::memory_order_relaxed);
    k_sem_give(&g_usb_sem);
}

void usb_worker_entry(void* /*p1*/, void* /*p2*/, void* /*p3*/)
{
    init_dwt();
    init_otg_fs_hw();

    if (!g_cdc.start())
    {
        printk("ERR start zephyr\r\n");
        while (true)
        {
            k_msleep(100);
        }
    }

    IRQ_CONNECT(k_otg_fs_irqn, 2, otg_fs_isr, nullptr, 0);
    irq_enable(k_otg_fs_irqn);
    printk("READY zephyr\r\n");

    while (true)
    {
        if (k_sem_take(&g_usb_sem, K_MSEC(10)) == 0)
        {
            const uint32_t t0 = dwt_cycles();
            g_cdc.service_usb();
            record_worker_cycles(dwt_cycles() - t0);
            irq_enable(k_otg_fs_irqn);
        }
    }
}

K_THREAD_DEFINE(g_usb_worker_tid, k_usb_stack_bytes, usb_worker_entry, nullptr, nullptr, nullptr, 1,
                0, 0);

} // namespace

int main()
{
    printk("\r\n=== IRIS STM32F407 ZEPHYR USB QUALIFICATION ===\r\n");

    const struct device* const uart_dev = DEVICE_DT_GET(DT_CHOSEN(zephyr_console));
    char line[64]{};
    size_t line_len = 0U;

    while (true)
    {
        unsigned char ch = 0U;
        while (device_is_ready(uart_dev) && uart_poll_in(uart_dev, &ch) == 0)
        {
            if (ch == '\r' || ch == '\n')
            {
                if (line_len > 0U)
                {
                    line[line_len] = '\0';
                    if (std::strcmp(line, "PING") == 0)
                    {
                        printk("PONG\r\n");
                    }
                    else if (std::strcmp(line, "STATUS") == 0)
                    {
                        printk("RTOS=zephyr bcd=0x%04X baud=%u dtr=%u rts=%u rx=%u tx=%u\r\n",
                               static_cast<unsigned>(k_bcd_zephyr),
                               static_cast<unsigned>(g_cdc.baud_rate()), g_cdc.dtr() ? 1U : 0U,
                               g_cdc.rts() ? 1U : 0U, static_cast<unsigned>(g_cdc.rx_bytes()),
                               static_cast<unsigned>(g_cdc.tx_bytes()));
                    }
                    else if (std::strcmp(line, "STATS") == 0)
                    {
                        const unsigned int key = irq_lock();
                        const uint32_t isr_cnt = g_isr_count.load(std::memory_order_relaxed);
                        const uint32_t wakes = g_worker_wakes.load(std::memory_order_relaxed);
                        const uint64_t total_cyc = g_worker_cycles_total;
                        const uint32_t min_cyc =
                            wakes > 0U ? g_worker_cycles_min.load(std::memory_order_relaxed) : 0U;
                        const uint32_t max_cyc =
                            g_worker_cycles_max.load(std::memory_order_relaxed);
                        irq_unlock(key);
                        const uint32_t avg_cyc =
                            wakes > 0U ? static_cast<uint32_t>(total_cyc / wakes) : 0U;

                        size_t unused = 0U;
                        uint32_t stack_used = 0U;
                        if (k_thread_stack_space_get(g_usb_worker_tid, &unused) == 0 &&
                            unused <= k_usb_stack_bytes)
                        {
                            stack_used = static_cast<uint32_t>(k_usb_stack_bytes - unused);
                        }

                        printk("STATS isr_cnt=%u worker_wakes=%u worker_min_cyc=%u "
                               "worker_avg_cyc=%u worker_max_cyc=%u stack_used=%u "
                               "stack_total=%u\r\n",
                               static_cast<unsigned>(isr_cnt), static_cast<unsigned>(wakes),
                               static_cast<unsigned>(min_cyc), static_cast<unsigned>(avg_cyc),
                               static_cast<unsigned>(max_cyc), static_cast<unsigned>(stack_used),
                               static_cast<unsigned>(k_usb_stack_bytes));
                    }
                    else if (std::strcmp(line, "RESET_STATS") == 0)
                    {
                        reset_stats();
                        printk("OK RESET_STATS\r\n");
                    }
                    else
                    {
                        printk("ERR cmd\r\n");
                    }
                    line_len = 0U;
                }
            }
            else if (line_len + 1U < sizeof(line))
            {
                line[line_len++] = static_cast<char>(ch);
            }
        }
        k_yield();
    }
    return 0;
}
