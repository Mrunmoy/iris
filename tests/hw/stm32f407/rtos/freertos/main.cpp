// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file main.cpp
/// @brief STM32F407 FreeRTOS static-only USB CDC ACM qualification harness (bcdDevice=0x0201).

#include "FreeRTOS.h"
#include "rtos_bsp.hpp"
#include "rtos_cdc_acm.hpp"
#include "task.h"

#include <atomic>
#include <cstdint>
#include <cstring>

namespace
{

constexpr uint16_t k_bcd_freertos = 0x0201U;
constexpr uint32_t k_usb_stack_words = 1024U;
constexpr uint32_t k_uart_stack_words = 512U;
constexpr uint8_t k_otg_irq_priority = 6U; // >= configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY (5)

iris::drivers::dwc2::volatile_dwc2_mmio g_mmio{rtos_bsp::k_otg_fs_base, &rtos_bsp::delay_us};
iris::drivers::dwc2::dwc2_dcd g_dcd{g_mmio, rtos_usb::stm32f407_dcd_cfg()};
rtos_usb::cdc_acm_loopback<k_bcd_freertos> g_cdc{g_dcd};

StaticTask_t g_idle_tcb{};
StackType_t g_idle_stack[configMINIMAL_STACK_SIZE]{};

StaticTask_t g_usb_tcb{};
StackType_t g_usb_stack[k_usb_stack_words]{};
TaskHandle_t g_usb_task_handle = nullptr;

StaticTask_t g_uart_tcb{};
StackType_t g_uart_stack[k_uart_stack_words]{};

std::atomic<uint32_t> g_isr_count{0U};
std::atomic<uint32_t> g_worker_wakes{0U};
uint64_t g_worker_cycles_total{0U};
std::atomic<uint32_t> g_worker_cycles_min{0xFFFF'FFFFU};
std::atomic<uint32_t> g_worker_cycles_max{0U};

void reset_stats() noexcept
{
    taskENTER_CRITICAL();
    g_isr_count.store(0U, std::memory_order_relaxed);
    g_worker_wakes.store(0U, std::memory_order_relaxed);
    g_worker_cycles_total = 0U;
    g_worker_cycles_min.store(0xFFFF'FFFFU, std::memory_order_relaxed);
    g_worker_cycles_max.store(0U, std::memory_order_relaxed);
    g_cdc.reset_counters();
    taskEXIT_CRITICAL();
}

void record_worker_cycles(uint32_t cycles) noexcept
{
    taskENTER_CRITICAL();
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
    taskEXIT_CRITICAL();
}

void usb_worker_task(void* /*arg*/)
{
    rtos_bsp::init_otg_fs_hw();
    if (!g_cdc.start())
    {
        rtos_bsp::uart_puts("ERR start freertos\r\n");
        while (true)
        {
            vTaskDelay(pdMS_TO_TICKS(100U));
        }
    }

    rtos_bsp::otg_irq_set_priority(k_otg_irq_priority);
    rtos_bsp::otg_irq_enable();
    rtos_bsp::uart_puts("READY freertos\r\n");

    while (true)
    {
        const uint32_t notified = ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10U));
        if (notified > 0U)
        {
            const uint32_t t0 = rtos_bsp::dwt_cycles();
            g_cdc.service_usb();
            record_worker_cycles(rtos_bsp::dwt_cycles() - t0);
            rtos_bsp::otg_irq_enable();
        }
    }
}

void uart_shell_task(void* /*arg*/)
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
                rtos_bsp::uart_puts("RTOS=freertos bcd=0x");
                rtos_bsp::uart_put_hex16(k_bcd_freertos);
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
                taskENTER_CRITICAL();
                const uint32_t isr_cnt = g_isr_count.load(std::memory_order_relaxed);
                const uint32_t wakes = g_worker_wakes.load(std::memory_order_relaxed);
                const uint64_t total_cyc = g_worker_cycles_total;
                const uint32_t min_cyc =
                    wakes > 0U ? g_worker_cycles_min.load(std::memory_order_relaxed) : 0U;
                const uint32_t max_cyc = g_worker_cycles_max.load(std::memory_order_relaxed);
                taskEXIT_CRITICAL();
                const uint32_t avg_cyc = wakes > 0U ? static_cast<uint32_t>(total_cyc / wakes) : 0U;

