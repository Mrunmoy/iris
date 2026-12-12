// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/drivers/chipidea/chipidea_dcd.hpp"

#include "iris/usb/setup_packet.hpp"

#include <algorithm>

namespace iris::drivers::chipidea
{
// ── file-local ───────────────────────────────────────────────
namespace
{
constexpr size_t index_of(usb::endpoint_address address) noexcept
{
    return static_cast<size_t>(address.number()) * 2U +
           (address.dir() == usb::direction::in ? 1U : 0U);
}
constexpr uint32_t endpoint_bit(size_t index) noexcept
{
    return 1U << ((index / 2U) + ((index & 1U) != 0U ? 16U : 0U));
}
constexpr uint32_t control_shift(usb::endpoint_address address) noexcept
{
    return address.dir() == usb::direction::in ? 16U : 0U;
}
} // namespace
// ── lifecycle ────────────────────────────────────────────────
core::error chipidea_dcd::init() noexcept
{
    if (m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!reset_controller(m_bus))
    {
        return core::error::io_error;
    }
    m_bus.write32(regs::USBMODE, regs::USBMODE_CM_DEVICE | regs::USBMODE_SLOM);
    m_heads = {};
    m_descriptors = {};
    m_open[0] = true;
    m_open[1] = true;
    m_heads[0].capabilities = (64U << 16U) | (1U << 15U) | (1U << 29U);
    m_heads[1].capabilities = m_heads[0].capabilities;
    m_bus.cache_clean(m_heads.data(), sizeof(m_heads));
    m_bus.write32(regs::ENDPTLISTADDR, m_bus.to_dma(m_heads.data()));
    m_bus.write32(regs::ENDPTCTRL, regs::ENDPTCTRL_RXE | regs::ENDPTCTRL_TXE);
    m_bus.write32(regs::USBSTS, 0xFFFFFFFFU);
    m_bus.write32(regs::ENDPTSETUPSTAT, 0xFFFFFFFFU);
    m_bus.write32(regs::ENDPTCOMPLETE, 0xFFFFFFFFU);
    m_bus.write32(regs::DEVICEADDR, 0U);
    m_bus.write32(regs::USBINTR, regs::USBSTS_URI | regs::USBSTS_UI | regs::USBSTS_UEI |
                                     regs::USBSTS_PCI | regs::USBSTS_SLI);
    m_initialized = true;
    return core::error::ok;
}
core::error chipidea_dcd::connect() noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_RS);
    return core::error::ok;
}
core::error chipidea_dcd::disconnect() noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) & ~regs::USBCMD_RS);
    if (!flush(0x00FF00FFU))
    {
        return core::error::io_error;
    }
    for (size_t index = 0U; index < 16U; ++index)
    {
        complete(index, pal::transfer_status::cancelled);
    }
    m_suspended = false;
    return core::error::ok;
}
pal::dcd_capabilities chipidea_dcd::capabilities() const noexcept
{
    return {usb::speed::high, 8U, false, false};
}
core::error chipidea_dcd::set_address(uint8_t address) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (address > 127U)
    {
        return core::error::invalid_argument;
    }
    // UG585 §15.5.4 / DD-003: hardware applies the address after the IN status ACK.
    m_bus.write32(regs::DEVICEADDR,
                  (static_cast<uint32_t>(address) << 25U) | regs::DEVICEADDR_USBADRA);
    return core::error::ok;
}
// ── endpoints ────────────────────────────────────────────────
core::error chipidea_dcd::validate(usb::endpoint_address address) const noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!address.is_valid() || address.number() >= 8U)
    {
        return core::error::invalid_argument;
    }
    return m_open[index_of(address)] ? core::error::ok : core::error::not_found;
}
core::error chipidea_dcd::open_endpoint(const pal::dcd_endpoint_config& config) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!config.address.is_valid() || config.address.number() == 0U ||
        config.address.number() >= 8U || config.type == usb::transfer_type::control ||
        config.max_packet_size == 0U || config.max_packet_size > 1024U ||
        config.transactions_per_microframe == 0U || config.transactions_per_microframe > 3U)
    {
        return core::error::invalid_argument;
    }
    const size_t index = index_of(config.address);
    if (m_open[index])
    {
        return core::error::already_exists;
    }
    m_heads[index] = {};
    // UG585 Table 15-4: Non-ISO endpoints must set Mult='00'.
    const uint32_t mult = config.type == usb::transfer_type::isochronous
                              ? static_cast<uint32_t>(config.transactions_per_microframe)
                              : 0U;
    m_heads[index].capabilities =
        (static_cast<uint32_t>(config.max_packet_size) << 16U) | (1U << 29U) | (mult << 30U);
    m_bus.cache_clean(&m_heads[index], sizeof(dqh));
    const uint32_t offset = regs::ENDPTCTRL + 4U * config.address.number();
    const uint32_t shift = control_shift(config.address);
    const uint32_t value = (static_cast<uint32_t>(config.type) << 2U) | (1U << 6U) | (1U << 7U);
    m_bus.write32(offset, (m_bus.read32(offset) & ~(0xFFU << shift)) | (value << shift));
    m_open[index] = true;
    return core::error::ok;
}
bool chipidea_dcd::flush(uint32_t mask) noexcept
{
    // UG585 §15.5.4 endpoint flush handshake: write ENDPTFLUSH once, wait for hardware to clear
    // ENDPTFLUSH without re-writing it, and retry only if a concurrent prime left ENDPTSTAT set.
    for (uint32_t retry = 0U; retry < 16U; ++retry)
    {
        m_bus.write32(regs::ENDPTFLUSH, mask);
        bool cleared = false;
        for (uint32_t poll = 0U; poll < 10000U; ++poll)
        {
            if ((m_bus.read32(regs::ENDPTFLUSH) & mask) == 0U)
            {
                cleared = true;
                break;
            }
        }
        if (!cleared)
        {
            return false;
        }
        if ((m_bus.read32(regs::ENDPTSTAT) & mask) == 0U &&
            (m_bus.read32(regs::ENDPTPRIME) & mask) == 0U)
        {
            m_bus.write32(regs::ENDPTCOMPLETE, mask);
            return true;
        }
    }
    return false;
}
core::error chipidea_dcd::close_endpoint(usb::endpoint_address address) noexcept
{
    const core::error error = validate(address);
    if (error != core::error::ok)
    {
        return error;
    }
    if (address.number() == 0U)
    {
        return core::error::invalid_argument;
    }
    const size_t index = index_of(address);
    if (!flush(endpoint_bit(index)))
    {
        return core::error::io_error;
    }
    complete(index, pal::transfer_status::cancelled);
    const uint32_t offset = regs::ENDPTCTRL + 4U * address.number();
    m_bus.write32(offset, m_bus.read32(offset) & ~(0x80U << control_shift(address)));
    m_open[index] = false;
    return core::error::ok;
}
core::error chipidea_dcd::submit_transfer(usb::endpoint_address address,
                                          std::span<uint8_t> buffer) noexcept
{
    const core::error error = validate(address);
    if (error != core::error::ok)
    {
        return error;
    }
    const size_t index = index_of(address);
    if (m_pending[index] || m_events.size() + m_pending_count >= 60U)
    {
        return core::error::busy;
    }
    if ((m_bus.read32(regs::ENDPTCTRL + 4U * address.number()) & (1U << control_shift(address))) !=
        0U)
    {
        return core::error::stall;
    }
    const uint32_t dma = buffer.empty() ? 0U : m_bus.to_dma(buffer.data());
    if (buffer.size() > 0x5000U - (dma & 0xFFFU))
    {
        return core::error::invalid_argument;
    }
    dtd& descriptor = m_descriptors[index];
    descriptor = {};
    descriptor.token = (static_cast<uint32_t>(buffer.size()) << 16U) | (1U << 15U) | (1U << 7U);
    descriptor.buffer_pointer[0] = dma;
    for (size_t page = 1U; page < 5U; ++page)
    {
        descriptor.buffer_pointer[page] = (dma & ~0xFFFU) + static_cast<uint32_t>(page) * 4096U;
    }
    m_bus.cache_clean(buffer.data(), buffer.size());
    m_bus.cache_clean(&descriptor, sizeof(descriptor));
    m_bus.cache_invalidate(&m_heads[index], sizeof(dqh));
    m_heads[index].next_dtd = m_bus.to_dma(&descriptor);
    m_heads[index].token = 0U;
    m_bus.cache_clean(&m_heads[index], sizeof(dqh));
    m_pending[index] = true;
    m_buffers[index] = buffer;
    ++m_pending_count;
    m_bus.write32(regs::ENDPTPRIME, endpoint_bit(index));
    return core::error::ok;
}
core::error chipidea_dcd::stall_endpoint(usb::endpoint_address address) noexcept
{
    const core::error error = validate(address);
    if (error != core::error::ok)
    {
        return error;
    }
    const uint32_t offset = regs::ENDPTCTRL + 4U * address.number();
    m_bus.write32(offset, m_bus.read32(offset) | (1U << control_shift(address)));
    return core::error::ok;
}
core::error chipidea_dcd::clear_stall(usb::endpoint_address address) noexcept
{
    const core::error error = validate(address);
    if (error != core::error::ok)
    {
        return error;
    }
    const uint32_t offset = regs::ENDPTCTRL + 4U * address.number();
    const uint32_t shift = control_shift(address);
    m_bus.write32(offset, (m_bus.read32(offset) & ~(1U << shift)) |
                              (address.number() == 0U ? 0U : (1U << (shift + 6U))));
    return core::error::ok;
}
core::error chipidea_dcd::remote_wakeup() noexcept
{
    return m_initialized ? core::error::unsupported : core::error::invalid_state;
}
core::error chipidea_dcd::enter_test_mode(uint8_t selector) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (selector < 1U || selector > 4U)
    {
        return core::error::invalid_argument;
    }
    m_bus.write32(regs::PORTSC1, (m_bus.read32(regs::PORTSC1) &
                                  ~(regs::PORTSC_W1C | (15U << regs::PORTSC_PTC_SHIFT))) |
                                     (static_cast<uint32_t>(selector) << regs::PORTSC_PTC_SHIFT));
    return core::error::ok;
}
// ── events ───────────────────────────────────────────────────
void chipidea_dcd::notify(const pal::dcd_event& event) noexcept
{
    // Reserve one queue entry for every outstanding DMA ownership return (DD-009/010).
    if (m_events.size() + m_pending_count < 64U)
    {
        if (m_events.push(event) != core::error::ok)
        {
            m_initialized = false;
        }
    }
}
void chipidea_dcd::complete(size_t index, pal::transfer_status status) noexcept
{
    if (!m_pending[index])
    {
        return;
    }
    m_bus.cache_invalidate(&m_descriptors[index], sizeof(dtd));
    const uint32_t remaining = (m_descriptors[index].token >> 16U) & 0x7FFFU;
    const uint32_t requested = static_cast<uint32_t>(m_buffers[index].size());
    pal::dcd_event event{};
    event.type = pal::dcd_event_type::transfer_complete;
    event.endpoint =
        usb::endpoint_address(static_cast<uint8_t>(index / 2U),
                              (index & 1U) != 0U ? usb::direction::in : usb::direction::out);
    event.status = status;
    event.actual_length =
        status == pal::transfer_status::cancelled ? 0U : requested - std::min(requested, remaining);
    m_bus.cache_invalidate(m_buffers[index].data(), m_buffers[index].size());
    m_pending[index] = false;
    --m_pending_count;
    notify(event);
}
void chipidea_dcd::handle_irq() noexcept
{
    if (!m_initialized)
    {
        return;
    }
    if (m_events.size() + m_pending_count >= 64U)
    {
        return;
    }
    const uint32_t status = m_bus.read32(regs::USBSTS);
    m_bus.write32(regs::USBSTS, status);
    if ((status & regs::USBSTS_URI) != 0U || m_reset_pending)
    {
        m_reset_pending = true;
        if (!flush(0x00FF00FFU))
        {
            return;
        }
        for (size_t index = 0U; index < 16U; ++index)
        {
            complete(index, pal::transfer_status::cancelled);
        }
        for (uint32_t ep = 0U; ep < 8U; ++ep)
        {
            const uint32_t offset = regs::ENDPTCTRL + ep * 4U;
            m_bus.write32(offset,
                          m_bus.read32(offset) & ~(regs::ENDPTCTRL_RXS | regs::ENDPTCTRL_TXS));
        }
        m_bus.write32(regs::ENDPTSETUPSTAT, m_bus.read32(regs::ENDPTSETUPSTAT));
        m_bus.write32(regs::ENDPTCOMPLETE, m_bus.read32(regs::ENDPTCOMPLETE));
        m_bus.write32(regs::DEVICEADDR, 0U);
        m_suspended = false;
        m_reset_pending = false;
        m_setup_pending = false;
        pal::dcd_event event{};
        event.type = pal::dcd_event_type::bus_reset;
        event.bus_speed = port_speed(m_bus.read32(regs::PORTSC1));
        notify(event);
        return;
    }
    if (((m_bus.read32(regs::ENDPTSETUPSTAT) & 1U) != 0U || m_setup_pending) &&
        m_events.size() + m_pending_count < 64U)
    {
        m_setup_pending = true;
        std::array<uint8_t, 8U> setup{};
        bool captured = false;
        // UG585 setup tripwire: acknowledge first, then retry until a stable snapshot is read.
        m_bus.write32(regs::ENDPTSETUPSTAT, 1U);
        for (uint32_t attempt = 0U; attempt < 10000U; ++attempt)
        {
            m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_SUTW);
            m_bus.cache_invalidate(&m_heads[0], sizeof(dqh));
            setup = m_heads[0].setup_buffer;
            if ((m_bus.read32(regs::USBCMD) & regs::USBCMD_SUTW) != 0U)
            {
                captured = true;
                break;
            }
        }
        m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) & ~regs::USBCMD_SUTW);
        if (!captured || !flush(0x00010001U))
        {
            return;
        }
        m_setup_pending = false;
        complete(0U, pal::transfer_status::cancelled);
        complete(1U, pal::transfer_status::cancelled);
        m_bus.write32(regs::ENDPTCTRL,
                      m_bus.read32(regs::ENDPTCTRL) & ~(regs::ENDPTCTRL_RXS | regs::ENDPTCTRL_TXS));
        const core::result<usb::setup_packet> decoded = usb::decode_setup(setup);
        if (decoded)
        {
            pal::dcd_event event{};
            event.type = pal::dcd_event_type::setup_received;
            event.setup = decoded.value();
            notify(event);
        }
    }
    const uint32_t completed = m_bus.read32(regs::ENDPTCOMPLETE);
    m_bus.write32(regs::ENDPTCOMPLETE, completed);
    for (size_t index = 0U; index < 16U; ++index)
    {
        if ((completed & endpoint_bit(index)) == 0U || !m_pending[index])
        {
            continue;
        }
        m_bus.cache_invalidate(&m_descriptors[index], sizeof(dtd));
        const uint32_t token = m_descriptors[index].token;
        if ((token & 0x80U) != 0U)
        {
            continue;
        }
        complete(index, (token & 0x28U) != 0U   ? pal::transfer_status::failed
                        : (token & 0x40U) != 0U ? pal::transfer_status::stalled
                                                : pal::transfer_status::completed);
    }
    if ((status & regs::USBSTS_SLI) != 0U && !m_suspended)
    {
        m_suspended = true;
        pal::dcd_event event{};
        event.type = pal::dcd_event_type::suspend;
        notify(event);
    }
    else if ((status & regs::USBSTS_PCI) != 0U && m_suspended &&
             (m_bus.read32(regs::PORTSC1) & (1U << 7U)) == 0U)
    {
        m_suspended = false;
        pal::dcd_event event{};
        event.type = pal::dcd_event_type::resume;
        notify(event);
    }
}
bool chipidea_dcd::poll_event(pal::dcd_event& event) noexcept
{
    return m_events.pop(event);
}
} // namespace iris::drivers::chipidea
