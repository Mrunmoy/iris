// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_host_channel.cpp
/// @brief DWC2 host-channel programming against a register window.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. See the module README.md.

#include "iris/drivers/dwc2/dwc2_host_channel.hpp"

#include "iris/drivers/dwc2/dwc2_regs.hpp"

namespace iris::drivers::dwc2
{
namespace
{
// ── register programming ─────────────────────────────────────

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

[[nodiscard]] bool word_in_range(const std::span<volatile uint32_t> regs,
                                 const uint32_t byte_offset) noexcept
{
    return (byte_offset % 4U) == 0U && (byte_offset / 4U) < regs.size();
}

} // namespace

core::error program_host_channel(const std::span<volatile uint32_t> regs,
                                 const host_channel_config& config) noexcept
{
    return program_host_channel(register_window{regs, nullptr, nullptr}, config);
}

core::error program_host_channel(const register_window window,
                                 const host_channel_config& config) noexcept
{
    const std::span<volatile uint32_t> regs = window.words;
    if (config.max_packet_size == 0U || config.max_packet_size > 2047U || config.channel > 15U ||
        config.device_address > 127U || !config.endpoint.is_valid() ||
        config.transfer_length > 0x7FFFFU || static_cast<uint8_t>(config.data_pid) > 3U)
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

    const uint64_t pkt_count =
        config.transfer_length == 0U
            ? 1U
            : (static_cast<uint64_t>(config.transfer_length) + config.max_packet_size - 1U) /
                  config.max_packet_size;
    if (pkt_count > 0x3FFU)
    {
        return core::error::invalid_argument;
    }
    const uint32_t hctsiz_value = (config.transfer_length & 0x7FFFFU) |
                                  (static_cast<uint32_t>(pkt_count) << 19U) |
                                  ((static_cast<uint32_t>(config.data_pid) & 0x3U) << 29U);

    const auto write = [&window](const uint32_t offset, const uint32_t value) noexcept
    {
        window.words[offset / 4U] = value;
        if (window.on_write != nullptr)
        {
            window.on_write(window.context, offset, value);
        }
    };
    write(tsiz_off, hctsiz_value);
    write(dma_off, config.dma_address);
    // CHENA publishes the transfer only after size and DMA are ready.
    write(char_off, hcchar_value);
    return core::error::ok;
}

} // namespace iris::drivers::dwc2
