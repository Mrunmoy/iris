// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_chipidea_hcd_dcd.cpp
/// @brief USB-HC-001 and DD-003/009 register-level DMA emulation tests.

#include "iris/device/device_stack.hpp"
#include "iris/drivers/chipidea/chipidea_dcd.hpp"
#include "iris/drivers/chipidea/chipidea_hcd.hpp"
#include "iris/usb/setup_packet.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstring>

namespace iris::drivers::chipidea::test
{
namespace
{
using core::error;

// ── emulated hardware ────────────────────────────────────────
// Addresses are page-mapped independently of host pointer width. Hardware follows only
// register-programmed DMA pointers; no driver-private fields or completion injection.
class hardware final : public mmio_bus
{
public:
    std::array<uint32_t, 128U> registers{};
    std::array<uintptr_t, 256U> pages{};
    size_t page_count{0U};
    size_t clean_count{0U};
    size_t invalidate_count{0U};
    uint32_t last_command{0U};
    uint32_t last_control{0U};
    bool reset_stuck{false};
    bool flush_stuck{false};
    uint32_t flush_delay_reads{0U};
    uint32_t flush_writes{0U};
    bool tripwire_retry{false};
    uint8_t effective_address{0U};

    uint32_t& reg(uint32_t offset) noexcept
    {
        return registers[offset / 4U];
    }
    uint32_t read32(uint32_t offset) noexcept override
    {
        if (offset == regs::USBCMD && tripwire_retry && (reg(offset) & regs::USBCMD_SUTW) != 0U)
        {
            tripwire_retry = false;
            reg(offset) &= ~regs::USBCMD_SUTW;
        }
        if (offset == regs::ENDPTFLUSH && !flush_stuck && reg(offset) != 0U)
        {
            if (flush_delay_reads > 0U)
            {
                --flush_delay_reads;
            }
            if (flush_delay_reads == 0U)
            {
                const uint32_t mask = reg(offset);
                reg(offset) = 0U;
                reg(regs::ENDPTSTAT) &= ~mask;
                reg(regs::ENDPTPRIME) &= ~mask;
            }
        }
        return reg(offset);
    }
    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        if (offset == regs::USBSTS || offset == regs::ENDPTSETUPSTAT ||
            offset == regs::ENDPTCOMPLETE)
        {
            reg(offset) &= ~value;
            return;
        }
        if (offset == regs::PORTSC1)
        {
            const uint32_t readonly = regs::PORTSC_CCS | regs::PORTSC_OCA | regs::PORTSC_PSPD_MASK;
            reg(offset) = (reg(offset) & readonly) | (value & ~(readonly | regs::PORTSC_W1C)) |
                          ((reg(offset) & regs::PORTSC_W1C) & ~value);
            return;
        }
        if (offset == regs::USBCMD)
        {
            last_command = value;
            reg(offset) = reset_stuck ? value : value & ~regs::USBCMD_RST;
            if ((value & regs::USBCMD_RS) == 0U)
            {
                reg(regs::USBSTS) |= regs::USBSTS_HCH;
            }
            else
            {
                reg(regs::USBSTS) &= ~regs::USBSTS_HCH;
            }
            if ((value & regs::USBCMD_ASE) != 0U)
            {
                reg(regs::USBSTS) |= 1U << 15U;
            }
            else
            {
                reg(regs::USBSTS) &= ~(1U << 15U);
            }
            return;
        }
        if (offset == regs::ENDPTFLUSH)
        {
            ++flush_writes;
            if (flush_stuck || flush_delay_reads > 0U)
            {
                reg(offset) = value;
            }
            else
            {
                reg(offset) = 0U;
                reg(regs::ENDPTSTAT) &= ~value;
                reg(regs::ENDPTPRIME) &= ~value;
            }
            return;
        }
        if (offset == regs::ENDPTPRIME)
        {
            reg(regs::ENDPTSTAT) |= value;
            reg(offset) = 0U;
            return;
        }
        if (offset >= regs::ENDPTCTRL)
        {
            last_control = value;
            reg(offset) = value & ~(regs::ENDPTCTRL_RXR | regs::ENDPTCTRL_TXR);
            return;
        }
        reg(offset) = value;
    }
    uint32_t to_dma(const void* pointer) noexcept override
    {
        if (pointer == nullptr)
        {
            return 0U;
        }
        const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
        const uintptr_t page = address & ~uintptr_t{0xFFFU};
        for (size_t index = 0U; index < page_count; ++index)
        {
            if (pages[index] == page)
            {
                return static_cast<uint32_t>((index + 1U) * 4096U + (address & 0xFFFU));
            }
        }
        EXPECT_LT(page_count, pages.size());
        pages[page_count++] = page;
        return static_cast<uint32_t>(page_count * 4096U + (address & 0xFFFU));
    }
    template <typename T>
    T* cpu(uint32_t dma) noexcept
    {
        const size_t page = dma / 4096U;
        EXPECT_GT(page, 0U);
        EXPECT_LE(page, page_count);
        return reinterpret_cast<T*>(pages[page - 1U] + (dma & 0xFFFU));
    }
    void cache_clean(const void*, size_t) noexcept override
    {
        ++clean_count;
    }
    void cache_invalidate(const void*, size_t) noexcept override
    {
        ++invalidate_count;
    }
    qh_32* host_head() noexcept
    {
        return cpu<qh_32>(reg(regs::ASYNCLISTADDR));
    }
    qh_32* host_transfer() noexcept
    {
        return cpu<qh_32>(host_head()->horizontal_link & ~31U);
    }
    dqh* device_heads() noexcept
    {
        return cpu<dqh>(reg(regs::ENDPTLISTADDR));
    }
    void advance() noexcept
    {
        reg(regs::USBCMD) &= ~regs::USBCMD_IAAD;
        reg(regs::USBSTS) |= regs::USBSTS_AAI;
    }
    void host_complete(uint32_t remaining = 0U, uint32_t fault = 0U) noexcept
    {
        qh_32* head = host_transfer();
        uint32_t link = head->next_qtd;
        for (uint32_t index = 0U; index < 3U && (link & 1U) == 0U; ++index)
        {
            qtd* descriptor = cpu<qtd>(link);
            const bool data = ((descriptor->token >> 16U) & 0x7FFFU) != 0U &&
                              (descriptor->token & 0x300U) != k_qtd_pid_setup;
            descriptor->token =
                (descriptor->token & ~(0x7FFF0080U)) | (data ? remaining << 16U : 0U) | fault;
            link = descriptor->next_qtd;
            if (fault != 0U)
            {
                break;
            }
        }
        reg(regs::USBSTS) |= fault != 0U ? regs::USBSTS_UEI : regs::USBSTS_UI;
    }
    void setup(const usb::setup_packet& packet) noexcept
    {
        EXPECT_EQ(usb::encode_setup(packet, device_heads()[0].setup_buffer), error::ok);
        reg(regs::ENDPTSETUPSTAT) |= 1U;
        reg(regs::USBSTS) |= regs::USBSTS_UI;
    }
    dtd* device_descriptor(uint8_t raw) noexcept
    {
        const size_t index = static_cast<size_t>(raw & 15U) * 2U + ((raw & 0x80U) != 0U ? 1U : 0U);
        return cpu<dtd>(device_heads()[index].next_dtd);
    }
    void device_complete(uint8_t raw, uint32_t remaining = 0U, uint32_t fault = 0U) noexcept
    {
        dtd* descriptor = device_descriptor(raw);
        descriptor->token = (remaining << 16U) | fault;
        const uint32_t bit = 1U << ((raw & 15U) + ((raw & 0x80U) != 0U ? 16U : 0U));
        EXPECT_NE(reg(regs::ENDPTSTAT) & bit, 0U);
        reg(regs::ENDPTSTAT) &= ~bit;
        reg(regs::ENDPTCOMPLETE) |= bit;
        reg(regs::USBSTS) |= regs::USBSTS_UI;
        if (raw == 0x80U && (reg(regs::DEVICEADDR) & regs::DEVICEADDR_USBADRA) != 0U)
        {
            effective_address = static_cast<uint8_t>(reg(regs::DEVICEADDR) >> 25U);
            reg(regs::DEVICEADDR) &= ~regs::DEVICEADDR_USBADRA;
        }
    }
};

pal::hcd_transfer_request request_for(usb::transfer_type type, std::span<uint8_t> buffer) noexcept
{
    pal::hcd_transfer_request request{};
    request.type = type;
    request.endpoint = usb::endpoint_address{0x81U};
    request.device_address = 5U;
    request.device_speed = usb::speed::high;
    request.max_packet_size = 64U;
    request.root_port = 1U;
    request.buffer = buffer;
    return request;
}

// ── host controller ──────────────────────────────────────────
TEST(ChipIdeaHost, InitPortsResetSpeedAndFrame)
{
    hardware hw;
    chipidea_hcd driver(hw);
    EXPECT_EQ(driver.set_port_power(1U, true), error::invalid_state);
    ASSERT_EQ(driver.init(), error::ok);
    EXPECT_EQ(hw.reg(regs::USBMODE), 3U);
    EXPECT_EQ(hw.host_head()->horizontal_link, hw.reg(regs::ASYNCLISTADDR) | 2U);
    EXPECT_NE(hw.host_head()->endpoint_chars & (1U << 15U), 0U);
    EXPECT_EQ(driver.capabilities().max_pending_transfers, 16U);
    EXPECT_TRUE(driver.capabilities().split_transactions);
    EXPECT_EQ(driver.set_port_power(0U, true), error::not_found);
    EXPECT_EQ(driver.reset_port(1U), error::disconnected);
    hw.reg(regs::PORTSC1) = regs::PORTSC_CCS | regs::PORTSC_CSC | regs::PORTSC_PE;
    EXPECT_EQ(driver.set_port_power(1U, true), error::ok);
    EXPECT_NE(hw.reg(regs::PORTSC1) & regs::PORTSC_CSC, 0U);
    hw.reg(regs::USBSTS) |= regs::USBSTS_PCI;
    driver.handle_irq();
    pal::hcd_event event{};
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_connected);
    EXPECT_EQ(driver.reset_port(1U), error::ok);
    EXPECT_EQ(hw.reg(regs::PORTSC1) & regs::PORTSC_PE, 0U);
    EXPECT_NE(hw.reg(regs::PORTSC1) & regs::PORTSC_PR, 0U);
    for (uint32_t speed = 0U; speed < 3U; ++speed)
    {
        ASSERT_EQ(driver.reset_port(1U), error::ok);
        hw.reg(regs::PORTSC1) = regs::PORTSC_CCS | regs::PORTSC_PE | (speed << 26U);
        hw.reg(regs::USBSTS) |= regs::USBSTS_PCI;
        driver.handle_irq();
        ASSERT_TRUE(driver.poll_event(event));
        EXPECT_EQ(event.type, pal::hcd_event_type::port_reset_complete);
        EXPECT_EQ(event.device_speed, speed == 2U   ? usb::speed::high
                                      : speed == 1U ? usb::speed::low
                                                    : usb::speed::full);
    }
    hw.reg(regs::FRINDEX) = 0x3FF8U;
    EXPECT_EQ(driver.frame_number(), 0x7FFU);
    hw.reg(regs::PORTSC1) = regs::PORTSC_CSC | regs::PORTSC_OCC | regs::PORTSC_OCA;
    hw.reg(regs::USBSTS) |= regs::USBSTS_PCI;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_disconnected);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_overcurrent);
    EXPECT_FALSE(driver.poll_event(event));
}

