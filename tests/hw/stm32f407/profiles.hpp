// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file profiles.hpp
/// @brief Multi-profile STM32F407 physical USB qualification suite (all Iris device classes).

#pragma once

#include "iris/drivers/dwc2/dwc2_dcd.hpp"

#include <cstdint>

namespace qual
{

enum class profile_id : uint8_t
{
    raw = 0U,
    cdc_acm,
    msc,
    hid,
    ecm,
    ncm,
    rndis,
    uac,
    uvc,
    composite,
    dfu,
    count
};

/// @brief Map profile name string (e.g. "raw", "cdc_acm", "msc", ...) to profile_id.
[[nodiscard]] bool parse_profile(const char* name, profile_id& out) noexcept;

/// @brief Return canonical name string for a profile_id.
[[nodiscard]] const char* profile_name(profile_id id) noexcept;

/// @brief Initialize the global DWC2 DCD for STM32F407 OTG_FS Slave/FIFO mode.
void init_usb_hardware() noexcept;

/// @brief Activate a USB qualification profile (soft-disconnects previous, starts new).
[[nodiscard]] bool start_profile(profile_id id) noexcept;

/// @brief Poll the active USB stack and class pump (must be called under otg_irq_lock).
void poll_active() noexcept;

/// @brief Service OTG_FS hardware interrupt (called from OTG_FS_IRQHandler).
void handle_usb_irq() noexcept;

/// @brief Trigger a controlled soft disconnect + reconnect cycle and report recovery latency.
void test_soft_reconnect() noexcept;

/// @brief Print active profile status and endpoint/FIFO summary over UART.
void print_status() noexcept;

} // namespace qual