                const UBaseType_t free_words = uxTaskGetStackHighWaterMark(g_usb_task_handle);
                const uint32_t stack_total_bytes = k_usb_stack_words * sizeof(StackType_t);
                const uint32_t free_bytes = static_cast<uint32_t>(free_words) * sizeof(StackType_t);
                const uint32_t stack_used_bytes =
                    stack_total_bytes > free_bytes ? (stack_total_bytes - free_bytes) : 0U;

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
                rtos_bsp::uart_put_u32(stack_used_bytes);
                rtos_bsp::uart_puts(" stack_total=");
                rtos_bsp::uart_put_u32(stack_total_bytes);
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
        taskYIELD();
    }
}

} // namespace

extern "C" void OTG_FS_IRQHandler()
{
    // Level-triggered OTG_FS IRQ: mask at NVIC until worker drains GINTSTS.
    rtos_bsp::otg_irq_disable();
    g_isr_count.fetch_add(1U, std::memory_order_relaxed);
    BaseType_t higher_woken = pdFALSE;
    if (g_usb_task_handle != nullptr)
    {
        vTaskNotifyGiveFromISR(g_usb_task_handle, &higher_woken);
    }
    portYIELD_FROM_ISR(higher_woken);
}

extern "C" void vApplicationGetIdleTaskMemory(StaticTask_t** ppxIdleTaskTCBBuffer,
                                              StackType_t** ppxIdleTaskStackBuffer,
                                              uint32_t* pulIdleTaskStackSize)
{
    *ppxIdleTaskTCBBuffer = &g_idle_tcb;
    *ppxIdleTaskStackBuffer = g_idle_stack;
    *pulIdleTaskStackSize = configMINIMAL_STACK_SIZE;
}

extern "C" void vApplicationStackOverflowHook(TaskHandle_t /*xTask*/, char* pcTaskName)
{
    asm volatile("cpsid i" ::: "memory");
    rtos_bsp::uart_puts("ERR stack_overflow task=");
    rtos_bsp::uart_puts(pcTaskName != nullptr ? pcTaskName : "?");
    rtos_bsp::uart_puts("\r\n");
    while (true)
    {
        asm volatile("wfi");
    }
}

extern "C" void freertos_assert_failed(const char* file, int line)
{
    asm volatile("cpsid i" ::: "memory");
    rtos_bsp::uart_puts("ERR freertos_assert file=");
    rtos_bsp::uart_puts(file != nullptr ? file : "?");
    rtos_bsp::uart_puts(" line=");
    rtos_bsp::uart_put_u32(static_cast<uint32_t>(line));
    rtos_bsp::uart_puts("\r\n");
    while (true)
    {
        asm volatile("wfi");
    }
}

int main()
{
    rtos_bsp::init_board();
    rtos_bsp::uart_puts("\r\n=== IRIS STM32F407 FREERTOS USB QUALIFICATION ===\r\n");

    g_usb_task_handle = xTaskCreateStatic(usb_worker_task, "iris_usb", k_usb_stack_words, nullptr,
                                          configMAX_PRIORITIES - 1U, g_usb_stack, &g_usb_tcb);
    rtos_usb::discard(xTaskCreateStatic(uart_shell_task, "uart_shell", k_uart_stack_words, nullptr,
                                        2U, g_uart_stack, &g_uart_tcb));

    vTaskStartScheduler();
    rtos_bsp::uart_puts("ERR scheduler_returned\r\n");
    while (true)
    {
        asm volatile("wfi");
    }
}