TEST(ChipIdeaHost, TransferLayoutsAndCompletion)
{
    hardware hw;
    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    std::array<uint8_t, 64U> buffer{};
    const usb::setup_packet setup{0x80U, 6U, 0x100U, 0U, 64U};
    for (usb::transfer_type type : {usb::transfer_type::control, usb::transfer_type::bulk,
                                    usb::transfer_type::interrupt, usb::transfer_type::isochronous})
    {
        pal::hcd_transfer_request request = request_for(type, buffer);
        request.setup = &setup;
        const core::result<pal::hcd_transfer_handle> submitted = driver.submit_transfer(request);
        ASSERT_TRUE(submitted);
        qh_32* head = hw.host_transfer();
        EXPECT_EQ(head->endpoint_chars & 0x7FU, 5U);
        EXPECT_EQ((head->endpoint_chars >> 8U) & 15U, 1U);
        EXPECT_EQ((head->endpoint_chars >> 12U) & 3U, 2U);
        EXPECT_NE(head->endpoint_chars & (1U << 14U), 0U);
        EXPECT_EQ((head->endpoint_chars >> 16U) & 0x7FFU, 64U);
        qtd* descriptor = hw.cpu<qtd>(head->next_qtd);
        if (type == usb::transfer_type::control)
        {
            EXPECT_EQ(descriptor->token & 0x300U, k_qtd_pid_setup);
            EXPECT_EQ((descriptor->token >> 16U) & 0x7FFFU, 8U);
            EXPECT_EQ(hw.cpu<uint8_t>(descriptor->buffer_pointer[0])[1], 6U);
            descriptor = hw.cpu<qtd>(descriptor->next_qtd);
            EXPECT_NE(descriptor->token & (1U << 31U), 0U);
            EXPECT_EQ(descriptor->alt_next_qtd, descriptor->next_qtd);
            qtd* status = hw.cpu<qtd>(descriptor->next_qtd);
            EXPECT_EQ(status->token & 0x300U, k_qtd_pid_out);
            EXPECT_NE(status->token & (1U << 31U), 0U);
        }
        EXPECT_EQ(descriptor->token & 0x300U, k_qtd_pid_in);
        EXPECT_EQ(descriptor->token & 0x8080U, 0x8080U);
        EXPECT_EQ(descriptor->buffer_pointer[0], hw.to_dma(buffer.data()));
        for (size_t page = 1U; page < 5U; ++page)
        {
            EXPECT_EQ(descriptor->buffer_pointer[page],
                      (descriptor->buffer_pointer[0] & ~0xFFFU) + page * 4096U);
        }
        hw.host_complete(9U);
        driver.handle_irq();
        pal::hcd_event event{};
        ASSERT_TRUE(driver.poll_event(event));
        EXPECT_EQ(event.handle, submitted.value());
        EXPECT_EQ(event.status, pal::hcd_transfer_status::completed);
        EXPECT_EQ(event.actual_length, 55U);
        EXPECT_FALSE(driver.poll_event(event));
    }
    EXPECT_GT(hw.clean_count, 0U);
    EXPECT_GT(hw.invalidate_count, 0U);
}

