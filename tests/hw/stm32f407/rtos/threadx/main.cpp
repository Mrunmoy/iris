// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief STM32F407 Eclipse ThreadX static-only USB CDC ACM qualification harness
///        (bcdDevice=0x0202).

#include "rtos_bsp.hpp"
#include "rtos_cdc_acm.hpp"
#include "tx_api.h"

#include <atomic>
#include <cstdint>
#include <cstring>

extern "C"
{
    void _tx_thread_stack_analyze(TX_THREAD* thread_ptr);
    void tx_application_define(void* first_unused_memory);
}

namespace
{

constexpr uint16_t k_bcd_threadx = 0x0202U;
constexpr ULONG k_usb_irq_flag = 0x01UL;
constexpr ULONG k_usb_stack_bytes = 4096UL;
constexpr ULONG k_uart_stack_bytes = 2048UL;
constexpr uint8_t k_otg_irq_priority = 6U;

iris::drivers::dwc2::volatile_dwc2_mmio g_mmio{rtos_bsp::k_otg_fs_base, &rtos_bsp::delay_us};
iris::drivers::dwc2::dwc2_dcd g_dcd{g_mmio, rtos_usb::stm32f407_dcd_cfg()};
rtos_usb::cdc_acm_loopback<k_bcd_threadx> g_cdc{g_dcd};

TX_EVENT_FLAGS_GROUP g_usb_events{};
TX_THREAD g_usb_thread{};
alignas(8) UCHAR g_usb_stack[k_usb_stack_bytes]{};

TX_THREAD g_uart_thread{};
alignas(8) UCHAR g_uart_stack[k_uart_stack_bytes]{};

std::atomic<uint32_t> g_isr_count{0U};
std::atomic<uint32_t> g_worker_wakes{0U};
uint64_t g_worker_cycles_total{0U};
std::atomic<uint32_t> g_worker_cycles_min{0xFFFF'FFFFU};
std::atomic<uint32_t> g_worker_cycles_max{0U};

void reset_stats() noexcept
{
    TX_INTERRUPT_SAVE_AREA
    TX_DISABLE
    g_isr_count.store(0U, std::memory_order_relaxed);
    g_worker_wakes.store(0U, std::memory_order_relaxed);
    g_worker_cycles_total = 0U;
    g_worker_cycles_min.store(0xFFFF'FFFFU, std::memory_order_relaxed);
    g_worker_cycles_max.store(0U, std::memory_order_relaxed);
    g_cdc.reset_counters();
    TX_RESTORE
}

void record_worker_cycles(uint32_t cycles) noexcept
{
    TX_INTERRUPT_SAVE_AREA
    TX_DISABLE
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
    TX_RESTORE
}

[[nodiscard]] uint32_t thread_stack_used_bytes(TX_THREAD& t) noexcept
{
    _tx_thread_stack_analyze(&t);
    if (t.tx_thread_stack_end == nullptr || t.tx_thread_stack_highest_ptr == nullptr)
    {
        return 0U;
    }
    const auto end_addr = reinterpret_cast<uintptr_t>(t.tx_thread_stack_end);
    const auto high_addr = reinterpret_cast<uintptr_t>(t.tx_thread_stack_highest_ptr);
    if (end_addr < high_addr)
    {
        return 0U;
    }
    return static_cast<uint32_t>(end_addr - high_addr + 1U);
}

void usb_worker_entry(ULONG /*arg*/)
{
    rtos_bsp::init_otg_fs_hw();
    if (!g_cdc.start())
    {
        rtos_bsp::uart_puts("ERR start threadx\r\n");
        while (true)
        {
            rtos_usb::discard(tx_thread_sleep(100UL));
        }
    }

    rtos_bsp::otg_irq_set_priority(k_otg_irq_priority);
    rtos_bsp::otg_irq_enable();
    rtos_bsp::uart_puts("READY threadx\r\n");

    while (true)
    {
        ULONG actual = 0UL;
        const UINT st =
            tx_event_flags_get(&g_usb_events, k_usb_irq_flag, TX_OR_CLEAR, &actual, 10UL);
        if (st == TX_SUCCESS && (actual & k_usb_irq_flag) != 0UL)
        {
            const uint32_t t0 = rtos_bsp::dwt_cycles();
            g_cdc.service_usb();
            record_worker_cycles(rtos_bsp::dwt_cycles() - t0);
            rtos_bsp::otg_irq_enable();
        }
    }
}

void uart_shell_entry(ULONG /*arg*/)
{
    char line[64]{};
    size_t line_len = 0U;

    while (true)
    {
        if (rtos_bsp::uart_poll_line(line, sizeof(line), line_len))
        {
            if (std::strcmp(line, "PING") == 0)
            {
                rtos_bsp::uart_puts("PONG\r\n");
            }
            else if (std::strcmp(line, "STATUS") == 0)
            {
                rtos_bsp::uart_puts("RTOS=threadx bcd=0x");
                rtos_bsp::uart_put_hex16(k_bcd_threadx);
                rtos_bsp::uart_puts(" baud=");
                rtos_bsp::uart_put_u32(g_cdc.baud_rate());
                rtos_bsp::uart_puts(" dtr=");
                rtos_bsp::uart_put_u32(g_cdc.dtr() ? 1U : 0U);
                rtos_bsp::uart_puts(" rts=");
                rtos_bsp::uart_put_u32(g_cdc.rts() ? 1U : 0U);
                rtos_bsp::uart_puts(" rx=");
                rtos_bsp::uart_put_u32(g_cdc.rx_bytes());
                rtos_bsp::uart_puts(" tx=");
                rtos_bsp::uart_put_u32(g_cdc.tx_bytes());
                rtos_bsp::uart_puts("\r\n");
            }
            else if (std::strcmp(line, "STATS") == 0)
            {
                TX_INTERRUPT_SAVE_AREA
                TX_DISABLE
                const uint32_t isr_cnt = g_isr_count.load(std::memory_order_relaxed);
                const uint32_t wakes = g_worker_wakes.load(std::memory_order_relaxed);
                const uint64_t total_cyc = g_worker_cycles_total;
                const uint32_t min_cyc =
                    wakes > 0U ? g_worker_cycles_min.load(std::memory_order_relaxed) : 0U;
                const uint32_t max_cyc = g_worker_cycles_max.load(std::memory_order_relaxed);
                TX_RESTORE
                const uint32_t avg_cyc = wakes > 0U ? static_cast<uint32_t>(total_cyc / wakes) : 0U;
                const uint32_t stack_used = thread_stack_used_bytes(g_usb_thread);

                rtos_bsp::uart_puts("STATS isr_cnt=");
                rtos_bsp::uart_put_u32(isr_cnt);
                rtos_bsp::uart_puts(" worker_wakes=");
                rtos_bsp::uart_put_u32(wakes);
                rtos_bsp::uart_puts(" worker_min_cyc=");
                rtos_bsp::uart_put_u32(min_cyc);
                rtos_bsp::uart_puts(" worker_avg_cyc=");
                rtos_bsp::uart_put_u32(avg_cyc);
                rtos_bsp::uart_puts(" worker_max_cyc=");
                rtos_bsp::uart_put_u32(max_cyc);
                rtos_bsp::uart_puts(" stack_used=");
                rtos_bsp::uart_put_u32(stack_used);
                rtos_bsp::uart_puts(" stack_total=");
                rtos_bsp::uart_put_u32(static_cast<uint32_t>(k_usb_stack_bytes));
                rtos_bsp::uart_puts(" msp_hwm=");
                rtos_bsp::uart_put_u32(rtos_bsp::msp_stack_high_water_bytes());
                rtos_bsp::uart_puts("\r\n");
            }
            else if (std::strcmp(line, "RESET_STATS") == 0)
            {
                reset_stats();
                rtos_bsp::uart_puts("OK RESET_STATS\r\n");
            }
            else
            {
                rtos_bsp::uart_puts("ERR cmd\r\n");
            }
            line_len = 0U;
        }
        tx_thread_relinquish();
    }
}

} // namespace

extern "C" void OTG_FS_IRQHandler()
{
    // Level-triggered OTG_FS IRQ: mask at NVIC until worker drains GINTSTS.
    rtos_bsp::otg_irq_disable();
    g_isr_count.fetch_add(1U, std::memory_order_relaxed);
    rtos_usb::discard(tx_event_flags_set(&g_usb_events, k_usb_irq_flag, TX_OR));
}

extern "C" void tx_application_define(void* /*first_unused_memory*/)
{
    static char evt_name[] = "iris_usb_evt";
    static char usb_name[] = "iris_usb";
    static char uart_name[] = "uart_shell";

    rtos_usb::discard(tx_event_flags_create(&g_usb_events, evt_name));
    rtos_usb::discard(tx_thread_create(&g_usb_thread, usb_name, usb_worker_entry, 0UL, g_usb_stack,
                                       k_usb_stack_bytes, 2U, 2U, TX_NO_TIME_SLICE, TX_AUTO_START));
    rtos_usb::discard(tx_thread_create(&g_uart_thread, uart_name, uart_shell_entry, 0UL,
                                       g_uart_stack, k_uart_stack_bytes, 10U, 10U, TX_NO_TIME_SLICE,
                                       TX_AUTO_START));
}

int main()
{
    rtos_bsp::init_board();
    rtos_bsp::uart_puts("\r\n=== IRIS STM32F407 THREADX USB QUALIFICATION ===\r\n");

    tx_kernel_enter();
    rtos_bsp::uart_puts("ERR kernel_returned\r\n");
    while (true)
    {
        asm volatile("wfi");
    }
}
