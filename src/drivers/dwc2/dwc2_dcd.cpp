// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_dcd.cpp
/// @brief DWC2 packet DMA and peripheral interrupt state machine.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}; source links in README.md.
#include "iris/drivers/dwc2/dwc2_dcd.hpp"

#include "iris/usb/setup_packet.hpp"

#include <algorithm>

namespace iris::drivers::dwc2
{
namespace
{
// ── file-local ───────────────────────────────────────────────
[[nodiscard]] uint32_t control(usb::endpoint_address address) noexcept
{
    return address.dir() == usb::direction::in ? diepctl(address.number())
                                               : doepctl(address.number());
}
[[nodiscard]] uint32_t interrupt(usb::endpoint_address address) noexcept
{
    return address.dir() == usb::direction::in ? diepint(address.number())
                                               : doepint(address.number());
}
[[nodiscard]] uint32_t size_register(usb::endpoint_address address) noexcept
{
    return address.dir() == usb::direction::in ? dieptsiz(address.number())
                                               : doeptsiz(address.number());
}
[[nodiscard]] uint32_t dma_register(usb::endpoint_address address) noexcept
{
    return address.dir() == usb::direction::in ? diepdma(address.number())
                                               : doepdma(address.number());
}
[[nodiscard]] uint32_t mask_bit(usb::endpoint_address address) noexcept
{
    return 1U << (address.number() + (address.dir() == usb::direction::out ? 16U : 0U));
}
} // namespace
// ── construction ─────────────────────────────────────────────
dwc2_dcd::dwc2_dcd(dwc2_mmio& io, usb::speed max_speed) noexcept
    : m_io(io)
    , m_max_speed(max_speed)
{
}
// ── controller contract ──────────────────────────────────────
core::error dwc2_dcd::init() noexcept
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
    m_io.write32(k_gusbcfg, (m_io.read32(k_gusbcfg) & ~k_gusbcfg_fhmod) | k_gusbcfg_fdmod);
    m_io.delay_us(25000U);
    m_io.write32(k_dctl, k_dctl_sdis);
    m_io.write32(k_gahbcfg, k_gahbcfg_dmaen | k_gahbcfg_gintmsk);
    m_io.write32(k_dcfg, m_max_speed == usb::speed::high ? 0U : 3U);
    m_io.write32(k_grxfsiz, 512U);
    m_io.write32(k_gnptxfsiz, (64U << 16U) | 512U);
    for (uint8_t index = 0U; index < 7U; ++index)
    {
        m_io.write32(dieptxf(index), 0U);
    }
    m_io.write32(k_diepmsk, k_epint_xfrc | k_epint_ahberr);
    m_io.write32(k_doepmsk, k_epint_xfrc | k_epint_ahberr | k_epint_stup);
    m_io.write32(k_daintmsk, 0x10001U);
    m_io.write32(k_gintsts, 0xFFFFFFFFU);
    m_io.write32(k_gintmsk, k_gintsts_usbrst | k_gintsts_enumdne | k_gintsts_iepint |
                                k_gintsts_oepint | k_gintsts_usbsusp | k_gintsts_wkupint);
    for (uint8_t index = 0U; index < 16U; ++index)
    {
        endpoint& ep = m_endpoints[index];
        ep = {};
        ep.config.address =
            usb::endpoint_address{static_cast<uint8_t>(index % 8U),
                                  index < 8U ? usb::direction::out : usb::direction::in};
        ep.config.max_packet_size = 64U;
        ep.open = index % 8U == 0U;
    }
    m_io.write32(diepctl(0U), k_epctl_usbaep);
    m_io.write32(doepctl(0U), k_epctl_usbaep);
    m_address_pending = false;
    m_suspended = false;
    m_initialized = true;
    prime_setup();
    return core::error::ok;
}
core::error dwc2_dcd::connect() noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    prime_setup();
    m_io.write32(k_dctl, m_io.read32(k_dctl) & ~k_dctl_sdis);
    return core::error::ok;
}
core::error dwc2_dcd::disconnect() noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    m_io.write32(k_dctl, m_io.read32(k_dctl) | k_dctl_sdis);
    for (endpoint& ep : m_endpoints)
    {
        if (!ep.open)
        {
            continue;
        }
        if (!stop(ep))
        {
            return core::error::io_error;
        }
        if (ep.active)
        {
            finish(ep, pal::transfer_status::cancelled);
        }
    }
    m_address_pending = false;
    return core::error::ok;
}
pal::dcd_capabilities dwc2_dcd::capabilities() const noexcept
{
    return {m_max_speed, k_endpoint_count, true, false};
}
core::error dwc2_dcd::set_address(uint8_t address) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (address > 127U)
    {
        return core::error::invalid_argument;
    }
    m_address = address;
    m_address_pending = true;
    return core::error::ok;
}
core::error dwc2_dcd::open_endpoint(const pal::dcd_endpoint_config& config) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!config.address.is_valid() || config.address.number() == 0U ||
        config.address.number() >= k_endpoint_count || config.type == usb::transfer_type::control ||
        static_cast<uint8_t>(config.type) > 3U || config.max_packet_size == 0U ||
        config.max_packet_size > 1024U || config.transactions_per_microframe == 0U ||
        config.transactions_per_microframe > 3U ||
        (config.transactions_per_microframe > 1U &&
         (m_max_speed != usb::speed::high || config.type == usb::transfer_type::bulk)))
    {
        return core::error::invalid_argument;
    }
    endpoint& ep = m_endpoints[config.address.number() +
                               (config.address.dir() == usb::direction::in ? 8U : 0U)];
    if (ep.open)
    {
        return core::error::already_exists;
    }
    // Allocate a dedicated IN FIFO without overlapping live endpoint FIFOs.
    // Default profile uses 1024 words: RX 512, EP0 TX 64, remaining TX 448.
    if (config.address.dir() == usb::direction::in)
    {
        const uint16_t depth =
            static_cast<uint16_t>(std::max(16U, (static_cast<uint32_t>(config.max_packet_size) *
                                                     config.transactions_per_microframe +
                                                 3U) /
                                                    4U));
        uint16_t start = 576U;
        bool allocated = false;
        for (uint16_t candidate = 576U; candidate + depth <= 1024U; ++candidate)
        {
            bool overlap = false;
            for (const endpoint& other : m_endpoints)
            {
                if (other.open && other.fifo_depth != 0U &&
                    candidate < other.fifo_start + other.fifo_depth &&
                    candidate + depth > other.fifo_start)
                {
                    overlap = true;
                    break;
                }
            }
            if (!overlap)
            {
                start = candidate;
                allocated = true;
                break;
            }
        }
        if (!allocated)
        {
            return core::error::table_full;
        }
        ep.fifo_start = start;
        ep.fifo_depth = depth;
        m_io.write32(dieptxf(static_cast<uint8_t>(config.address.number() - 1U)),
                     (static_cast<uint32_t>(depth) << 16U) | start);
    }
    ep.config = config;
    ep.open = true;
    ep.stalled = false;
    uint32_t value = config.max_packet_size | k_epctl_usbaep | k_epctl_sd0pid |
                     (static_cast<uint32_t>(config.type) << k_epctl_eptyp_shift);
    if (config.address.dir() == usb::direction::in)
    {
        value |= static_cast<uint32_t>(config.address.number()) << 22U;
    }
    m_io.write32(control(config.address), value);
    m_io.write32(interrupt(config.address), 0xFFFFFFFFU);
    m_io.write32(k_daintmsk, m_io.read32(k_daintmsk) | mask_bit(config.address));
    return core::error::ok;
}
core::error dwc2_dcd::close_endpoint(usb::endpoint_address address) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    endpoint* ep = find(address);
    if (ep == nullptr || address.number() == 0U)
    {
        return core::error::not_found;
    }
    if (!stop(*ep))
    {
        return core::error::io_error;
    }
    if (ep->active)
    {
        finish(*ep, pal::transfer_status::cancelled);
    }
    ep->open = false;
    m_io.write32(control(address), 0U);
    m_io.write32(k_daintmsk, m_io.read32(k_daintmsk) & ~mask_bit(address));
    return core::error::ok;
}
core::error dwc2_dcd::submit_transfer(usb::endpoint_address address,
                                      std::span<uint8_t> buffer) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    endpoint* ep = find(address);
    if (ep == nullptr)
    {
        return core::error::not_found;
    }
    if (ep->active || m_events.size() + m_pending >= 60U)
    {
        return core::error::busy;
    }
    if (ep->stalled)
    {
        return core::error::stall;
    }
    if (buffer.size() > 0x7FFFFU)
    {
        return core::error::invalid_argument;
    }
    ep->buffer = buffer;
    ep->actual = 0U;
    ep->active = true;
    ++m_pending;
    program(*ep);
    return core::error::ok;
}
core::error dwc2_dcd::stall_endpoint(usb::endpoint_address address) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    endpoint* ep = find(address);
    if (ep == nullptr)
    {
        return core::error::not_found;
    }
    if (!stop(*ep))
    {
        return core::error::io_error;
    }
    if (ep->active)
    {
        finish(*ep, pal::transfer_status::stalled);
    }
    ep->stalled = true;
    m_io.write32(control(address), m_io.read32(control(address)) | k_epctl_stall);
    if (address.number() == 0U)
    {
        prime_setup();
    }
    return core::error::ok;
}
core::error dwc2_dcd::clear_stall(usb::endpoint_address address) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    endpoint* ep = find(address);
    if (ep == nullptr)
    {
        return core::error::not_found;
    }
    ep->stalled = false;
    m_io.write32(control(address),
                 (m_io.read32(control(address)) & ~k_epctl_stall) | k_epctl_sd0pid);
    return core::error::ok;
}
core::error dwc2_dcd::remote_wakeup() noexcept
{
    if (!m_initialized || !m_suspended)
    {
        return core::error::invalid_state;
    }
    m_io.write32(k_dctl, m_io.read32(k_dctl) | k_dctl_rwusig);
    m_io.delay_us(5000U); // USB-2.0 §7.1.7.7: 1..15 ms resume signalling.
    m_io.write32(k_dctl, m_io.read32(k_dctl) & ~k_dctl_rwusig);
    return core::error::ok;
}
core::error dwc2_dcd::enter_test_mode(uint8_t selector) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (selector < 1U || selector > 4U)
    {
        return core::error::invalid_argument;
    }
    m_io.write32(k_dctl, (m_io.read32(k_dctl) & ~k_dctl_tctl_mask) |
                             (static_cast<uint32_t>(selector) << k_dctl_tctl_shift));
    return core::error::ok;
}
bool dwc2_dcd::poll_event(pal::dcd_event& event) noexcept
{
    return m_events.pop(event);
}
// ── packet engine ────────────────────────────────────────────
dwc2_dcd::endpoint* dwc2_dcd::find(usb::endpoint_address address) noexcept
{
    if (!address.is_valid() || address.number() >= k_endpoint_count)
    {
        return nullptr;
    }
    endpoint& ep = m_endpoints[address.number() + (address.dir() == usb::direction::in ? 8U : 0U)];
    return ep.open ? &ep : nullptr;
}
bool dwc2_dcd::stop(endpoint& ep) noexcept
{
    const uint32_t offset = control(ep.config.address);
    const uint32_t value = m_io.read32(offset);
    if ((value & k_epctl_epena) != 0U)
    {
        m_io.write32(offset, value | k_epctl_snak | k_epctl_epdis);
        for (uint32_t count = 0U; count < 10000U; ++count)
        {
            if ((m_io.read32(offset) & k_epctl_epena) == 0U)
            {
                return true;
            }
            m_io.delay_us(1U);
        }
        return false;
    }
    return true;
}
bool dwc2_dcd::queue(const pal::dcd_event& event, bool completion) noexcept
{
    if (!completion && m_events.size() + m_pending >= m_events.capacity())
    {
        return false;
    }
    return m_events.push(event) == core::error::ok;
}
void dwc2_dcd::finish(endpoint& ep, pal::transfer_status status) noexcept
{
    pal::dcd_event event{};
    event.type = pal::dcd_event_type::transfer_complete;
    event.endpoint = ep.config.address;
    event.status = status;
    event.actual_length = ep.actual;
    if (!queue(event, true))
    {
        return;
    }
    ep.active = false;
    ep.buffer = {};
    --m_pending;
}
void dwc2_dcd::program(endpoint& ep) noexcept
{
    const usb::endpoint_address address = ep.config.address;
    const bool input = address.dir() == usb::direction::in;
    ep.length = std::min(static_cast<uint32_t>(ep.buffer.size()) - ep.actual,
                         static_cast<uint32_t>(ep.config.max_packet_size) *
                             ep.config.transactions_per_microframe);
    const uint32_t packets =
        ep.length == 0U ? 1U
                        : (ep.length + ep.config.max_packet_size - 1U) / ep.config.max_packet_size;
    ep.programmed = input ? ep.length : packets * ep.config.max_packet_size;
    if (input && ep.length != 0U)
    {
        std::copy_n(ep.buffer.data() + ep.actual, ep.length, ep.dma.data());
    }
    m_io.write32(interrupt(address), 0xFFFFFFFFU);
    uint32_t size = ep.programmed | (packets << k_tsiz_pktcnt_shift);
    if (input && ep.config.type == usb::transfer_type::isochronous)
    {
        size |= packets << 29U;
    }
    if (address.raw() == 0U)
    {
        size |= 1U << k_doeptsiz_stupcnt_shift;
    }
    m_io.write32(size_register(address), size);
    m_io.write32(dma_register(address), m_io.to_dma(ep.dma.data()));
    uint32_t value = m_io.read32(control(address)) & ~(k_epctl_epdis | k_epctl_snak);
    if (ep.config.type == usb::transfer_type::isochronous)
    {
        value &= ~(3U << 28U);
        value |= ((m_io.read32(k_dsts) >> k_dsts_fnsof_shift) & 1U) == 0U ? 1U << 29U : 1U << 28U;
    }
    m_io.write32(control(address), value | k_epctl_epena | k_epctl_cnak);
}
void dwc2_dcd::prime_setup() noexcept
{
    endpoint& ep = m_endpoints[0U];
    if (ep.active)
    {
        return;
    }
    m_io.write32(doeptsiz(0U),
                 (1U << k_doeptsiz_stupcnt_shift) | (1U << k_tsiz_pktcnt_shift) | 64U);
    m_io.write32(doepdma(0U), m_io.to_dma(ep.dma.data()));
    m_io.write32(doepctl(0U), (m_io.read32(doepctl(0U)) & ~(k_epctl_epdis | k_epctl_snak)) |
                                  k_epctl_epena | k_epctl_cnak | k_epctl_usbaep);
}
void dwc2_dcd::endpoint_irq(endpoint& ep, uint32_t flags) noexcept
{
    if (!ep.active)
    {
        return;
    }
    if ((flags & k_epint_ahberr) != 0U)
    {
        finish(ep, pal::transfer_status::failed);
        return;
    }
    if ((flags & k_epint_xfrc) == 0U)
    {
        return;
    }
    const uint32_t remaining = m_io.read32(size_register(ep.config.address)) & k_tsiz_xfrsiz_mask;
    const uint32_t moved = ep.programmed - std::min(remaining, ep.programmed);
    if (moved > ep.length)
    {
        finish(ep, pal::transfer_status::failed);
        return;
    }
    if (ep.config.address.dir() == usb::direction::out && moved != 0U)
    {
        std::copy_n(ep.dma.data(), moved, ep.buffer.data() + ep.actual);
    }
    ep.actual += moved;
    if (moved == ep.programmed && ep.actual < ep.buffer.size())
    {
        program(ep);
        return;
    }
    // USB-2.0 §9.4.6 / DD-003: apply only after the zero-length Status IN packet.
    if (ep.config.address.raw() == 0x80U && ep.buffer.empty() && m_address_pending)
    {
        m_io.write32(k_dcfg, (m_io.read32(k_dcfg) & ~k_dcfg_dad_mask) |
                                 (static_cast<uint32_t>(m_address) << k_dcfg_dad_shift));
        m_address_pending = false;
    }
    finish(ep, pal::transfer_status::completed);
    if (ep.config.address.number() == 0U)
    {
        prime_setup();
    }
}
void dwc2_dcd::handle_irq() noexcept
{
    if (!m_initialized)
    {
        return;
    }
    const uint32_t status = m_io.read32(k_gintsts) & m_io.read32(k_gintmsk);
    if ((status & k_gintsts_usbrst) != 0U)
    {
        // A bus reset quiesces endpoint DMA. DD-004 leaves endpoint configuration open.
        for (endpoint& ep : m_endpoints)
        {
            if (ep.active)
            {
                finish(ep, pal::transfer_status::cancelled);
            }
            ep.stalled = false;
            m_io.write32(control(ep.config.address),
                         m_io.read32(control(ep.config.address)) &
                             ~(k_epctl_stall | k_epctl_epena | k_epctl_epdis));
            m_io.write32(interrupt(ep.config.address), 0xFFFFFFFFU);
        }
        m_address_pending = false;
        m_suspended = false;
        m_io.write32(k_dcfg, m_io.read32(k_dcfg) & ~k_dcfg_dad_mask);
        m_io.write32(k_gintsts, k_gintsts_usbrst);
        prime_setup();
        return; // Do not act on pre-reset endpoint status snapshots.
    }
    if ((status & k_gintsts_enumdne) != 0U)
    {
        pal::dcd_event event{};
        event.type = pal::dcd_event_type::bus_reset;
        const uint32_t speed = (m_io.read32(k_dsts) & k_dsts_enumspd_mask) >> k_dsts_enumspd_shift;
        event.bus_speed = speed == 0U ? usb::speed::high : usb::speed::full;
        if (queue(event))
        {
            m_io.write32(k_gintsts, k_gintsts_enumdne);
        }
    }
    const uint32_t endpoints = m_io.read32(k_daint) & m_io.read32(k_daintmsk);
    // USB-2.0 §5.5.5: SETUP wins over stale IN/OUT completions in this IRQ snapshot.
    bool setup_received = false;
    if ((status & k_gintsts_oepint) != 0U && (endpoints & (1U << 16U)) != 0U &&
        (m_io.read32(doepint(0U)) & k_epint_stup) != 0U)
    {
        if (m_events.size() + m_pending >= m_events.capacity())
        {
            return;
        }
        const core::result<usb::setup_packet> decoded =
            usb::decode_setup(std::span<const uint8_t>{m_endpoints[0U].dma}.first(8U));
        if (!decoded)
        {
            return;
        }
        for (const uint8_t index : {uint8_t{0U}, uint8_t{8U}})
        {
            endpoint& ep = m_endpoints[index];
            if (!stop(ep))
            {
                return;
            }
            if (ep.active)
            {
                finish(ep, pal::transfer_status::cancelled);
            }
            ep.stalled = false;
            m_io.write32(control(ep.config.address),
                         (m_io.read32(control(ep.config.address)) & ~k_epctl_stall) |
                             k_epctl_sd0pid);
            m_io.write32(interrupt(ep.config.address), 0xFFFFFFFFU);
        }
        m_address_pending = false;
        pal::dcd_event event{};
        event.type = pal::dcd_event_type::setup_received;
        event.setup = decoded.value();
        if (!queue(event))
        {
            return;
        }
        setup_received = true;
        prime_setup();
    }
    for (endpoint& ep : m_endpoints)
    {
        const usb::endpoint_address address = ep.config.address;
        if (!ep.open || (setup_received && address.number() == 0U) ||
            (endpoints & mask_bit(address)) == 0U)
        {
            continue;
        }
        const uint32_t global_bit =
            address.dir() == usb::direction::in ? k_gintsts_iepint : k_gintsts_oepint;
        if ((status & global_bit) == 0U)
        {
            continue;
        }
        const uint32_t mask =
            m_io.read32(address.dir() == usb::direction::in ? k_diepmsk : k_doepmsk);
        const uint32_t flags = m_io.read32(interrupt(address)) & mask;
        m_io.write32(interrupt(address), flags);
        endpoint_irq(ep, flags);
    }
    for (const uint32_t bit : {k_gintsts_usbsusp, k_gintsts_wkupint})
    {
        if ((status & bit) == 0U)
        {
            continue;
        }
        pal::dcd_event event{};
        event.type =
            bit == k_gintsts_usbsusp ? pal::dcd_event_type::suspend : pal::dcd_event_type::resume;
        if (queue(event))
        {
            m_suspended = bit == k_gintsts_usbsusp;
            m_io.write32(k_gintsts, bit);
        }
    }
}
} // namespace iris::drivers::dwc2