TEST(ChipIdeaHost, SplitErrorsCancellationAndDisconnect)
{
    hardware hw;
    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    std::array<uint8_t, 32U> buffer{};
    pal::hcd_transfer_request request = request_for(usb::transfer_type::bulk, buffer);
    request.device_speed = usb::speed::full;
    request.split = {7U, 3U};
    for (uint32_t fault : {0x40U, 0x50U, 0x48U})
    {
        const core::result<pal::hcd_transfer_handle> submitted = driver.submit_transfer(request);
        ASSERT_TRUE(submitted);
        EXPECT_EQ((hw.host_transfer()->endpoint_caps >> 16U) & 127U, 7U);
        EXPECT_EQ((hw.host_transfer()->endpoint_caps >> 23U) & 127U, 3U);
        hw.host_complete(0U, fault);
        driver.handle_irq();
        pal::hcd_event event{};
        ASSERT_TRUE(driver.poll_event(event));
        EXPECT_EQ(event.status, fault == 0x40U   ? pal::hcd_transfer_status::stalled
                                : fault == 0x50U ? pal::hcd_transfer_status::babble
                                                 : pal::hcd_transfer_status::crc_error);
    }
    const core::result<pal::hcd_transfer_handle> submitted = driver.submit_transfer(request);
    ASSERT_TRUE(submitted);
    ASSERT_EQ(driver.cancel_transfer(submitted.value()), error::ok);
    EXPECT_NE(hw.reg(regs::USBCMD) & regs::USBCMD_IAAD, 0U);
    EXPECT_NE(hw.reg(regs::USBCMD) & regs::USBCMD_ASE, 0U);
    pal::hcd_event event{};
    EXPECT_FALSE(driver.poll_event(event));
    hw.advance();
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::cancelled);
    EXPECT_EQ(driver.cancel_transfer(submitted.value()), error::not_found);
    const core::result<pal::hcd_transfer_handle> disconnected = driver.submit_transfer(request);
    ASSERT_TRUE(disconnected);
    hw.reg(regs::PORTSC1) = regs::PORTSC_CSC;
    hw.reg(regs::USBSTS) |= regs::USBSTS_PCI;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_disconnected);
    hw.advance();
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.handle, disconnected.value());
    EXPECT_EQ(event.status, pal::hcd_transfer_status::cancelled);
}

