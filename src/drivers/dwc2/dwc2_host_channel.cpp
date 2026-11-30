// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_host_channel.cpp
/// @brief DWC2 host-channel programming against a register window.

#include "iris/drivers/dwc2/dwc2_host_channel.hpp"

#include "iris/drivers/dwc2/dwc2_regs.hpp"

namespace iris::drivers::dwc2
{
namespace
{

[[nodiscard]] constexpr uint32_t ep_type_code(const usb::transfer_type type) noexcept
{
    switch (type)
    {
        case usb::transfer_type::control: return 0U;
        case usb::transfer_type::isochronous: return 1U;
        case usb::transfer_type::bulk: return 2U;
        case usb::transfer_type::interrupt: return 3U;
    }
    return 0U;
}

[[nodiscard]] bool word_in_range(const std::span<uint32_t> regs,
                                 const uint32_t byte_offset) noexcept
{
    return (byte_offset % 4U) == 0U && (byte_offset / 4U) < regs.size();
}

} // namespace

core::error program_host_channel(const std::span<uint32_t> regs,
                                 const host_channel_config& config) noexcept
{
    if (config.max_packet_size == 0U || config.channel > 15U)
    {
        return core::error::invalid_argument;
    }
    const uint32_t char_off = hcchar(config.channel);
    const uint32_t tsiz_off = hctsiz(config.channel);
    const uint32_t dma_off = hcdma(config.channel);
    if (!word_in_range(regs, char_off) || !word_in_range(regs, tsiz_off) ||
        !word_in_range(regs, dma_off))
    {
        return core::error::invalid_length;
    }

    uint32_t hcchar_value = (static_cast<uint32_t>(config.max_packet_size) & 0x7FFU) |
                            ((static_cast<uint32_t>(config.endpoint.number()) & 0xFU) << 11U) |
                            ((static_cast<uint32_t>(config.device_address) & 0x7FU) << 22U) |
                            (ep_type_code(config.type) << 18U);
    if (config.endpoint.dir() == usb::direction::in)
    {
        hcchar_value |= k_hcchar_epdir_in;
    }
    if (config.speed == usb::speed::low)
    {
        hcchar_value |= 1U << 17U; // LSDEV
    }
    hcchar_value |= k_hcchar_chena;

    const uint32_t pkt_count =
        config.max_packet_size == 0U
            ? 0U
            : (config.transfer_length + config.max_packet_size - 1U) / config.max_packet_size;
    const uint32_t hctsiz_value = (config.transfer_length & 0x7FFFFU) |
                                  ((pkt_count & 0x3FFU) << 19U) |
                                  ((static_cast<uint32_t>(config.data_pid) & 0x3U) << 29U);

    regs[char_off / 4U] = hcchar_value;
    regs[tsiz_off / 4U] = hctsiz_value;
    regs[dma_off / 4U] = config.dma_address;
    return core::error::ok;
}

} // namespace iris::drivers::dwc2
