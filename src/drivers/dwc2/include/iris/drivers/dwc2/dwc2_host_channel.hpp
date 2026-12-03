// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_host_channel.hpp
/// @brief Program a DWC2 host channel into a fake MMIO block.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. See the module README.md.

#pragma once

#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>
#include <span>

namespace iris::drivers::dwc2
{

// ── channel programming ─────────────────────────────────────

/// @brief HCTSIZ.PID encodings from the Synopsys DWC_otg register map.
enum class pid : uint8_t
{
    data0 = 0,
    data2 = 1,
    data1 = 2,
    setup_mdata = 3
};

/// @brief Validated host channel transfer parameters.
struct host_channel_config
{
    uint8_t channel{0U};
    uint8_t device_address{0U};
    usb::endpoint_address endpoint{};
    usb::transfer_type type{usb::transfer_type::control};
    usb::speed speed{usb::speed::full};
    uint16_t max_packet_size{0U};
    uint32_t transfer_length{0U};
    pid data_pid{pid::data0}; ///< Transfer packet identifier.
    uint32_t dma_address{0U};
};

/// @brief Register-window seam with an optional write observer for platform tracing.
struct register_window
{
    std::span<volatile uint32_t> words{}; ///< Volatile device registers.
    void* context{nullptr};               ///< Observer state; caller-owned.
    void (*on_write)(void*, uint32_t, uint32_t) noexcept {nullptr}; ///< Called after each write.
};

/// @brief Validate and program a register window, enabling the channel last.
/// @param window Register memory and optional tracing hook.
/// @param config Channel transfer parameters.
/// @return ok or invalid_argument/invalid_length without writes on validation failure.
[[nodiscard]] core::error program_host_channel(register_window window,
                                               const host_channel_config& config) noexcept;

/// @brief Write HCCHAR/HCTSIZ/HCDMA for one channel into @p regs (byte-addressable words).
/// @param regs Flat uint32_t view of the controller register file.
/// @param config Channel programming.
/// @return ok or invalid_argument/invalid_length.
[[nodiscard]] core::error program_host_channel(std::span<volatile uint32_t> regs,
                                               const host_channel_config& config) noexcept;

} // namespace iris::drivers::dwc2