TEST(ChipIdeaHost, CapacityAndCompletionReservations)
{
    hardware hw;
    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    pal::hcd_transfer_request request = request_for(usb::transfer_type::bulk, {});
    for (uint8_t index = 0U; index < 16U; ++index)
    {
        request.device_address = index;
        ASSERT_TRUE(driver.submit_transfer(request));
    }
    request.device_address = 100U;
    EXPECT_EQ(driver.submit_transfer(request).err(), error::no_buffer);
    for (size_t index = 0U; index < 16U; ++index)
    {
        hw.host_complete();
        driver.handle_irq();
    }
    for (size_t index = 0U; index < 44U; ++index)
    {
        ASSERT_TRUE(driver.submit_transfer(request));
        hw.host_complete();
        driver.handle_irq();
    }
    EXPECT_EQ(driver.submit_transfer(request).err(), error::no_buffer);
    pal::hcd_event event{};
    size_t count = 0U;
    while (driver.poll_event(event))
    {
        ++count;
    }
    EXPECT_EQ(count, 60U);
    ASSERT_TRUE(driver.submit_transfer(request));
}

TEST(ChipIdeaHost, ResetTimingWrapAndCancellationBatches)
{
    hardware hw;
    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    hw.reg(regs::PORTSC1) = regs::PORTSC_CCS | (2U << 26U);
    hw.reg(regs::FRINDEX) = 0x3F00U;
    ASSERT_EQ(driver.reset_port(1U), error::ok);
    hw.reg(regs::FRINDEX) = (0x3F00U + 399U) & 0x3FFFU;
    pal::hcd_event event{};
    EXPECT_FALSE(driver.poll_event(event));
    EXPECT_NE(hw.reg(regs::PORTSC1) & regs::PORTSC_PR, 0U);
    hw.reg(regs::FRINDEX) = (0x3F00U + 400U) & 0x3FFFU;
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_reset_complete);
    EXPECT_EQ(hw.reg(regs::PORTSC1) & regs::PORTSC_PR, 0U);
    pal::hcd_transfer_request request = request_for(usb::transfer_type::bulk, {});
    const core::result<pal::hcd_transfer_handle> first = driver.submit_transfer(request);
    ASSERT_TRUE(first);
    request.device_address = 6U;
    const core::result<pal::hcd_transfer_handle> second = driver.submit_transfer(request);
    ASSERT_TRUE(second);
    ASSERT_EQ(driver.cancel_transfer(first.value()), error::ok);
    ASSERT_EQ(driver.cancel_transfer(second.value()), error::ok);
    // Stopping ASS for the second unlink also safely retires the first batch.
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.handle, first.value());
    hw.advance();
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.handle, second.value());
    EXPECT_EQ(event.status, pal::hcd_transfer_status::cancelled);
    EXPECT_FALSE(driver.poll_event(event));
}

