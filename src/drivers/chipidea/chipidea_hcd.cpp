// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/drivers/chipidea/chipidea_hcd.hpp"

#include "iris/usb/setup_packet.hpp"

#include <algorithm>

namespace iris::drivers::chipidea
{
// ── lifecycle ────────────────────────────────────────────────
core::error chipidea_hcd::init() noexcept
{
    if (m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!reset_controller(m_bus))
    {
        return core::error::io_error;
    }
    m_bus.write32(regs::USBMODE, regs::USBMODE_CM_HOST);
    m_bus.write32(regs::USBSTS, 0xFFFFFFFFU);
    m_head = {};
    m_head.endpoint_chars = 1U << 15U;
    m_head.horizontal_link = m_bus.to_dma(&m_head) | 2U;
    m_head.token = k_qtd_halted;
    m_bus.cache_clean(&m_head, sizeof(m_head));
    m_bus.write32(regs::ASYNCLISTADDR, m_bus.to_dma(&m_head));
    m_bus.write32(regs::PORTSC1,
                  m_bus.read32(regs::PORTSC1) & ~(regs::PORTSC_W1C | regs::PORTSC_PP));
    m_bus.write32(regs::USBINTR,
                  regs::USBSTS_UI | regs::USBSTS_UEI | regs::USBSTS_PCI | regs::USBSTS_AAI);
    m_bus.write32(regs::USBCMD, regs::USBCMD_RS | regs::USBCMD_ASE);
    m_initialized = true;
    return core::error::ok;
}
pal::hcd_capabilities chipidea_hcd::capabilities() const noexcept
{
    return {usb::speed::high, 1U, k_max_transfers, true};
}
core::error chipidea_hcd::set_port_power(uint8_t port, bool on) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (port != 1U)
    {
        return core::error::not_found;
    }
    const uint32_t value = m_bus.read32(regs::PORTSC1) & ~(regs::PORTSC_W1C | regs::PORTSC_PP);
    m_bus.write32(regs::PORTSC1, value | (on ? regs::PORTSC_PP : 0U));
    return core::error::ok;
}
core::error chipidea_hcd::reset_port(uint8_t port) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (port != 1U)
    {
        return core::error::not_found;
    }
    const uint32_t value = m_bus.read32(regs::PORTSC1);
    if ((value & regs::PORTSC_CCS) == 0U)
    {
        return core::error::disconnected;
    }
    // EHCI §2.3.9: PE must be zero when asserting PR. FRINDEX times the 50 ms hold.
    m_reset_frame = static_cast<uint16_t>(m_bus.read32(regs::FRINDEX) & 0x3FFFU);
    m_toggles.fill(0U);
    m_bus.write32(regs::PORTSC1, (value & ~(regs::PORTSC_W1C | regs::PORTSC_PE)) | regs::PORTSC_PR);
    m_reset_pending = true;
    return core::error::ok;
}
// ── transfers ────────────────────────────────────────────────
bool chipidea_hcd::pause_schedule() noexcept
{
    m_bus.write32(regs::USBCMD,
                  m_bus.read32(regs::USBCMD) & ~(regs::USBCMD_ASE | regs::USBCMD_IAAD));
    for (uint32_t attempt = 0U; attempt < 10000U; ++attempt)
    {
        if ((m_bus.read32(regs::USBSTS) & (1U << 15U)) == 0U)
        {
            // Once ASS is clear, no async descriptor remains owned by hardware. This also
            // retires an earlier doorbell batch before another schedule mutation.
            m_doorbell_pending = false;
            m_bus.write32(regs::USBSTS, regs::USBSTS_AAI);
            for (slot& transfer : m_slots)
            {
                if (transfer.active && transfer.cancelling)
                {
                    complete(transfer, pal::hcd_transfer_status::cancelled, 0U);
                }
            }
            return true;
        }
    }
    m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_ASE);
    return false;
}
core::result<pal::hcd_transfer_handle>
chipidea_hcd::submit_transfer(const pal::hcd_transfer_request& request) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    if (!request.endpoint.is_valid() || request.device_address > 127U ||
        request.max_packet_size == 0U || request.max_packet_size > 1024U ||
        request.transactions_per_microframe < 1U || request.transactions_per_microframe > 3U ||
        request.root_port > 1U || request.split.hub_address > 127U ||
        request.split.hub_port > 127U ||
        (request.type == usb::transfer_type::control && request.setup == nullptr))
    {
        return core::error::invalid_argument;
    }
    const uint32_t dma = request.buffer.empty() ? 0U : m_bus.to_dma(request.buffer.data());
    if (request.buffer.size() > 0x5000U - (dma & 0xFFFU))
    {
        return core::error::invalid_argument;
    }
    if (m_events.size() + m_pending_count >= 60U)
    {
        return core::error::no_buffer;
    }
    slot* selected = nullptr;
    for (slot& transfer : m_slots)
    {
        if (transfer.active && transfer.request.device_address == request.device_address &&
            transfer.request.endpoint == request.endpoint)
        {
            return core::error::busy;
        }
        if (!transfer.active && selected == nullptr)
        {
            selected = &transfer;
        }
    }
    if (selected == nullptr)
    {
        return core::error::no_buffer;
    }
    // Do not edit a cache line containing a live overlay while hardware can write it.
    if (m_doorbell_pending || !pause_schedule())
    {
        return core::error::busy;
    }
    slot& transfer = *selected;
    transfer = {};
    transfer.request = request;
    for (size_t attempt = 0U; attempt <= k_max_transfers; ++attempt)
    {
        ++m_next_handle;
        bool used = false;
        for (const slot& existing : m_slots)
        {
            if (existing.active && existing.handle.value == m_next_handle)
            {
                used = true;
            }
        }
        if (!used)
        {
            break;
        }
    }
    transfer.handle.value = m_next_handle;
    transfer.count = request.type == usb::transfer_type::control
                         ? static_cast<uint8_t>(request.buffer.empty() ? 2U : 3U)
                         : 1U;
    transfer.data_index = request.type == usb::transfer_type::control ? 1U : 0U;
    const bool control = request.type == usb::transfer_type::control;
    const bool input = control ? usb::request_direction(*request.setup) == usb::direction::in
                               : request.endpoint.dir() == usb::direction::in;
    if (control)
    {
        const core::error encoded = usb::encode_setup(*request.setup, transfer.setup);
        if (encoded != core::error::ok)
        {
            return encoded;
        }
        m_bus.cache_clean(transfer.setup.data(), transfer.setup.size());
    }
    for (uint8_t index = 0U; index < transfer.count; ++index)
    {
        qtd& descriptor = transfer.descriptors[index];
        const bool setup = control && index == 0U;
        const bool status = control && index == transfer.count - 1U;
        const uint32_t length = setup    ? 8U
                                : status ? 0U
                                         : static_cast<uint32_t>(request.buffer.size());
        const uint32_t address = setup ? m_bus.to_dma(transfer.setup.data()) : status ? 0U : dma;
        const uint32_t pid = setup ? k_qtd_pid_setup
                             : (status ? (!input || request.buffer.empty()) : input)
                                 ? k_qtd_pid_in
                                 : k_qtd_pid_out;
        const uint32_t toggle_bit = 1U << (request.endpoint.number() + (input ? 16U : 0U));
        const bool toggle =
            control ? !setup : (m_toggles[request.device_address] & toggle_bit) != 0U;
        descriptor.token = pack_qtd_token(length, true, 0U, 3U, pid, k_qtd_active, toggle);
        descriptor.buffer_pointer[0] = address;
        for (size_t page = 1U; page < 5U; ++page)
        {
            descriptor.buffer_pointer[page] =
                (address & ~0xFFFU) + static_cast<uint32_t>(page) * 4096U;
        }
        if (index + 1U < transfer.count)
        {
            descriptor.next_qtd = m_bus.to_dma(&transfer.descriptors[index + 1U]);
        }
        if (control && !setup && !status)
        {
            descriptor.alt_next_qtd = m_bus.to_dma(&transfer.descriptors[transfer.count - 1U]);
        }
    }
    const uint8_t speed = request.device_speed == usb::speed::high  ? 2U
                          : request.device_speed == usb::speed::low ? 1U
                                                                    : 0U;
    transfer.head.endpoint_chars = qh_endpoint_chars(
        request.device_address, request.endpoint.number(), speed, request.max_packet_size);
    if (control && speed != 2U)
    {
        transfer.head.endpoint_chars |= 1U << 27U;
    }
    transfer.head.endpoint_caps =
        (static_cast<uint32_t>(request.split.hub_address) << 16U) |
        (static_cast<uint32_t>(request.split.hub_port) << 23U) |
        (static_cast<uint32_t>(request.transactions_per_microframe) << 30U);
    transfer.head.next_qtd = m_bus.to_dma(&transfer.descriptors[0]);
    m_bus.cache_invalidate(&m_head, sizeof(m_head));
    transfer.head.horizontal_link = m_head.horizontal_link;
    m_bus.cache_clean(request.buffer.data(), request.buffer.size());
    m_bus.cache_clean(transfer.descriptors.data(), sizeof(transfer.descriptors));
    m_bus.cache_clean(&transfer.head, sizeof(transfer.head));
    m_head.horizontal_link = m_bus.to_dma(&transfer.head) | 2U;
    m_bus.cache_clean(&m_head, sizeof(m_head));
    transfer.active = true;
    ++m_pending_count;
    m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_ASE);
    return transfer.handle;
}
void chipidea_hcd::unlink(slot& transfer) noexcept
{
    const uint32_t target = m_bus.to_dma(&transfer.head) | 2U;
    m_bus.cache_invalidate(&m_head, sizeof(m_head));
    if (m_head.horizontal_link == target)
    {
        m_head.horizontal_link = transfer.head.horizontal_link;
        m_bus.cache_clean(&m_head, sizeof(m_head));
    }
    for (slot& predecessor : m_slots)
    {
        if (!predecessor.active || predecessor.cancelling || &predecessor == &transfer)
        {
            continue;
        }
        m_bus.cache_invalidate(&predecessor.head, sizeof(qh_32));
        if (predecessor.head.horizontal_link == target)
        {
            predecessor.head.horizontal_link = transfer.head.horizontal_link;
            m_bus.cache_clean(&predecessor.head, sizeof(qh_32));
        }
    }
}
void chipidea_hcd::ring_doorbell() noexcept
{
    if (m_doorbell_pending)
    {
        return;
    }
    for (slot& transfer : m_slots)
    {
        if (transfer.active && transfer.cancelling)
        {
            transfer.awaiting_advance = true;
            m_doorbell_pending = true;
        }
    }
    if (m_doorbell_pending)
    {
        // EHCI §2.3.1: IAAD only while ASE is enabled; stale IAA cannot retire a new batch.
        m_bus.write32(regs::USBSTS, regs::USBSTS_AAI);
        m_bus.write32(regs::USBCMD,
                      m_bus.read32(regs::USBCMD) | regs::USBCMD_ASE | regs::USBCMD_IAAD);
    }
}
core::error chipidea_hcd::cancel_transfer(pal::hcd_transfer_handle handle) noexcept
{
    if (!m_initialized)
    {
        return core::error::invalid_state;
    }
    for (slot& transfer : m_slots)
    {
        if (!transfer.active || transfer.handle != handle)
        {
            continue;
        }
        if (transfer.cancelling)
        {
            return core::error::ok;
        }
        if (!pause_schedule())
        {
            return core::error::io_error;
        }
        unlink(transfer);
        transfer.cancelling = true;
        if ((m_bus.read32(regs::USBSTS) & regs::USBSTS_HCH) != 0U)
        {
            complete(transfer, pal::hcd_transfer_status::cancelled, 0U);
        }
        else
        {
            m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_ASE);
            ring_doorbell();
        }
        return core::error::ok;
    }
    return core::error::not_found;
}
uint16_t chipidea_hcd::frame_number() const noexcept
{
    return static_cast<uint16_t>((m_bus.read32(regs::FRINDEX) >> 3U) & 0x7FFU);
}
// ── events ───────────────────────────────────────────────────
void chipidea_hcd::notify(const pal::hcd_event& event) noexcept
{
    if (m_events.size() + m_pending_count < 64U)
    {
        if (m_events.push(event) != core::error::ok)
        {
            m_initialized = false;
        }
    }
}
void chipidea_hcd::complete(slot& transfer, pal::hcd_transfer_status status,
                            uint32_t actual) noexcept
{
    pal::hcd_event event{};
    event.type = pal::hcd_event_type::transfer_complete;
    event.handle = transfer.handle;
    event.status = status;
    event.actual_length = actual;
    m_bus.cache_invalidate(transfer.request.buffer.data(), transfer.request.buffer.size());
    m_bus.cache_invalidate(transfer.descriptors.data(), sizeof(transfer.descriptors));
    const pal::hcd_transfer_request& request = transfer.request;
    if (request.type != usb::transfer_type::control)
    {
        const uint32_t bit = 1U << (request.endpoint.number() +
                                    (request.endpoint.dir() == usb::direction::in ? 16U : 0U));
        const bool toggle = (transfer.descriptors[0].token & (1U << 31U)) != 0U;
        m_toggles[request.device_address] =
            (m_toggles[request.device_address] & ~bit) | (toggle ? bit : 0U);
    }
    else if (status == pal::hcd_transfer_status::completed && request.setup != nullptr)
    {
        // USB 2.0 §9.4.1/§9.4.7: ClearFeature(ENDPOINT_HALT) and configuration reset DATA0.
        const usb::setup_packet& setup = *request.setup;
        if (setup.bm_request_type == 2U && setup.b_request == 1U && setup.w_value == 0U)
        {
            const uint32_t bit =
                1U << ((setup.w_index & 15U) + ((setup.w_index & 0x80U) != 0U ? 16U : 0U));
            m_toggles[request.device_address] &= ~bit;
        }
        if (setup.bm_request_type == 0U && setup.b_request == 9U)
        {
            m_toggles[request.device_address] = 0U;
        }
    }
    transfer.active = false;
    --m_pending_count;
    notify(event);
}
void chipidea_hcd::handle_irq() noexcept
{
    if (!m_initialized)
    {
        return;
    }
    if (m_events.size() + m_pending_count >= 64U)
    {
        return;
    }
    service_port_reset();
    const uint32_t status = m_bus.read32(regs::USBSTS);
    m_bus.write32(regs::USBSTS, status);
    const uint32_t port = m_bus.read32(regs::PORTSC1);
    if ((status & regs::USBSTS_PCI) != 0U || (port & (regs::PORTSC_CSC | regs::PORTSC_OCC)) != 0U)
    {
        pal::hcd_event event{};
        event.port = 1U;
        event.device_speed = port_speed(port);
        if ((port & regs::PORTSC_CSC) != 0U)
        {
            event.type = (port & regs::PORTSC_CCS) != 0U ? pal::hcd_event_type::port_connected
                                                         : pal::hcd_event_type::port_disconnected;
            if ((port & regs::PORTSC_CCS) == 0U)
            {
                for (slot& transfer : m_slots)
                {
                    if (transfer.active && !transfer.cancelling)
                    {
                        if (cancel_transfer(transfer.handle) != core::error::ok)
                        {
                            return;
                        }
                    }
                }
            }
            notify(event);
        }
        if ((port & regs::PORTSC_OCC) != 0U)
        {
            event.type = pal::hcd_event_type::port_overcurrent;
            notify(event);
        }
        m_bus.write32(regs::PORTSC1, port);
    }
    if ((status & regs::USBSTS_AAI) != 0U && m_doorbell_pending)
    {
        m_doorbell_pending = false;
        for (slot& transfer : m_slots)
        {
            if (transfer.active && transfer.cancelling && transfer.awaiting_advance)
            {
                complete(transfer, pal::hcd_transfer_status::cancelled, 0U);
            }
        }
        ring_doorbell();
    }
    if ((status & (regs::USBSTS_UI | regs::USBSTS_UEI)) == 0U)
    {
        return;
    }
    for (slot& transfer : m_slots)
    {
        if (!transfer.active || transfer.cancelling)
        {
            continue;
        }
        m_bus.cache_invalidate(transfer.descriptors.data(), sizeof(transfer.descriptors));
        pal::hcd_transfer_status result = pal::hcd_transfer_status::completed;
        bool done = true;
        for (uint8_t index = 0U; index < transfer.count; ++index)
        {
            const uint32_t token = transfer.descriptors[index].token;
            if ((token & 0x7CU) != 0U)
            {
                result = (token & (1U << 4U)) != 0U   ? pal::hcd_transfer_status::babble
                         : (token & (1U << 3U)) != 0U ? pal::hcd_transfer_status::crc_error
                         : (token & (1U << 5U)) != 0U ? pal::hcd_transfer_status::failed
                                                      : pal::hcd_transfer_status::stalled;
                done = true;
                break;
            }
            if ((token & k_qtd_active) != 0U)
            {
                done = false;
                break;
            }
        }
        if (!done || !pause_schedule())
        {
            continue;
        }
        const uint32_t requested = static_cast<uint32_t>(transfer.request.buffer.size());
        const uint32_t remaining =
            (transfer.descriptors[transfer.data_index].token >> 16U) & 0x7FFFU;
        unlink(transfer);
        complete(transfer, result, requested - std::min(requested, remaining));
        m_bus.write32(regs::USBCMD, m_bus.read32(regs::USBCMD) | regs::USBCMD_ASE);
    }
}
void chipidea_hcd::service_port_reset() noexcept
{
    if (!m_reset_pending || m_events.size() + m_pending_count >= 64U)
    {
        return;
    }
    uint32_t port = m_bus.read32(regs::PORTSC1);
    const uint32_t frame = m_bus.read32(regs::FRINDEX) & 0x3FFFU;
    if ((port & regs::PORTSC_PR) != 0U && ((frame - m_reset_frame) & 0x3FFFU) >= 400U)
    {
        m_bus.write32(regs::PORTSC1, port & ~(regs::PORTSC_PR | regs::PORTSC_W1C));
        port = m_bus.read32(regs::PORTSC1);
    }
    if ((port & regs::PORTSC_CCS) == 0U)
    {
        m_reset_pending = false;
        return;
    }
    if ((port & regs::PORTSC_PR) == 0U)
    {
        m_reset_pending = false;
        pal::hcd_event event{};
        event.type = pal::hcd_event_type::port_reset_complete;
        event.port = 1U;
        event.device_speed = port_speed(port);
        notify(event);
    }
}
bool chipidea_hcd::poll_event(pal::hcd_event& event) noexcept
{
    if (m_initialized)
    {
        service_port_reset();
    }
    return m_events.pop(event);
}
} // namespace iris::drivers::chipidea
