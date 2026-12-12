// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bsp.hpp
/// @brief STM32F407ZGT6 bare-metal BSP: 168 MHz / 48 MHz clocks, DWT, USART1, OTG_FS PHY/NVIC.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bsp
{

inline constexpr uint32_t k_sysclk_hz = 168'000'000U;
inline constexpr uint32_t k_cycles_per_us = k_sysclk_hz / 1'000'000U;
inline constexpr uintptr_t k_otg_fs_base = 0x5000'0000U;
inline constexpr uint32_t k_otg_fs_irqn = 67U;

/// @brief Initialize 168 MHz SYSCLK / 48 MHz USB clock, SysTick (1 kHz), DWT CYCCNT, USART1.
void init_board() noexcept;

/// @brief Initialize OTG_FS clocks, PA11/PA12 AF10, embedded FS PHY (NOVBUSSENS), TRDT=6.
void init_otg_fs_hw() noexcept;

/// @brief Read Cortex-M4 DWT cycle counter (168 MHz).
[[nodiscard]] inline uint32_t dwt_cycles() noexcept
{
    return *reinterpret_cast<volatile uint32_t*>(0xE000'1004U);
}

/// @brief Busy-wait for the specified microseconds using DWT CYCCNT.
void delay_us(uint32_t us) noexcept;

/// @brief Monotonic millisecond counter driven by SysTick.
[[nodiscard]] uint32_t millis() noexcept;

/// @brief Enable or disable NVIC IRQ 67 (OTG_FS).
void otg_irq_enable() noexcept;
void otg_irq_disable() noexcept;
[[nodiscard]] bool otg_irq_is_enabled() noexcept;

/// @brief RAII critical section masking only OTG_FS IRQ 67.
class otg_irq_lock final
{
public:
    otg_irq_lock() noexcept
        : m_was_enabled(otg_irq_is_enabled())
    {
        if (m_was_enabled)
        {
            otg_irq_disable();
        }
    }
    ~otg_irq_lock() noexcept
    {
        if (m_was_enabled)
        {
            otg_irq_enable();
        }
    }
    otg_irq_lock(const otg_irq_lock&) = delete;
    otg_irq_lock& operator=(const otg_irq_lock&) = delete;

private:
    bool m_was_enabled;
};

/// @brief Blocking USART1 output helpers (zero heap, no stdio).
void uart_putc(char c) noexcept;
void uart_puts(const char* s) noexcept;
void uart_put_u32(uint32_t v) noexcept;
void uart_put_hex32(uint32_t v) noexcept;

/// @brief Non-blocking USART1 line reader; returns true when a complete '\n'/'\r' line is ready.
[[nodiscard]] bool uart_poll_line(char* buf, size_t cap, size_t& len) noexcept;

/// @brief Scan the 8 KiB stack canary region and return peak stack usage in bytes.
[[nodiscard]] uint32_t stack_high_water_bytes() noexcept;

/// @brief DWT ISR & transfer-latency metrics collector (zero heap).
struct qual_metrics
{
    uint32_t isr_count{0U};
    uint64_t isr_cycles_total{0U};
    uint32_t isr_cycles_min{0xFFFF'FFFFU};
    uint32_t isr_cycles_max{0U};
    uint32_t window_start_cycles{0U};
    uint32_t window_start_ms{0U};

    uint32_t reset_start_cycles{0U};
    uint32_t last_reset_recovery_cycles{0U};
    uint32_t reset_count{0U};

    std::array<uint32_t, 256U> xfer_latency_cycles{};
    uint32_t xfer_latency_count{0U};

    void reset() noexcept;
    void record_isr(uint32_t cycles) noexcept;
    void record_xfer_latency(uint32_t cycles) noexcept;
    void print_report() const noexcept;
};

extern qual_metrics g_metrics;

} // namespace bsp