TEST(ChipIdeaHost, TogglePersistenceAndNoDataControl)
{
    hardware hw;
    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    pal::hcd_transfer_request request = request_for(usb::transfer_type::bulk, {});
    ASSERT_TRUE(driver.submit_transfer(request));
    qtd* descriptor = hw.cpu<qtd>(hw.host_transfer()->next_qtd);
    EXPECT_EQ(descriptor->token & (1U << 31U), 0U);
    hw.host_complete();
    // Hardware writes back the next data toggle after the ZLP.
    descriptor->token |= 1U << 31U;
    driver.handle_irq();
    pal::hcd_event event{};
    ASSERT_TRUE(driver.poll_event(event));
    ASSERT_TRUE(driver.submit_transfer(request));
    EXPECT_NE(hw.cpu<qtd>(hw.host_transfer()->next_qtd)->token & (1U << 31U), 0U);
    hw.host_complete();
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    const usb::setup_packet setup{0U, 5U, 10U, 0U, 0U};
    request.type = usb::transfer_type::control;
    request.setup = &setup;
    ASSERT_TRUE(driver.submit_transfer(request));
    descriptor = hw.cpu<qtd>(hw.host_transfer()->next_qtd);
    EXPECT_EQ(descriptor->token & 0x300U, k_qtd_pid_setup);
    descriptor = hw.cpu<qtd>(descriptor->next_qtd);
    EXPECT_EQ(descriptor->token & 0x300U, k_qtd_pid_in);
    EXPECT_EQ((descriptor->token >> 16U) & 0x7FFFU, 0U);
    EXPECT_EQ(descriptor->next_qtd, 1U);
}

