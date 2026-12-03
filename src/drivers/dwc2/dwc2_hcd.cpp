// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_hcd.cpp
/// @brief DWC2 DMA host channel state machine.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}; source links in README.md.
#include "iris/drivers/dwc2/dwc2_hcd.hpp"

#include "iris/usb/setup_packet.hpp"

#include <algorithm>
#include <cassert>

namespace iris::drivers::dwc2
{
namespace
{
// ── file-local ───────────────────────────────────────────────
constexpr uint32_t k_channel_interrupts = 0x7FFU;
[[nodiscard]] uint32_t toggle_bit(usb::endpoint_address address) noexcept
{
    return 1U << (address.number() + (address.dir() == usb::direction::in ? 16U : 0U));
}
} // namespace
// ── construction ─────────────────────────────────────────────
dwc2_hcd::dwc2_hcd(dwc2_mmio& io, std::span<dwc2_channel, k_max_channels> channels,
                   usb::speed max_speed) noexcept
    : m_io(io)
    , m_channels(channels)
    , m_max_speed(max_speed)
{
}

// ── controller contract ──────────────────────────────────────
core::error dwc2_hcd::init() noexcept
{
    if (m_pending != 0U)
    {
        return core::error::busy;
    }
    m_initialized = false;
    if (m_max_speed == usb::speed::low || !reset_core(m_io))
    {
        return core::error::io_error;
    }
    m_io.write32(k_gusbcfg, (m_io.read32(k_gusbcfg) & ~k_gusbcfg_fdmod) | k_gusbcfg_fhmod);
    m_io.delay_us(25000U);
    m_io.write32(k_gahbcfg, k_gahbcfg_dmaen | k_gahbcfg_gintmsk);
    m_io.write32(k_grxfsiz, 512U);
    m_io.write32(k_gnptxfsiz, (256U << 16U) | 512U);
    m_io.write32(k_hptxfsiz, (256U << 16U) | 768U);
    m_io.write32(k_hcfg, m_max_speed == usb::speed::full ? 1U : 0U);
    m_io.write32(k_haintmsk, 0xFFFFU);
    m_io.write32(k_gintsts, 0xFFFFFFFFU);
    m_io.write32(k_gintmsk, k_gintsts_hprtint | k_gintsts_hcint | k_gintsts_disconnint);
    m_io.write32(k_hprt, m_io.read32(k_hprt) & ~(k_hprt_write_clear | k_hprt_ppwr));
    for (dwc2_channel& channel : m_channels)
    {
        channel = {};
    }
    m_toggles.fill(0U);
    m_initialized = true;
    return core::error::ok;
}
pal::hcd_capabilities dwc2_hcd::capabilities() const noexcept
{
    return {m_max_speed, 1U, k_max_channels, true};
}
core::error dwc2_hcd::set_port_power(uint8_t port, bool on) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (port != 1U)
    {
        return core::error::not_found;
    }
    const uint32_t value = m_io.read32(k_hprt) & ~(k_hprt_write_clear | k_hprt_ppwr);
    m_io.write32(k_hprt, value | (on ? k_hprt_ppwr : 0U));
    return core::error::ok;
}
core::error dwc2_hcd::reset_port(uint8_t port) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (port != 1U)
    {
        return core::error::not_found;
    }
    if ((m_io.read32(k_hprt) & k_hprt_pcsts) == 0U)
    {
        return core::error::disconnected;
    }
    m_io.write32(k_hprt, (m_io.read32(k_hprt) & ~k_hprt_write_clear) | k_hprt_prst);
    m_io.delay_us(50000U); // USB-2.0 §7.1.7.5 reset signalling minimum.
    m_io.write32(k_hprt, m_io.read32(k_hprt) & ~(k_hprt_write_clear | k_hprt_prst));
    m_toggles.fill(0U);
    return core::error::ok;
}
core::result<pal::hcd_transfer_handle>
dwc2_hcd::submit_transfer(const pal::hcd_transfer_request& request) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!request.endpoint.is_valid() || request.max_packet_size == 0U ||
        request.max_packet_size > 1024U || request.device_address > 127U ||
        request.root_port != 1U || request.buffer.size() > 0x7FFFFU ||
        request.transactions_per_microframe == 0U || request.transactions_per_microframe > 3U ||
        static_cast<uint8_t>(request.type) > 3U ||
        (request.transactions_per_microframe > 1U &&
         (request.device_speed != usb::speed::high ||
          (request.type != usb::transfer_type::interrupt &&
           request.type != usb::transfer_type::isochronous))) ||
        request.split.hub_address > 127U || request.split.hub_port > 127U ||
        (request.split.hub_address != 0U &&
         (request.split.hub_port == 0U || request.max_packet_size > 188U)) ||
        (request.type == usb::transfer_type::control &&
         (request.setup == nullptr || request.setup->w_length != request.buffer.size())))
    {
        return core::error::invalid_argument;
    }
    // The default periodic TX FIFO holds 1024 bytes; do not overcommit it.
    if (request.endpoint.dir() == usb::direction::out &&
        (request.type == usb::transfer_type::interrupt ||
         request.type == usb::transfer_type::isochronous) &&
        static_cast<uint32_t>(request.max_packet_size) * request.transactions_per_microframe >
            1024U)
    {
        return core::error::bandwidth_exceeded;
    }
    if (m_events.size() + m_pending >= 60U)
    {
        return core::error::no_buffer;
    }
    for (const dwc2_channel& channel : m_channels)
    {
        if (channel.active && channel.request.device_address == request.device_address &&
            channel.request.endpoint == request.endpoint)
        {
            return core::error::busy;
        }
    }
    for (uint8_t index = 0U; index < k_max_channels; ++index)
    {
        dwc2_channel& channel = m_channels[index];
        if (channel.active)
        {
            continue;
        }
        channel = {};
        channel.request = request;
        if (request.type == usb::transfer_type::control)
        {
            const core::error encoded = usb::encode_setup(*request.setup, channel.setup);
            if (encoded != core::error::ok)
            {
                return encoded;
            }
        }
        channel.handle = {++m_next_handle};
        channel.active = true;
        channel.stage = request.type == usb::transfer_type::control ? 0U : 1U;
        channel.data_pid = (m_toggles[request.device_address] & toggle_bit(request.endpoint)) != 0U
                               ? pid::data1
                               : pid::data0;
        ++m_pending;
        program(index);
        return channel.handle;
    }
    return core::error::no_buffer;
}
core::error dwc2_hcd::cancel_transfer(pal::hcd_transfer_handle handle) noexcept
{
    for (uint8_t index = 0U; index < k_max_channels; ++index)
    {
        dwc2_channel& channel = m_channels[index];
        if (channel.active && channel.handle == handle)
        {
            channel.cancelling = true;
            m_io.write32(hcchar(index),
                         m_io.read32(hcchar(index)) | k_hcchar_chdis | k_hcchar_chena);
            return core::error::ok;
        }
    }
    return core::error::not_found;
}
uint16_t dwc2_hcd::frame_number() const noexcept
{
    return static_cast<uint16_t>(m_io.read32(k_hfnum) & 0x3FFFU);
}
bool dwc2_hcd::poll_event(pal::hcd_event& event) noexcept
{
    return m_events.pop(event);
}

