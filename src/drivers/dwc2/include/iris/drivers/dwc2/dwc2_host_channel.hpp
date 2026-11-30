// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_host_channel.hpp
/// @brief Program a DWC2 host channel into a fake MMIO block.

#pragma once

#include "iris/core/error.hpp"
#include "iris/usb/types.hpp"

#include <cstdint>
#include <span>

namespace iris::drivers::dwc2
{

struct host_channel_config
{
    uint8_t channel{0U};
    uint8_t device_address{0U};
    usb::endpoint_address endpoint{};
    usb::transfer_type type{usb::transfer_type::control};
    usb::speed speed{usb::speed::full};
    uint16_t max_packet_size{0U};
    uint32_t transfer_length{0U};
    uint8_t data_pid{0U}; ///< 0=DATA0, 1=DATA1, 2=DATA2, 3=MDATA, 3 also SETUP in HCTSIZ.
    uint32_t dma_address{0U};
};

/// @brief Write HCCHAR/HCTSIZ/HCDMA for one channel into @p regs (byte-addressable words).
/// @param regs Flat uint32_t view of the controller register file.
/// @param config Channel programming.
[[nodiscard]] core::error program_host_channel(std::span<uint32_t> regs,
                                               const host_channel_config& config) noexcept;

} // namespace iris::drivers::dwc2