// ── real device stack ────────────────────────────────────────
class descriptors final : public device::descriptor_provider
{
public:
    std::array<uint8_t, 18U> bytes{18U,   1U,    0U,    2U, 0U, 0U, 0U, 64U, 0x34U,
                                   0x12U, 0x78U, 0x56U, 0U, 1U, 0U, 0U, 0U,  1U};
    std::array<pal::dcd_endpoint_config, 2U> configs{
        {{usb::endpoint_address{0x81U}, usb::transfer_type::bulk, 512U},
         {usb::endpoint_address{0x01U}, usb::transfer_type::bulk, 512U}}};
    core::result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t, uint16_t,
                                                      usb::speed) const noexcept override
    {
        if (type == 1U)
        {
            return std::span<const uint8_t>{bytes};
        }
        return error::not_found;
    }
    core::result<uint8_t> interface_count(uint8_t configuration) const noexcept override
    {
        if (configuration == 1U)
        {
            return uint8_t{1U};
        }
        return error::not_found;
    }
    core::result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t configuration, uint8_t interface, uint8_t alternate,
              usb::speed) const noexcept override
    {
        if (configuration == 1U && interface == 0U && alternate == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{configs};
        }
        return error::not_found;
    }
    bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return false;
    }
};
class listener final : public device::device_listener
{
public:
    size_t completions{0U};
    pal::dcd_event last{};
    void on_transfer_complete(const pal::dcd_event& event) noexcept override
    {
        ++completions;
        last = event;
    }
};

TEST(ChipIdeaDevice, RealStackEnumerationAndBulk)
{
    hardware hw;
    chipidea_dcd driver(hw);
    descriptors provider;
    device::device_stack<> stack(driver, provider);
    listener observer;
    stack.set_listener(&observer);
    ASSERT_EQ(stack.start(), error::ok);
    EXPECT_EQ(hw.reg(regs::USBMODE), 0xAU);
    EXPECT_EQ(hw.reg(regs::ENDPTLISTADDR) & 0x7FFU, 0U);
    EXPECT_EQ(hw.device_heads()[0].capabilities & (1U << 15U), 1U << 15U);
    hw.reg(regs::PORTSC1) = 2U << 26U;
    hw.reg(regs::USBSTS) |= regs::USBSTS_URI;
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.state(), device::device_state::default_);
    hw.setup({0x80U, 6U, 0x100U, 0U, 18U});
    hw.tripwire_retry = true;
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    dtd* descriptor = hw.device_descriptor(0x80U);
    EXPECT_EQ((descriptor->token >> 16U) & 0x7FFFU, 18U);
    EXPECT_EQ(
        std::memcmp(hw.cpu<uint8_t>(descriptor->buffer_pointer[0]), provider.bytes.data(), 18U), 0);
    hw.device_complete(0x80U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    hw.device_complete(0x00U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    hw.setup({0U, 5U, 42U, 0U, 0U});
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(hw.reg(regs::DEVICEADDR), (42U << 25U) | (1U << 24U));
    EXPECT_EQ(hw.effective_address, 0U);
    hw.device_complete(0x80U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(hw.effective_address, 42U);
    EXPECT_EQ(stack.state(), device::device_state::address);
    hw.setup({0U, 9U, 1U, 0U, 0U});
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    hw.device_complete(0x80U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.state(), device::device_state::configured);
    EXPECT_EQ(hw.reg(regs::ENDPTCTRL + 4U) & 0x00880088U, 0x00880088U);
    std::array<uint8_t, 32U> payload{};
    payload.fill(0xA5U);
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x81U}, payload), error::ok);
    EXPECT_EQ(hw.cpu<uint8_t>(hw.device_descriptor(0x81U)->buffer_pointer[0])[0], 0xA5U);
    hw.device_complete(0x81U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.last.actual_length, 32U);
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x01U}, payload), error::ok);
    std::fill_n(hw.cpu<uint8_t>(hw.device_descriptor(0x01U)->buffer_pointer[0]), 20U,
                uint8_t{0x3CU});
    hw.device_complete(0x01U, 12U);
    driver.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.completions, 2U);
    EXPECT_EQ(observer.last.actual_length, 20U);
    EXPECT_EQ(payload[19], 0x3CU);
    ASSERT_EQ(driver.stall_endpoint(usb::endpoint_address{0x81U}), error::ok);
    EXPECT_NE(hw.reg(regs::ENDPTCTRL + 4U) & (1U << 16U), 0U);
    ASSERT_EQ(driver.clear_stall(usb::endpoint_address{0x81U}), error::ok);
    EXPECT_EQ(hw.reg(regs::ENDPTCTRL + 4U) & (1U << 16U), 0U);
    EXPECT_NE(hw.last_control & (1U << 22U), 0U);
    ASSERT_EQ(driver.enter_test_mode(4U), error::ok);
    EXPECT_EQ((hw.reg(regs::PORTSC1) >> 16U) & 15U, 4U);
}

