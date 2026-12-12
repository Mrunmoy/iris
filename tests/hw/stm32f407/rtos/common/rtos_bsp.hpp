// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file rtos_bsp.hpp
/// @brief STM32F407ZGT6 BSP for RTOS qualification harnesses (168 MHz / 48 MHz USB, DWT, USART1,
///        OTG_FS PHY & NVIC priority management; RTOS owns SysTick/PendSV/SVC).

#pragma once

#include <cstddef>
#include <cstdint>

namespace rtos_bsp
{

inline constexpr uint32_t k_sysclk_hz = 168'000'000U;
inline constexpr uint32_t k_cycles_per_us = k_sysclk_hz / 1'000'000U;
inline constexpr uintptr_t k_otg_fs_base = 0x5000'0000U;
inline constexpr uint32_t k_otg_fs_irqn = 67U;

/// @brief Initialize 168 MHz SYSCLK / 48 MHz USB clock, NVIC PRIGROUP=3, DWT CYCCNT, USART1.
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

/// @brief Set NVIC preemption priority (0..15) for OTG_FS IRQ 67.
void otg_irq_set_priority(uint8_t priority) noexcept;

/// @brief Enable or disable NVIC IRQ 67 (OTG_FS).
void otg_irq_enable() noexcept;
void otg_irq_disable() noexcept;

/// @brief Blocking USART1 output helpers (zero heap, no stdio).
void uart_putc(char c) noexcept;
void uart_puts(const char* s) noexcept;
void uart_put_u32(uint32_t v) noexcept;
void uart_put_hex16(uint16_t v) noexcept;

/// @brief Non-blocking USART1 line reader; returns true when a complete '\n'/'\r' line is ready.
[[nodiscard]] bool uart_poll_line(char* buf, size_t cap, size_t& len) noexcept;

/// @brief Scan the MSP stack canary region and return peak MSP stack usage in bytes.
[[nodiscard]] uint32_t msp_stack_high_water_bytes() noexcept;

} // namespace rtos_bsp