// ── packet engine ────────────────────────────────────────────
void dwc2_hcd::program(uint8_t index) noexcept
{
    dwc2_channel& channel = m_channels[index];
    const pal::hcd_transfer_request& request = channel.request;
    const bool control = request.type == usb::transfer_type::control;
    const bool data_in =
        control ? (channel.setup[0] & 0x80U) != 0U : request.endpoint.dir() == usb::direction::in;
    channel.input = channel.stage == 0U   ? false
                    : channel.stage == 2U ? (request.buffer.empty() || !data_in)
                                          : data_in;
    channel.packet_length =
        channel.stage == 0U ? 8U
        : channel.stage == 2U
            ? 0U
            : std::min(static_cast<uint32_t>(request.buffer.size()) - channel.actual,
                       static_cast<uint32_t>(request.max_packet_size) *
                           request.transactions_per_microframe);
    const uint32_t packets =
        channel.packet_length == 0U
            ? 1U
            : (channel.packet_length + request.max_packet_size - 1U) / request.max_packet_size;
    channel.programmed_length = channel.input && channel.packet_length != 0U
                                    ? packets * request.max_packet_size
                                    : channel.packet_length;
    if (channel.complete_split && !channel.input)
    {
        // OUT payload went in SSPLIT; CSPLIT only requests the TT's handshake.
        channel.programmed_length = 0U;
    }
    if (channel.stage == 0U)
    {
        std::copy(channel.setup.begin(), channel.setup.end(), channel.dma.begin());
    }
    else if (!channel.input && channel.packet_length != 0U)
    {
        std::copy_n(request.buffer.data() + channel.actual, channel.packet_length,
                    channel.dma.data());
    }
    pid packet_pid = channel.stage == 0U   ? pid::setup_mdata
                     : channel.stage == 2U ? pid::data1
                                           : channel.data_pid;
    if (request.type == usb::transfer_type::isochronous)
    {
        packet_pid = channel.input ? (packets == 3U   ? pid::data2
                                      : packets == 2U ? pid::data1
                                                      : pid::data0)
                                   : (packets > 1U ? pid::setup_mdata : pid::data0);
    }
    uint32_t split = 0U;
    if (request.split.hub_address != 0U)
    {
        split = k_hcsplt_spltena | (3U << 14U) |
                (static_cast<uint32_t>(request.split.hub_address) << 7U) | request.split.hub_port |
                (channel.complete_split ? k_hcsplt_compsplt : 0U);
    }
    uint32_t characteristics =
        request.max_packet_size | (static_cast<uint32_t>(request.endpoint.number()) << 11U) |
        (static_cast<uint32_t>(request.type) << 18U) |
        (static_cast<uint32_t>(request.device_address) << 22U) | (packets << 20U) | k_hcchar_chena;
    if (channel.input)
    {
        characteristics |= k_hcchar_epdir_in;
    }
    if (request.device_speed == usb::speed::low)
    {
        characteristics |= 1U << 17U;
    }
    if ((frame_number() & 1U) == 0U)
    {
        characteristics |= 1U << 29U;
    }
    m_io.write32(hcint(index), k_channel_interrupts);
    // ST OTG_HS and Linux hcd.c: CHENA publishes all preceding DMA and channel writes.
    m_io.write32(hcsplt(index), split);
    m_io.write32(hctsiz(index), channel.programmed_length | (packets << 19U) |
                                    (static_cast<uint32_t>(packet_pid) << 29U));
    m_io.write32(hcdma(index), m_io.to_dma(channel.dma.data()));
    m_io.write32(hcintmsk(index), k_channel_interrupts);
    m_io.write32(hcchar(index), characteristics);
}
bool dwc2_hcd::queue(const pal::hcd_event& event, bool completion) noexcept
{
    if (!completion && m_events.size() + m_pending >= m_events.capacity())
    {
        return false;
    }
    return m_events.push(event) == core::error::ok;
}
void dwc2_hcd::finish(uint8_t index, pal::hcd_transfer_status status) noexcept
{
    dwc2_channel& channel = m_channels[index];
    if (status != pal::hcd_transfer_status::completed && channel.stage == 1U)
    {
        // CHH has returned DMA ownership, including partially completed error/cancel paths.
        const uint32_t remaining = m_io.read32(hctsiz(index)) & k_tsiz_xfrsiz_mask;
        const uint32_t moved =
            std::min(channel.packet_length,
                     channel.programmed_length - std::min(remaining, channel.programmed_length));
        if (channel.input && moved != 0U)
        {
            std::copy_n(channel.dma.data(), moved, channel.request.buffer.data() + channel.actual);
        }
        channel.actual += moved;
    }
    pal::hcd_event event{};
    event.type = pal::hcd_event_type::transfer_complete;
    event.port = channel.request.root_port;
    event.handle = channel.handle;
    event.status = status;
    event.actual_length = channel.actual;
    if (!queue(event, true))
    {
        return;
    } // Reservation makes failure unreachable.
    m_io.write32(hcintmsk(index), 0U);
    channel.active = false;
    --m_pending;
}
void dwc2_hcd::channel_irq(uint8_t index, uint32_t flags) noexcept
{
    dwc2_channel& channel = m_channels[index];
    if (!channel.active)
    {
        return;
    }
    channel.irq_flags |= flags;
    // DMA buffer ownership cannot return until hardware acknowledges channel halt.
    if ((channel.irq_flags & k_hcint_chh) == 0U)
    {
        return;
    }
    flags = channel.irq_flags;
    channel.irq_flags = 0U;
    if (channel.cancelling)
    {
        if ((flags & k_hcint_chh) != 0U)
        {
            finish(index, pal::hcd_transfer_status::cancelled);
        }
        return;
    }
    if ((flags & k_hcint_stall) != 0U)
    {
        finish(index, pal::hcd_transfer_status::stalled);
        return;
    }
    if ((flags & k_hcint_bblerr) != 0U)
    {
        finish(index, pal::hcd_transfer_status::babble);
        return;
    }
    if ((flags & k_hcint_datatglerr) != 0U)
    {
        finish(index, pal::hcd_transfer_status::data_toggle_error);
        return;
    }
    if ((flags & (k_hcint_ahberr | k_hcint_xacterr | k_hcint_frmovrun)) != 0U)
    {
        finish(index, pal::hcd_transfer_status::failed);
        return;
    }
    if ((flags & k_hcint_xfrc) == 0U)
    {
        if (channel.request.split.hub_address != 0U && (flags & k_hcint_ack) != 0U)
        {
            channel.complete_split = true;
        }
        else if ((flags & (k_hcint_nak | k_hcint_nyet | k_hcint_chh)) == 0U)
        {
            return;
        }
        if (channel.request.type == usb::transfer_type::isochronous &&
            channel.request.split.hub_address == 0U)
        {
            finish(index, pal::hcd_transfer_status::failed);
            return;
        }
        if (++channel.retries >= 32U)
        {
            finish(index, pal::hcd_transfer_status::timeout);
            return;
        }
        program(index);
        return;
    }
    const uint32_t remaining = m_io.read32(hctsiz(index)) & k_tsiz_xfrsiz_mask;
    const uint32_t moved =
        channel.complete_split && !channel.input
            ? channel.packet_length
            : channel.programmed_length - std::min(remaining, channel.programmed_length);
    channel.complete_split = false;
    channel.retries = 0U;
    if (channel.stage == 0U)
    {
        channel.stage = channel.request.buffer.empty() ? 2U : 1U;
        channel.data_pid = pid::data1;
        program(index);
        return;
    }
    if (channel.stage == 1U)
    {
        if (channel.input && moved > channel.packet_length)
        {
            finish(index, pal::hcd_transfer_status::babble);
            return;
        }
        if (channel.input && moved != 0U)
        {
            std::copy_n(channel.dma.data(), moved, channel.request.buffer.data() + channel.actual);
        }
        channel.actual += moved;
        const uint32_t packets_moved = moved / channel.request.max_packet_size +
                                       ((moved % channel.request.max_packet_size != 0U ||
                                         moved < channel.programmed_length || moved == 0U)
                                            ? 1U
                                            : 0U);
        if ((packets_moved & 1U) != 0U)
        {
            channel.data_pid = channel.data_pid == pid::data0 ? pid::data1 : pid::data0;
        }
        if (channel.request.type != usb::transfer_type::control &&
            channel.request.type != usb::transfer_type::isochronous && (packets_moved & 1U) != 0U)
        {
            m_toggles[channel.request.device_address] ^= toggle_bit(channel.request.endpoint);
        }
        if (moved == channel.programmed_length && channel.actual < channel.request.buffer.size())
        {
            program(index);
            return;
        }
        if (channel.request.type == usb::transfer_type::control)
        {
            channel.stage = 2U;
            program(index);
            return;
        }
    }
    finish(index, pal::hcd_transfer_status::completed);
}
void dwc2_hcd::handle_irq() noexcept
{
    if (!m_initialized)
    {
        return;
    }
    const uint32_t status = m_io.read32(k_gintsts) & m_io.read32(k_gintmsk);
    if ((status & k_gintsts_hprtint) != 0U)
    {
        const uint32_t port = m_io.read32(k_hprt);
        pal::hcd_event event{};
        event.port = 1U;
        uint32_t clear = 0U;
        if ((port & k_hprt_pcdet) != 0U)
        {
            event.type = pal::hcd_event_type::port_connected;
            if ((port & k_hprt_pcsts) == 0U || queue(event))
            {
                clear |= k_hprt_pcdet;
            }
        }
        if ((port & k_hprt_penchng) != 0U)
        {
            event.type = pal::hcd_event_type::port_reset_complete;
            const uint32_t speed = (port & k_hprt_pspd_mask) >> k_hprt_pspd_shift;
            event.device_speed = speed == 0U   ? usb::speed::high
                                 : speed == 2U ? usb::speed::low
                                               : usb::speed::full;
            if ((port & k_hprt_pena) == 0U || queue(event))
            {
                clear |= k_hprt_penchng;
            }
        }
        if ((port & k_hprt_pocchng) != 0U)
        {
            event.type = pal::hcd_event_type::port_overcurrent;
            if ((port & k_hprt_poca) == 0U || queue(event))
            {
                clear |= k_hprt_pocchng;
            }
        }
        m_io.write32(k_hprt, (port & ~k_hprt_write_clear) | clear);
    }
    if ((status & k_gintsts_disconnint) != 0U)
    {
        for (uint8_t index = 0U; index < k_max_channels; ++index)
        {
            if (m_channels[index].active)
            {
                const core::error cancelled = cancel_transfer(m_channels[index].handle);
                assert(cancelled == core::error::ok);
                if (cancelled != core::error::ok)
                {
                    return;
                }
            }
        }
        pal::hcd_event event{};
        event.type = pal::hcd_event_type::port_disconnected;
        event.port = 1U;
        if (queue(event))
        {
            m_io.write32(k_gintsts, k_gintsts_disconnint);
        }
        m_toggles.fill(0U);
    }
    if ((status & k_gintsts_hcint) != 0U)
    {
        const uint32_t channels = m_io.read32(k_haint) & m_io.read32(k_haintmsk);
        for (uint8_t index = 0U; index < k_max_channels; ++index)
        {
            if ((channels & (1U << index)) == 0U)
            {
                continue;
            }
            const uint32_t flags = m_io.read32(hcint(index)) & m_io.read32(hcintmsk(index));
            m_io.write32(hcint(index), flags);
            channel_irq(index, flags);
        }
    }
}
} // namespace iris::drivers::dwc2