TEST(ChipIdeaDevice, SetupResetCloseDisconnectAndErrorsReturnOwnership)
{
    hardware hw;
    chipidea_dcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    ASSERT_EQ(driver.connect(), error::ok);
    std::array<uint8_t, 32U> payload{};
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x80U}, payload), error::ok);
    hw.setup({0U, 5U, 2U, 0U, 0U});
    driver.handle_irq();
    pal::dcd_event event{};
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::setup_received);
    const pal::dcd_endpoint_config config{usb::endpoint_address{0x81U}, usb::transfer_type::bulk,
                                          512U};
    ASSERT_EQ(driver.open_endpoint(config), error::ok);
    for (uint32_t fault : {0U, 0x40U, 0x20U})
    {
        ASSERT_EQ(driver.submit_transfer(config.address, payload), error::ok);
        hw.device_complete(0x81U, 0U, fault);
        driver.handle_irq();
        ASSERT_TRUE(driver.poll_event(event));
        EXPECT_EQ(event.status, fault == 0U      ? pal::transfer_status::completed
                                : fault == 0x40U ? pal::transfer_status::stalled
                                                 : pal::transfer_status::failed);
    }
    ASSERT_EQ(driver.submit_transfer(config.address, payload), error::ok);
    ASSERT_EQ(driver.stall_endpoint(config.address), error::ok);
    hw.reg(regs::USBSTS) |= regs::USBSTS_URI;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::bus_reset);
    EXPECT_EQ(hw.reg(regs::DEVICEADDR), 0U);
    ASSERT_EQ(driver.submit_transfer(config.address, payload), error::ok);
    ASSERT_EQ(driver.close_endpoint(config.address), error::ok);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0U}, payload), error::ok);
    ASSERT_EQ(driver.disconnect(), error::ok);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    EXPECT_FALSE(driver.poll_event(event));
}

TEST(ChipIdeaDevice, ValidationTimeoutsAndBackpressure)
{
    hardware hw;
    chipidea_dcd driver(hw);
    EXPECT_EQ(driver.connect(), error::invalid_state);
    hw.reset_stuck = true;
    EXPECT_EQ(driver.init(), error::io_error);
    hw.reset_stuck = false;
    ASSERT_EQ(driver.init(), error::ok);
    EXPECT_EQ(driver.set_address(128U), error::invalid_argument);
    EXPECT_EQ(driver.enter_test_mode(0U), error::invalid_argument);
    EXPECT_EQ(driver.enter_test_mode(5U), error::invalid_argument);
    EXPECT_EQ(driver.submit_transfer(usb::endpoint_address{0x88U}, {}), error::invalid_argument);
    EXPECT_EQ(driver.submit_transfer(usb::endpoint_address{0x81U}, {}), error::not_found);
    for (size_t index = 0U; index < 60U; ++index)
    {
        ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
        hw.device_complete(0x80U);
        driver.handle_irq();
    }
    EXPECT_EQ(driver.submit_transfer(usb::endpoint_address{0x80U}, {}), error::busy);
    pal::dcd_event event{};
    size_t count = 0U;
    while (driver.poll_event(event))
    {
        ++count;
    }
    EXPECT_EQ(count, 60U);
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
    hw.flush_stuck = true;
    EXPECT_EQ(driver.disconnect(), error::io_error);
    EXPECT_FALSE(driver.poll_event(event));
    hw.flush_stuck = false;
    EXPECT_EQ(driver.disconnect(), error::ok);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
}

TEST(ChipIdeaDevice, ResetRetryAndSuspendResume)
{
    hardware hw;
    chipidea_dcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
    hw.flush_stuck = true;
    hw.reg(regs::USBSTS) |= regs::USBSTS_URI;
    driver.handle_irq();
    pal::dcd_event event{};
    EXPECT_FALSE(driver.poll_event(event));
    hw.flush_stuck = false;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::bus_reset);
    hw.reg(regs::USBSTS) |= regs::USBSTS_SLI;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::suspend);
    hw.reg(regs::USBSTS) |= regs::USBSTS_PCI;
    driver.handle_irq();
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::resume);
    EXPECT_FALSE(driver.poll_event(event));
}

TEST(ChipIdeaHost, PreAttachedDeviceDetectedWithoutUsbstsPci)
{
    hardware hw;
    // Simulate a device already connected before init() clears USBSTS.PCI.
    hw.reg(regs::PORTSC1) = regs::PORTSC_CCS | regs::PORTSC_CSC | regs::PORTSC_PP;
    hw.reg(regs::USBSTS) = regs::USBSTS_HCH;

    chipidea_hcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);
    ASSERT_EQ(driver.set_port_power(1U, true), error::ok);
    EXPECT_EQ(hw.reg(regs::USBSTS) & regs::USBSTS_PCI, 0U);

    driver.handle_irq();
    pal::hcd_event event{};
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_connected);
    EXPECT_EQ(event.port, 1U);
    EXPECT_EQ(hw.reg(regs::PORTSC1) & regs::PORTSC_CSC, 0U);
}

TEST(ChipIdeaDevice, NonIsoMultZeroAndDelayedFlushSingleWrite)
{
    hardware hw;
    chipidea_dcd driver(hw);
    ASSERT_EQ(driver.init(), error::ok);

    // UG585 Table 15-4: Bulk & Interrupt dQH Mult (bits 31:30) must be 00; ISO uses 1..3.
    ASSERT_EQ(driver.open_endpoint(
                  {usb::endpoint_address{0x81U}, usb::transfer_type::bulk, 512U, 1U}),
              error::ok);
    ASSERT_EQ(driver.open_endpoint(
                  {usb::endpoint_address{0x82U}, usb::transfer_type::interrupt, 64U, 1U}),
              error::ok);
    ASSERT_EQ(driver.open_endpoint(
                  {usb::endpoint_address{0x83U}, usb::transfer_type::isochronous, 1024U, 2U}),
              error::ok);
    EXPECT_EQ((hw.device_heads()[3].capabilities >> 30U) & 3U, 0U);
    EXPECT_EQ((hw.device_heads()[5].capabilities >> 30U) & 3U, 0U);
    EXPECT_EQ((hw.device_heads()[7].capabilities >> 30U) & 3U, 2U);

    // Real Zynq-7020 silicon takes multiple poll reads for ENDPTFLUSH to clear; driver must
    // write ENDPTFLUSH once per attempt rather than re-triggering on every poll.
    std::array<uint8_t, 64U> payload{};
    ASSERT_EQ(driver.submit_transfer(usb::endpoint_address{0x81U}, payload), error::ok);
    hw.flush_writes = 0U;
    hw.flush_delay_reads = 5U;
    ASSERT_EQ(driver.disconnect(), error::ok);
    EXPECT_EQ(hw.flush_writes, 1U);
    EXPECT_EQ(hw.reg(regs::ENDPTSTAT), 0U);
    pal::dcd_event event{};
    ASSERT_TRUE(driver.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
}
} // namespace
} // namespace iris::drivers::chipidea::test
