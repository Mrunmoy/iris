// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_dwc2_hcd_dcd.cpp
/// @brief Register-level DWC2 DMA hardware emulator and real device-stack integration.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS register chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. USB-CH9-001..004, USB-HOST-001,
/// USB-XFER-002; USB-2.0 §5.5.5, §9.4.6 and DD-009 completion ownership.
#include "iris/device/device_stack.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"
#include "iris/drivers/dwc2/dwc2_hcd.hpp"
#include "iris/usb/setup_packet.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace
{
using namespace iris::drivers::dwc2;
using iris::core::error;
using iris::core::result;
namespace pal = iris::pal;
namespace usb = iris::usb;

// ── register-level hardware ──────────────────────────────────
class hardware final : public dwc2_mmio
{
public:
    struct write
    {
        uint32_t offset;
        uint32_t value;
    };
    std::array<uint32_t, 1024U> regs{};
    std::array<write, 8192U> writes{};
    std::array<const void*, 128U> mappings{};
    size_t write_count{0U};
    size_t mapping_count{0U};
    uint32_t elapsed_us{0U};
    bool reset_stuck{false};
    bool idle{true};

    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        if (offset == 0x010U)
        {
            return (idle ? 0x80000000U : 0U) | (reset_stuck ? regs[offset / 4U] : 0U);
        }
        if (offset == 0x014U)
        {
            uint32_t value = regs[offset / 4U];
            if (read32(0x414U) != 0U)
            {
                value |= 1U << 25U;
            }
            if ((regs[0x440U / 4U] & 0x2AU) != 0U)
            {
                value |= 1U << 24U;
            }
            const uint32_t endpoints = read32(0x818U);
            if ((endpoints & 0xFFFFU) != 0U)
            {
                value |= 1U << 18U;
            }
            if ((endpoints & 0xFFFF0000U) != 0U)
            {
                value |= 1U << 19U;
            }
            return value;
        }
        if (offset == 0x414U)
        {
            uint32_t value = 0U;
            for (uint8_t channel = 0U; channel < 16U; ++channel)
            {
                if ((regs[hcint(channel) / 4U] & regs[hcintmsk(channel) / 4U]) != 0U)
                {
                    value |= 1U << channel;
                }
            }
            return value & regs[0x418U / 4U];
        }
        if (offset == 0x818U)
        {
            uint32_t value = 0U;
            for (uint8_t ep = 0U; ep < 8U; ++ep)
            {
                if ((regs[diepint(ep) / 4U] & regs[0x810U / 4U]) != 0U)
                {
                    value |= 1U << ep;
                }
                if ((regs[doepint(ep) / 4U] & regs[0x814U / 4U]) != 0U)
                {
                    value |= 1U << (ep + 16U);
                }
            }
            return value & regs[0x81CU / 4U];
        }
        return regs[offset / 4U];
    }
    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        if (write_count < writes.size())
        {
            writes[write_count++] = {offset, value};
        }
        uint32_t& reg = regs[offset / 4U];
        if (offset == 0x440U)
        {
            // PENA is write-one-to-disable; change bits are W1C, status bits read-only.
            reg &= ~(value & 0x2EU);
            reg = (reg & ~0x1100U) | (value & 0x1100U);
            return;
        }
        if (offset == 0x014U || (offset >= 0x508U && offset < 0x700U && (offset & 0x1FU) == 8U) ||
            (offset >= 0x908U && offset < 0xC00U && (offset & 0x1FU) == 8U))
        {
            reg &= ~value;
            return;
        }
        reg = value;
        if (offset >= 0x500U && offset < 0x700U && (offset & 0x1FU) == 0U &&
            (value & 0xC0000000U) == 0xC0000000U)
        {
            reg &= ~0x80000000U;
            regs[(offset + 8U) / 4U] |= 2U;
        }
        if (offset >= 0x900U && offset < 0xC00U && (offset & 0x1FU) == 0U &&
            (value & 0x40000000U) != 0U)
        {
            reg &= ~0xC0000000U;
            regs[(offset + 8U) / 4U] |= 2U;
        }
    }
    [[nodiscard]] uint32_t to_dma(const void* pointer) noexcept override
    {
        for (size_t index = 0U; index < mapping_count; ++index)
        {
            if (mappings[index] == pointer)
            {
                return static_cast<uint32_t>(index + 1U);
            }
        }
        if (mapping_count >= mappings.size())
        {
            ADD_FAILURE() << "DMA table exhausted";
            return 0U;
        }
        mappings[mapping_count++] = pointer;
        return static_cast<uint32_t>(mapping_count);
    }
    void delay_us(uint32_t time) noexcept override
    {
        elapsed_us += time;
    }
    [[nodiscard]] uint8_t* dma(uint32_t offset) noexcept
    {
        const uint32_t token = regs[offset / 4U];
        if (token == 0U || token > mapping_count)
        {
            ADD_FAILURE() << "Unmapped DMA";
            return nullptr;
        }
        return static_cast<uint8_t*>(const_cast<void*>(mappings[token - 1U]));
    }
    void host_complete(uint8_t channel, uint32_t flags = 3U, uint32_t remaining = 0U)
    {
        regs[hcchar(channel) / 4U] &= ~0x80000000U;
        regs[hctsiz(channel) / 4U] = (regs[hctsiz(channel) / 4U] & ~0x7FFFFU) | remaining;
        regs[hcint(channel) / 4U] |= flags;
    }
    void device_complete(usb::endpoint_address address, uint32_t remaining = 0U,
                         uint32_t flags = 1U)
    {
        const bool input = address.dir() == usb::direction::in;
        const uint32_t ctl = input ? diepctl(address.number()) : doepctl(address.number());
        const uint32_t size = input ? dieptsiz(address.number()) : doeptsiz(address.number());
        const uint32_t interrupt = input ? diepint(address.number()) : doepint(address.number());
        regs[ctl / 4U] &= ~0x80000000U;
        regs[size / 4U] = (regs[size / 4U] & ~0x7FFFFU) | remaining;
        regs[interrupt / 4U] |= flags;
    }
    void setup(const usb::setup_packet& packet)
    {
        ASSERT_NE(dma(doepdma(0U)), nullptr);
        ASSERT_EQ(usb::encode_setup(packet, {dma(doepdma(0U)), 8U}), error::ok);
        device_complete(usb::endpoint_address{0U}, 56U, 9U);
    }
};

class host_test : public ::testing::Test
{
protected:
    hardware hw{};
    std::array<dwc2_channel, 16U> channels{};
    dwc2_hcd host{hw, channels};
    pal::hcd_event event{};
    std::array<uint8_t, 128U> buffer{};
    pal::hcd_transfer_request request{};
    void SetUp() override
    {
        ASSERT_EQ(host.init(), error::ok);
        request.root_port = 1U;
        request.endpoint = usb::endpoint_address{1U};
        request.type = usb::transfer_type::bulk;
        request.max_packet_size = 64U;
        request.buffer = std::span<uint8_t>{buffer}.first(32U);
    }
};

// ── host register requirements ────────────────────────────────
TEST_F(host_test, init_port_w1c_reset_and_speed)
{
    EXPECT_EQ(hw.read32(k_gahbcfg) & 0x21U, 0x21U);
    EXPECT_NE(hw.read32(k_gusbcfg) & k_gusbcfg_fhmod, 0U);
    EXPECT_EQ(host.capabilities().max_pending_transfers, 16U);
    hw.regs[k_hprt / 4U] = k_hprt_pcsts | k_hprt_pcdet | k_hprt_pena | k_hprt_penchng | (1U << 17U);
    ASSERT_EQ(host.set_port_power(1U, true), error::ok);
    EXPECT_EQ(hw.writes[hw.write_count - 1U].value & k_hprt_write_clear, 0U);
    EXPECT_NE(hw.read32(k_hprt) & k_hprt_pena, 0U);
    ASSERT_EQ(host.reset_port(1U), error::ok);
    EXPECT_GE(hw.elapsed_us, 50000U);
    EXPECT_EQ(hw.read32(k_hprt) & k_hprt_prst, 0U);
    EXPECT_NE(hw.read32(k_hprt) & k_hprt_pcdet, 0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_connected);
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_reset_complete);
    EXPECT_EQ(event.device_speed, usb::speed::full);
    EXPECT_EQ(hw.read32(k_hprt) & (k_hprt_pcdet | k_hprt_penchng), 0U);
    EXPECT_NE(hw.read32(k_hprt) & k_hprt_pena, 0U);
    hw.regs[k_hprt / 4U] |= k_hprt_poca | k_hprt_pocchng;
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_overcurrent);
    hw.regs[k_hfnum / 4U] = 0xFFFFU;
    EXPECT_EQ(host.frame_number(), 0x3FFFU);
}
TEST_F(host_test, control_setup_data_status_and_enable_order)
{
    usb::setup_packet setup{0x80U, 6U, 0x100U, 0U, 18U};
    request.type = usb::transfer_type::control;
    request.endpoint = usb::endpoint_address{0U};
    request.setup = &setup;
    request.buffer = std::span<uint8_t>{buffer}.first(18U);
    const result<pal::hcd_transfer_handle> handle = host.submit_transfer(request);
    ASSERT_TRUE(handle);
    EXPECT_EQ(hw.read32(hctsiz(0U)), (3U << 29U) | (1U << 19U) | 8U);
    ASSERT_GE(hw.write_count, 5U);
    const size_t start = hw.write_count - 5U;
    EXPECT_EQ(hw.writes[start].offset, hcsplt(0U));
    EXPECT_EQ(hw.writes[start + 1U].offset, hctsiz(0U));
    EXPECT_EQ(hw.writes[start + 2U].offset, hcdma(0U));
    EXPECT_EQ(hw.writes[start + 3U].offset, hcintmsk(0U));
    EXPECT_EQ(hw.writes[start + 4U].offset, hcchar(0U));
    EXPECT_EQ(hw.dma(hcdma(0U))[1], 6U);
    hw.host_complete(0U);
    host.handle_irq();
    EXPECT_EQ(hw.read32(hctsiz(0U)) >> 29U, 2U);
    EXPECT_NE(hw.read32(hcchar(0U)) & k_hcchar_epdir_in, 0U);
    std::fill_n(hw.dma(hcdma(0U)), 18U, 0xA5U);
    hw.host_complete(0U, 3U, 46U);
    host.handle_irq();
    EXPECT_EQ(hw.read32(hctsiz(0U)), (2U << 29U) | (1U << 19U));
    EXPECT_FALSE(host.poll_event(event));
    hw.host_complete(0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.handle, handle.value());
    EXPECT_EQ(event.actual_length, 18U);
    EXPECT_EQ(buffer[17], 0xA5U);
    EXPECT_FALSE(host.poll_event(event));
}
TEST_F(host_test, bulk_interrupt_iso_split_stall_and_halt)
{
    for (const usb::transfer_type type :
         {usb::transfer_type::bulk, usb::transfer_type::interrupt, usb::transfer_type::isochronous})
    {
        request.type = type;
        const result<pal::hcd_transfer_handle> handle = host.submit_transfer(request);
        ASSERT_TRUE(handle);
        EXPECT_EQ((hw.read32(hcchar(0U)) >> 18U) & 3U, static_cast<uint32_t>(type));
        hw.host_complete(0U);
        host.handle_irq();
        ASSERT_TRUE(host.poll_event(event));
        EXPECT_EQ(event.actual_length, 32U);
    }
    request.type = usb::transfer_type::bulk;
    request.split = {4U, 2U};
    ASSERT_TRUE(host.submit_transfer(request));
    EXPECT_EQ(hw.read32(hcsplt(0U)), k_hcsplt_spltena | (3U << 14U) | (4U << 7U) | 2U);
    hw.host_complete(0U, k_hcint_ack | k_hcint_chh);
    host.handle_irq();
    EXPECT_NE(hw.read32(hcsplt(0U)) & k_hcsplt_compsplt, 0U);
    EXPECT_FALSE(host.poll_event(event));
    hw.host_complete(0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::completed);
    request.split = {};
    ASSERT_TRUE(host.submit_transfer(request));
    hw.host_complete(0U, k_hcint_stall | k_hcint_chh);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::stalled);
    const result<pal::hcd_transfer_handle> handle = host.submit_transfer(request);
    ASSERT_TRUE(handle);
    ASSERT_EQ(host.cancel_transfer(handle.value()), error::ok);
    EXPECT_EQ(hw.writes[hw.write_count - 1U].value & 0xC0000000U, 0xC0000000U);
    EXPECT_FALSE(host.poll_event(event));
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::cancelled);
    EXPECT_FALSE(host.poll_event(event));
    EXPECT_EQ(host.cancel_transfer(handle.value()), error::not_found);
}
TEST_F(host_test, short_dma_packets_errors_disconnect_and_reservations)
{
    request.endpoint = usb::endpoint_address{0x81U};
    request.buffer = buffer;
    ASSERT_TRUE(host.submit_transfer(request));
    std::fill_n(hw.dma(hcdma(0U)), 64U, 0x11U);
    hw.host_complete(0U);
    host.handle_irq();
    EXPECT_FALSE(host.poll_event(event));
    std::fill_n(hw.dma(hcdma(0U)), 3U, 0x22U);
    hw.host_complete(0U, 3U, 61U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.actual_length, 67U);
    EXPECT_EQ(buffer[63U], 0x11U);
    EXPECT_EQ(buffer[66U], 0x22U);
    EXPECT_EQ(buffer[67U], 0U);
    for (const uint32_t flag : {k_hcint_bblerr, k_hcint_xacterr})
    {
        ASSERT_TRUE(host.submit_transfer(request));
        hw.host_complete(0U, flag | k_hcint_chh);
        host.handle_irq();
        ASSERT_TRUE(host.poll_event(event));
        EXPECT_NE(event.status, pal::hcd_transfer_status::completed);
    }
    ASSERT_TRUE(host.submit_transfer(request));
    hw.regs[k_gintsts / 4U] |= k_gintsts_disconnint;
    host.handle_irq();
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.type, pal::hcd_event_type::port_disconnected);
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::cancelled);
    request.buffer = {};
    for (uint32_t count = 0U; count < 60U; ++count)
    {
        ASSERT_TRUE(host.submit_transfer(request));
        hw.host_complete(0U, 3U, 64U);
        host.handle_irq();
    }
    EXPECT_EQ(host.submit_transfer(request).err(), error::no_buffer);
    for (uint32_t count = 0U; count < 60U; ++count)
    {
        ASSERT_TRUE(host.poll_event(event));
    }
    EXPECT_FALSE(host.poll_event(event));
}
TEST(dwc2_initialization, bounded_reset_timeout)
{
    hardware hw{};
    hw.idle = false;
    std::array<dwc2_channel, 16U> channels{};
    dwc2_hcd host{hw, channels};
    dwc2_dcd device{hw};
    EXPECT_EQ(host.init(), error::io_error);
    EXPECT_EQ(device.init(), error::io_error);
    hw.idle = true;
    hw.reset_stuck = true;
    EXPECT_EQ(host.init(), error::io_error);
    EXPECT_EQ(device.init(), error::io_error);
    EXPECT_EQ(device.connect(), error::invalid_state);
}

// ── real Chapter 9 stack ─────────────────────────────────────
class descriptors final : public iris::device::descriptor_provider
{
public:
    const std::array<uint8_t, 18U> device{18U, 1U, 0U, 2U, 0U, 0U, 0U, 64U, 9U,
                                          18U, 1U, 0U, 0U, 1U, 0U, 0U, 0U,  1U};
    const std::array<pal::dcd_endpoint_config, 2U> endpoints_table{
        pal::dcd_endpoint_config{usb::endpoint_address{1U}, usb::transfer_type::bulk, 64U},
        pal::dcd_endpoint_config{usb::endpoint_address{0x81U}, usb::transfer_type::bulk, 64U}};
    [[nodiscard]] result<std::span<const uint8_t>> descriptor(uint8_t type, uint8_t index, uint16_t,
                                                              usb::speed) const noexcept override
    {
        if (type == 1U && index == 0U)
        {
            return std::span<const uint8_t>{device};
        }
        return error::not_found;
    }
    [[nodiscard]] result<uint8_t> interface_count(uint8_t config) const noexcept override
    {
        if (config == 1U)
        {
            return uint8_t{1U};
        }
        return error::not_found;
    }
    [[nodiscard]] result<std::span<const pal::dcd_endpoint_config>>
    endpoints(uint8_t config, uint8_t iface, uint8_t alternate, usb::speed) const noexcept override
    {
        if (config == 1U && iface == 0U && alternate == 0U)
        {
            return std::span<const pal::dcd_endpoint_config>{endpoints_table};
        }
        return error::not_found;
    }
    [[nodiscard]] bool self_powered(uint8_t) const noexcept override
    {
        return false;
    }
    [[nodiscard]] bool remote_wakeup_supported(uint8_t) const noexcept override
    {
        return true;
    }
};
class listener final : public iris::device::device_listener
{
public:
    pal::dcd_event last{};
    uint32_t count{0U};
    void on_transfer_complete(const pal::dcd_event& event) noexcept override
    {
        last = event;
        ++count;
    }
    [[nodiscard]] bool test_mode_supported(uint8_t selector) const noexcept override
    {
        return selector >= 1U && selector <= 4U;
    }
};
class device_test : public ::testing::Test
{
protected:
    hardware hw{};
    dwc2_dcd controller{hw};
    descriptors source{};
    iris::device::device_stack<> stack{controller, source};
    listener observer{};
    void SetUp() override
    {
        stack.set_listener(&observer);
        ASSERT_EQ(stack.start(), error::ok);
        hw.regs[k_gintsts / 4U] |= k_gintsts_usbrst;
        controller.handle_irq();
        hw.regs[k_dsts / 4U] = 0U;
        hw.regs[k_gintsts / 4U] |= k_gintsts_enumdne;
        controller.handle_irq();
        ASSERT_EQ(stack.poll(), error::ok);
        ASSERT_EQ(stack.state(), iris::device::device_state::default_);
    }
    void setup(const usb::setup_packet& packet)
    {
        hw.setup(packet);
        controller.handle_irq();
        ASSERT_EQ(stack.poll(), error::ok);
    }
    void complete(uint8_t address, uint32_t remaining = 0U)
    {
        hw.device_complete(usb::endpoint_address{address}, remaining);
        controller.handle_irq();
        ASSERT_EQ(stack.poll(), error::ok);
    }
    void configure()
    {
        setup({0U, 5U, 7U, 0U, 0U});
        complete(0x80U);
        setup({0U, 9U, 1U, 0U, 0U});
        complete(0x80U);
        ASSERT_EQ(stack.configuration(), 1U);
    }
};
TEST_F(device_test, enumerate_descriptor_deferred_address_configuration_and_bulk)
{
    EXPECT_EQ(hw.read32(k_gusbcfg) & k_gusbcfg_fdmod, k_gusbcfg_fdmod);
    EXPECT_EQ(hw.read32(k_dctl) & k_dctl_sdis, 0U);
    EXPECT_EQ(stack.bus_speed(), usb::speed::high);
    setup({0x80U, 6U, 0x100U, 0U, 18U});
    EXPECT_EQ(hw.read32(dieptsiz(0U)) & 0x7FFFFU, 18U);
    EXPECT_TRUE(std::equal(source.device.begin(), source.device.end(), hw.dma(diepdma(0U))));
    size_t enable = 0U;
    for (size_t index = 0U; index < hw.write_count; ++index)
    {
        if (hw.writes[index].offset == diepctl(0U) &&
            (hw.writes[index].value & k_epctl_epena) != 0U)
        {
            enable = index;
        }
    }
    ASSERT_GE(enable, 2U);
    EXPECT_EQ(hw.writes[enable - 2U].offset, dieptsiz(0U));
    EXPECT_EQ(hw.writes[enable - 1U].offset, diepdma(0U));
    complete(0x80U);
    complete(0U, 64U);
    setup({0U, 5U, 7U, 0U, 0U});
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 0U);
    EXPECT_EQ(hw.read32(dieptsiz(0U)), 1U << 19U);
    complete(0x80U);
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 7U << 4U);
    EXPECT_EQ(stack.address(), 7U);
    setup({0U, 9U, 1U, 0U, 0U});
    complete(0x80U);
    EXPECT_EQ(stack.state(), iris::device::device_state::configured);
    EXPECT_NE(hw.read32(doepctl(1U)) & k_epctl_usbaep, 0U);
    std::array<uint8_t, 19U> out{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{1U}, out), error::ok);
    std::fill_n(hw.dma(doepdma(1U)), 19U, 0x5AU);
    complete(1U, 45U);
    EXPECT_EQ(out[18U], 0x5AU);
    EXPECT_EQ(observer.last.actual_length, 19U);
    std::array<uint8_t, 11U> in{};
    in.fill(0xA5U);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, in), error::ok);
    EXPECT_TRUE(std::equal(in.begin(), in.end(), hw.dma(diepdma(1U))));
    complete(0x81U);
    EXPECT_EQ(observer.last.actual_length, 11U);
    EXPECT_EQ(observer.count, 2U);
    ASSERT_EQ(stack.halt_endpoint(usb::endpoint_address{0x81U}), error::ok);
    EXPECT_NE(hw.read32(diepctl(1U)) & k_epctl_stall, 0U);
    ASSERT_EQ(stack.clear_endpoint_halt(usb::endpoint_address{0x81U}), error::ok);
    EXPECT_EQ(hw.read32(diepctl(1U)) & k_epctl_stall, 0U);
    EXPECT_NE(hw.read32(diepctl(1U)) & k_epctl_sd0pid, 0U);
    setup({0U, 3U, 2U, 0x100U, 0U});
    EXPECT_EQ(hw.read32(k_dctl) & k_dctl_tctl_mask, 0U);
    complete(0x80U);
    EXPECT_EQ(hw.read32(k_dctl) & k_dctl_tctl_mask, 1U << 4U);
    EXPECT_EQ(controller.enter_test_mode(0U), error::invalid_argument);
    EXPECT_EQ(controller.enter_test_mode(5U), error::invalid_argument);
}
TEST_F(device_test, setup_aborts_status_and_does_not_commit_stale_address)
{
    setup({0U, 5U, 11U, 0U, 0U});
    hw.device_complete(
        usb::endpoint_address{0x80U}); // Stale completion simultaneous with new SETUP.
    setup({0x80U, 6U, 0x100U, 0U, 18U});
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 0U);
    complete(0x80U);
    complete(0U, 64U);
    EXPECT_EQ(stack.address(), 0U);
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 0U);
}
TEST_F(device_test, reset_cancels_bulk_clears_address_and_stalls)
{
    configure();
    std::array<uint8_t, 64U> bytes{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, bytes), error::ok);
    ASSERT_EQ(controller.stall_endpoint(usb::endpoint_address{1U}), error::ok);
    hw.regs[k_gintsts / 4U] |= k_gintsts_usbrst;
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.count, 1U);
    EXPECT_EQ(observer.last.status, pal::transfer_status::cancelled);
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 0U);
    EXPECT_EQ(hw.read32(doepctl(1U)) & k_epctl_stall, 0U);
    hw.regs[k_gintsts / 4U] |= k_gintsts_enumdne;
    hw.regs[k_dsts / 4U] = 3U << 1U;
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.bus_speed(), usb::speed::full);
    EXPECT_EQ(stack.state(), iris::device::device_state::default_);
    EXPECT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, bytes), error::not_found);
}
TEST(dwc2_device, cancellation_setup_ownership_and_event_reservation)
{
    hardware hw{};
    dwc2_dcd controller{hw};
    pal::dcd_event event{};
    ASSERT_EQ(controller.init(), error::ok);
    EXPECT_NE(hw.read32(k_dctl) & k_dctl_sdis, 0U);
    ASSERT_EQ(
        controller.open_endpoint({usb::endpoint_address{0x81U}, usb::transfer_type::bulk, 64U}),
        error::ok);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0U}, {}), error::ok);
    hw.setup({0x80U, 6U, 0x100U, 0U, 18U});
    controller.handle_irq();
    for (uint8_t index = 0U; index < 2U; ++index)
    {
        ASSERT_TRUE(controller.poll_event(event));
        EXPECT_EQ(event.type, pal::dcd_event_type::transfer_complete);
        EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    }
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::setup_received);
    EXPECT_EQ(event.setup.b_request, 6U);
    EXPECT_FALSE(controller.poll_event(event));
    for (uint32_t count = 0U; count < 60U; ++count)
    {
        ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, {}), error::ok);
        hw.device_complete(usb::endpoint_address{0x81U});
        controller.handle_irq();
    }
    EXPECT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, {}), error::busy);
    for (uint32_t count = 0U; count < 60U; ++count)
    {
        ASSERT_TRUE(controller.poll_event(event));
    }
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, {}), error::ok);
    ASSERT_EQ(controller.close_endpoint(usb::endpoint_address{0x81U}), error::ok);
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
    ASSERT_EQ(controller.disconnect(), error::ok);
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    EXPECT_FALSE(controller.poll_event(event));
}
TEST_F(device_test, suspend_resume_and_remote_signal)
{
    hw.regs[k_gintsts / 4U] |= k_gintsts_usbsusp;
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    const uint32_t before = hw.elapsed_us;
    EXPECT_EQ(controller.remote_wakeup(), error::ok);
    EXPECT_EQ(hw.elapsed_us - before, 5000U);
    EXPECT_EQ(hw.read32(k_dctl) & k_dctl_rwusig, 0U);
    hw.regs[k_gintsts / 4U] |= k_gintsts_wkupint;
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(controller.remote_wakeup(), error::invalid_state);
}

// ── ownership and boundary regressions ────────────────────────
TEST_F(host_test, control_without_data_uses_status_in_zlp)
{
    usb::setup_packet setup{0U, 5U, 9U, 0U, 0U};
    request.type = usb::transfer_type::control;
    request.endpoint = usb::endpoint_address{0U};
    request.setup = &setup;
    request.buffer = {};
    ASSERT_TRUE(host.submit_transfer(request));
    hw.host_complete(0U);
    host.handle_irq();
    EXPECT_EQ(hw.read32(hctsiz(0U)), (2U << 29U) | (1U << 19U));
    EXPECT_NE(hw.read32(hcchar(0U)) & k_hcchar_epdir_in, 0U);
    hw.host_complete(0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.actual_length, 0U);
    EXPECT_EQ(event.status, pal::hcd_transfer_status::completed);
}
TEST_F(host_test, completion_waits_for_halt_and_rejects_busy_pipe)
{
    ASSERT_TRUE(host.submit_transfer(request));
    EXPECT_EQ(host.submit_transfer(request).err(), error::busy);
    // XFRC and CHH can arrive in separate IRQ snapshots. Preserve the first cause.
    hw.regs[hcint(0U) / 4U] = k_hcint_xfrc;
    host.handle_irq();
    EXPECT_FALSE(host.poll_event(event));
    EXPECT_EQ(host.submit_transfer(request).err(), error::busy);
    hw.host_complete(0U, k_hcint_chh);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::completed);
    EXPECT_EQ(event.actual_length, 32U);
    EXPECT_FALSE(host.poll_event(event));
    for (uint8_t index = 0U; index < 16U; ++index)
    {
        request.device_address = index;
        ASSERT_TRUE(host.submit_transfer(request));
    }
    request.device_address = 17U;
    EXPECT_EQ(host.submit_transfer(request).err(), error::no_buffer);
    for (uint8_t index = 0U; index < 16U; ++index)
    {
        hw.host_complete(index);
    }
    host.handle_irq();
    for (uint8_t index = 0U; index < 16U; ++index)
    {
        ASSERT_TRUE(host.poll_event(event));
    }
    EXPECT_FALSE(host.poll_event(event));
}
TEST_F(host_test, high_bandwidth_isochronous_pid_and_packet_count)
{
    std::array<uint8_t, 192U> data{};
    request.type = usb::transfer_type::isochronous;
    request.device_speed = usb::speed::high;
    request.transactions_per_microframe = 3U;
    request.buffer = data;
    ASSERT_TRUE(host.submit_transfer(request));
    EXPECT_EQ(hw.read32(hctsiz(0U)), (3U << 29U) | (3U << 19U) | 192U);
    hw.host_complete(0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.actual_length, 192U);
    request.endpoint = usb::endpoint_address{0x81U};
    ASSERT_TRUE(host.submit_transfer(request));
    EXPECT_EQ(hw.read32(hctsiz(0U)) >> 29U, 1U); // DATA2 for three IN transactions.
    std::fill_n(hw.dma(hcdma(0U)), 192U, 0x33U);
    hw.host_complete(0U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.actual_length, 192U);
    EXPECT_EQ(data.back(), 0x33U);
}
TEST(dwc2_device, packet_groups_short_out_and_fifo_resource_limits)
{
    hardware hw{};
    dwc2_dcd controller{hw};
    pal::dcd_event event{};
    ASSERT_EQ(controller.init(), error::ok);
    ASSERT_EQ(controller.open_endpoint({usb::endpoint_address{1U}, usb::transfer_type::bulk, 64U}),
              error::ok);
    std::array<uint8_t, 80U> bytes{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{1U}, bytes), error::ok);
    std::fill_n(hw.dma(doepdma(1U)), 64U, 0x44U);
    hw.device_complete(usb::endpoint_address{1U});
    controller.handle_irq();
    EXPECT_FALSE(controller.poll_event(event));
    std::fill_n(hw.dma(doepdma(1U)), 7U, 0x55U);
    hw.device_complete(usb::endpoint_address{1U}, 57U);
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.actual_length, 71U);
    EXPECT_EQ(bytes[63U], 0x44U);
    EXPECT_EQ(bytes[70U], 0x55U);
    EXPECT_EQ(bytes[71U], 0U);
    ASSERT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x81U}, usb::transfer_type::isochronous, 64U, 3U}),
              error::ok);
    std::array<uint8_t, 192U> periodic{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, periodic), error::ok);
    EXPECT_EQ(hw.read32(dieptsiz(1U)), (3U << 29U) | (3U << 19U) | 192U);
    hw.device_complete(usb::endpoint_address{0x81U});
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.actual_length, 192U);
    ASSERT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x82U}, usb::transfer_type::isochronous, 1024U}),
              error::ok);
    EXPECT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x83U}, usb::transfer_type::isochronous, 1024U}),
              error::table_full);
    ASSERT_EQ(controller.close_endpoint(usb::endpoint_address{0x82U}), error::ok);
    EXPECT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x83U}, usb::transfer_type::isochronous, 1024U}),
              error::ok);
    EXPECT_EQ(
        controller.open_endpoint({usb::endpoint_address{0x88U}, usb::transfer_type::bulk, 64U}),
        error::invalid_argument);
}
TEST(dwc2_device, event_pressure_preserves_reserved_completion)
{
    hardware hw{};
    dwc2_dcd controller{hw};
    pal::dcd_event event{};
    ASSERT_EQ(controller.init(), error::ok);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x80U}, {}), error::ok);
    for (uint32_t index = 0U; index < 70U; ++index)
    {
        hw.regs[k_gintsts / 4U] |= k_gintsts_usbsusp;
        controller.handle_irq();
    }
    hw.device_complete(usb::endpoint_address{0x80U});
    controller.handle_irq();
    uint32_t completed = 0U;
    for (uint32_t index = 0U; index < 64U; ++index)
    {
        ASSERT_TRUE(controller.poll_event(event));
        if (event.type == pal::dcd_event_type::transfer_complete)
        {
            ++completed;
        }
    }
    EXPECT_EQ(completed, 1U);
    EXPECT_FALSE(controller.poll_event(event));
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::suspend);
}
TEST_F(host_test, error_reports_partial_dma_length)
{
    request.endpoint = usb::endpoint_address{0x81U};
    ASSERT_TRUE(host.submit_transfer(request));
    std::fill_n(hw.dma(hcdma(0U)), 7U, 0x9AU);
    hw.host_complete(0U, k_hcint_xacterr | k_hcint_chh, 57U);
    host.handle_irq();
    ASSERT_TRUE(host.poll_event(event));
    EXPECT_EQ(event.status, pal::hcd_transfer_status::failed);
    EXPECT_EQ(event.actual_length, 7U);
    EXPECT_EQ(buffer[6U], 0x9AU);
    EXPECT_EQ(buffer[7U], 0U);
}

// ── Slave/FIFO mode (STM32F407 OTG_FS profile) ───────────────
class slave_hardware : public dwc2_mmio
{
public:
    std::array<uint32_t, 1024U> regs{};
    std::array<uint32_t, 64U> rx_status_q{};
    size_t rx_status_head{0U};
    size_t rx_status_tail{0U};
    std::array<uint32_t, 512U> rx_fifo{};
    size_t rx_fifo_head{0U};
    size_t rx_fifo_tail{0U};
    std::array<std::array<uint32_t, 256U>, 8U> tx_fifo{};
    std::array<size_t, 8U> tx_fifo_words{};
    std::array<uint32_t, 8U> tx_space_override{};
    bool use_tx_space_override{false};
    uint32_t elapsed_us{0U};

    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        if (offset == k_grstctl)
        {
            return k_grstctl_ahbidl;
        }
        if (offset == k_gintsts)
        {
            uint32_t value = regs[offset / 4U];
            if (rx_status_head != rx_status_tail)
            {
                value |= k_gintsts_rxflvl;
            }
            const uint32_t endpoints = read32(k_daint);
            if ((endpoints & 0xFFFFU) != 0U)
            {
                value |= k_gintsts_iepint;
            }
            if ((endpoints & 0xFFFF0000U) != 0U)
            {
                value |= k_gintsts_oepint;
            }
            return value;
        }
        if (offset == k_grxstsp)
        {
            if (rx_status_head == rx_status_tail)
            {
                return 0U;
            }
            return rx_status_q[rx_status_head++];
        }
        if (offset >= dfifo(0U) && offset < dfifo(0U) + 0x1000U)
        {
            if (rx_fifo_head == rx_fifo_tail)
            {
                return 0U;
            }
            return rx_fifo[rx_fifo_head++];
        }
        if (offset == k_daint)
        {
            uint32_t value = 0U;
            const uint32_t empmsk = regs[k_diepempmsk / 4U];
            for (uint8_t ep = 0U; ep < 8U; ++ep)
            {
                uint32_t in_mask = regs[k_diepmsk / 4U];
                if ((empmsk & (1U << ep)) != 0U)
                {
                    in_mask |= k_epint_txfe;
                }
                if ((regs[diepint(ep) / 4U] & in_mask) != 0U)
                {
                    value |= 1U << ep;
                }
                if ((regs[doepint(ep) / 4U] & regs[k_doepmsk / 4U]) != 0U)
                {
                    value |= 1U << (ep + 16U);
                }
            }
            return value & regs[k_daintmsk / 4U];
        }
        for (uint8_t ep = 0U; ep < 8U; ++ep)
        {
            if (offset == dtxfsts(ep))
            {
                if (use_tx_space_override)
                {
                    return tx_space_override[ep];
                }
                return 64U;
            }
        }
        return regs[offset / 4U];
    }
    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        if (offset >= dfifo(0U) && offset < dfifo(8U))
        {
            const uint8_t ep = static_cast<uint8_t>((offset - dfifo(0U)) / 0x1000U);
            if (tx_fifo_words[ep] < tx_fifo[ep].size())
            {
                tx_fifo[ep][tx_fifo_words[ep]++] = value;
            }
            if (use_tx_space_override && tx_space_override[ep] > 0U)
            {
                --tx_space_override[ep];
            }
            return;
        }
        uint32_t& reg = regs[offset / 4U];
        if (offset == k_gintsts || (offset >= 0x908U && offset < 0xC00U && (offset & 0x1FU) == 8U))
        {
            reg &= ~value;
            return;
        }
        reg = value;
        if (offset >= 0x900U && offset < 0xC00U && (offset & 0x1FU) == 0U &&
            (value & k_epctl_epdis) != 0U)
        {
            reg &= ~(k_epctl_epena | k_epctl_epdis);
            regs[(offset + 8U) / 4U] |= k_epint_epdisd;
        }
    }
    [[nodiscard]] uint32_t to_dma(const void*) noexcept override
    {
        ADD_FAILURE() << "to_dma must not be called in Slave/FIFO mode";
        return 0U;
    }
    void delay_us(uint32_t time) noexcept override
    {
        elapsed_us += time;
    }
    void push_rx_status(uint8_t epnum, uint32_t bcnt, uint32_t pktsts)
    {
        ASSERT_LT(rx_status_tail, rx_status_q.size());
        rx_status_q[rx_status_tail++] =
            (epnum & k_grxstsp_epnum_mask) |
            ((bcnt << k_grxstsp_bcnt_shift) & k_grxstsp_bcnt_mask) |
            ((pktsts << k_grxstsp_pktsts_shift) & k_grxstsp_pktsts_mask);
    }
    void push_rx_bytes(std::span<const uint8_t> data)
    {
        const size_t words = (data.size() + 3U) / 4U;
        for (size_t w = 0U; w < words; ++w)
        {
            uint32_t word = 0U;
            for (size_t b = 0U; b < 4U && w * 4U + b < data.size(); ++b)
            {
                word |= static_cast<uint32_t>(data[w * 4U + b]) << (b * 8U);
            }
            ASSERT_LT(rx_fifo_tail, rx_fifo.size());
            rx_fifo[rx_fifo_tail++] = word;
        }
    }
    void push_setup(const usb::setup_packet& packet)
    {
        std::array<uint8_t, 8U> raw{};
        ASSERT_EQ(usb::encode_setup(packet, raw), error::ok);
        push_rx_status(0U, 8U, k_grxstsp_pktsts_setup_data);
        push_rx_bytes(raw);
        push_rx_status(0U, 0U, k_grxstsp_pktsts_setup_comp);
        regs[doepint(0U) / 4U] |= k_epint_stup;
    }
    void push_out_packet(uint8_t epnum, std::span<const uint8_t> data, bool complete_xfr = true)
    {
        push_rx_status(epnum, static_cast<uint32_t>(data.size()), k_grxstsp_pktsts_out_data);
        push_rx_bytes(data);
        if (complete_xfr)
        {
            push_rx_status(epnum, 0U, k_grxstsp_pktsts_out_comp);
            regs[doepctl(epnum) / 4U] &= ~k_epctl_epena;
            regs[doepint(epnum) / 4U] |= k_epint_xfrc;
        }
    }
    void complete_in(uint8_t epnum)
    {
        regs[diepctl(epnum) / 4U] &= ~k_epctl_epena;
        regs[dieptsiz(epnum) / 4U] &= ~k_tsiz_xfrsiz_mask;
        regs[diepint(epnum) / 4U] |= k_epint_xfrc;
    }
    [[nodiscard]] std::array<uint8_t, 256U> read_tx_bytes(uint8_t epnum, size_t byte_count) const
    {
        std::array<uint8_t, 256U> out{};
        for (size_t i = 0U; i < byte_count && i / 4U < tx_fifo_words[epnum]; ++i)
        {
            out[i] = static_cast<uint8_t>((tx_fifo[epnum][i / 4U] >> ((i % 4U) * 8U)) & 0xFFU);
        }
        return out;
    }
};

dwc2_dcd_config stm32f407_config() noexcept
{
    dwc2_dcd_config cfg{};
    cfg.dma_enabled = false;
    cfg.fifo_words = 320U;
    cfg.rx_fifo_words = 128U;
    cfg.ep0_tx_fifo_words = 32U;
    cfg.endpoint_count = 4U;
    cfg.max_speed = usb::speed::full;
    return cfg;
}

TEST(dwc2_slave_device, init_preserves_phy_and_enumerates_full_ch9)
{
    slave_hardware hw{};
    hw.regs[k_gusbcfg / 4U] = k_gusbcfg_physel | (6U << k_gusbcfg_trdt_shift);
    dwc2_dcd controller{hw, stm32f407_config()};
    descriptors source{};
    iris::device::device_stack<> stack{controller, source};
    listener observer{};
    stack.set_listener(&observer);

    EXPECT_EQ(controller.capabilities().max_speed, usb::speed::full);
    EXPECT_EQ(controller.capabilities().endpoint_count, 4U);

    ASSERT_EQ(stack.start(), error::ok);
    EXPECT_EQ(hw.read32(k_gusbcfg) & (k_gusbcfg_physel | k_gusbcfg_trdt_mask | k_gusbcfg_fdmod),
              k_gusbcfg_physel | (6U << k_gusbcfg_trdt_shift) | k_gusbcfg_fdmod);
    EXPECT_EQ(hw.read32(k_gahbcfg) & k_gahbcfg_dmaen, 0U);
    EXPECT_NE(hw.read32(k_gahbcfg) & k_gahbcfg_gintmsk, 0U);
    EXPECT_NE(hw.read32(k_gintmsk) & k_gintsts_rxflvl, 0U);
    EXPECT_EQ(hw.read32(k_grxfsiz), 128U);
    EXPECT_EQ(hw.read32(k_gnptxfsiz), (32U << 16U) | 128U);

    // Bus reset + FS enum done.
    hw.regs[k_gintsts / 4U] |= k_gintsts_usbrst;
    controller.handle_irq();
    hw.regs[k_dsts / 4U] = 3U << k_dsts_enumspd_shift;
    hw.regs[k_gintsts / 4U] |= k_gintsts_enumdne;
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.bus_speed(), usb::speed::full);
    EXPECT_EQ(stack.state(), iris::device::device_state::default_);

    // GET_DESCRIPTOR (Device, 18 bytes) -> DFIFO(0) IN + Status OUT ZLP.
    hw.push_setup({0x80U, 6U, 0x0100U, 0U, 18U});
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(hw.tx_fifo_words[0U], 5U);
    const auto tx_dev = hw.read_tx_bytes(0U, 18U);
    EXPECT_TRUE(std::equal(source.device.begin(), source.device.end(), tx_dev.begin()));
    hw.complete_in(0U);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    hw.push_out_packet(0U, {});
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);

    // SET_ADDRESS (9) -> ST RM0090 §34.17.3 writes DCFG.DAD before Status IN ZLP (DWC2 hardware
    // applies the new address automatically after Status IN completes).
    hw.tx_fifo_words[0U] = 0U;
    hw.push_setup({0x00U, 5U, 9U, 0U, 0U});
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(hw.read32(k_dcfg) & k_dcfg_dad_mask, 9U << k_dcfg_dad_shift);
    EXPECT_EQ(hw.tx_fifo_words[0U], 0U);
    hw.complete_in(0U);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.address(), 9U);

    // SET_CONFIGURATION (1) -> opens Bulk EP1 OUT/IN.
    hw.push_setup({0x00U, 9U, 1U, 0U, 0U});
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    hw.complete_in(0U);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(stack.state(), iris::device::device_state::configured);

    // Bulk OUT multi-packet + short packet (64 + 7 = 71 bytes).
    std::array<uint8_t, 80U> rx_buf{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{1U}, rx_buf), error::ok);
    std::array<uint8_t, 64U> pkt1{};
    pkt1.fill(0x42U);
    hw.push_out_packet(1U, pkt1);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.count, 0U);
    std::array<uint8_t, 7U> pkt2{1U, 2U, 3U, 4U, 5U, 6U, 7U};
    hw.push_out_packet(1U, pkt2);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.count, 1U);
    EXPECT_EQ(observer.last.actual_length, 71U);
    EXPECT_EQ(rx_buf[63U], 0x42U);
    EXPECT_EQ(rx_buf[70U], 7U);

    // Bulk IN with partial TxFIFO space -> DIEPEMPMSK / TXFE pump.
    hw.use_tx_space_override = true;
    hw.tx_space_override[1U] = 2U; // Only 8 bytes fit initially.
    std::array<uint8_t, 19U> tx_buf{};
    for (size_t i = 0U; i < tx_buf.size(); ++i)
    {
        tx_buf[i] = static_cast<uint8_t>(0xA0U + i);
    }
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, tx_buf), error::ok);
    EXPECT_EQ(hw.tx_fifo_words[1U], 2U);
    EXPECT_NE(hw.read32(k_diepempmsk) & (1U << 1U), 0U);
    // Simulate TxFIFO becoming available + TXFE interrupt.
    hw.tx_space_override[1U] = 16U;
    hw.regs[diepint(1U) / 4U] |= k_epint_txfe;
    controller.handle_irq();
    EXPECT_EQ(hw.tx_fifo_words[1U], 5U);
    EXPECT_EQ(hw.read32(k_diepempmsk) & (1U << 1U), 0U);
    const auto sent = hw.read_tx_bytes(1U, 19U);
    EXPECT_TRUE(std::equal(tx_buf.begin(), tx_buf.end(), sent.begin()));
    hw.complete_in(1U);
    controller.handle_irq();
    ASSERT_EQ(stack.poll(), error::ok);
    EXPECT_EQ(observer.count, 2U);
    EXPECT_EQ(observer.last.actual_length, 19U);
}

TEST(dwc2_slave_device, fifo_budget_4ep_bounds_iso_stall_reset_disconnect)
{
    slave_hardware hw{};
    dwc2_dcd controller{hw, stm32f407_config()};
    pal::dcd_event event{};
    ASSERT_EQ(controller.init(), error::ok);

    // 4-endpoint bounds: EP0..EP3 valid, EP4 rejected.
    EXPECT_EQ(
        controller.open_endpoint({usb::endpoint_address{0x84U}, usb::transfer_type::bulk, 64U}),
        error::invalid_argument);
    EXPECT_EQ(controller.open_endpoint({usb::endpoint_address{4U}, usb::transfer_type::bulk, 64U}),
              error::invalid_argument);

    // 320-word FIFO budget: RX=128, EP0_TX=32 -> 160 words remaining.
    // EP1 IN (Interrupt 64B = 16 words) -> start 160, depth 16.
    ASSERT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x81U}, usb::transfer_type::interrupt, 64U}),
              error::ok);
    // EP2 IN (Isochronous 512B = 128 words) -> start 176, depth 128 (total 304 <= 320).
    ASSERT_EQ(controller.open_endpoint(
                  {usb::endpoint_address{0x82U}, usb::transfer_type::isochronous, 512U}),
              error::ok);
    // EP3 IN (Bulk 128B = 32 words) -> 304 + 32 = 336 > 320 -> table_full!
    EXPECT_EQ(
        controller.open_endpoint({usb::endpoint_address{0x83U}, usb::transfer_type::bulk, 128U}),
        error::table_full);
    // EP3 IN (Bulk 64B = 16 words) -> 304 + 16 = 320 -> fits exactly!
    ASSERT_EQ(
        controller.open_endpoint({usb::endpoint_address{0x83U}, usb::transfer_type::bulk, 64U}),
        error::ok);

    // Isochronous even/odd frame selection (FNSOF[0] == 0 -> SODDFRM, FNSOF[0] == 1 -> SEVNFRM).
    std::array<uint8_t, 64U> iso_buf{};
    hw.regs[k_dsts / 4U] = 0U << k_dsts_fnsof_shift;
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x82U}, iso_buf), error::ok);
    EXPECT_NE(hw.read32(diepctl(2U)) & k_epctl_soddfrm, 0U);
    hw.complete_in(2U);
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.actual_length, 64U);

    hw.regs[k_dsts / 4U] = 1U << k_dsts_fnsof_shift;
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x82U}, iso_buf), error::ok);
    EXPECT_NE(hw.read32(diepctl(2U)) & k_epctl_sevnfrm, 0U);
    hw.complete_in(2U);
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));

    // Stall & Clear-Stall.
    std::array<uint8_t, 8U> int_buf{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, int_buf), error::ok);
    ASSERT_EQ(controller.stall_endpoint(usb::endpoint_address{0x81U}), error::ok);
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::stalled);
    EXPECT_NE(hw.read32(diepctl(1U)) & k_epctl_stall, 0U);
    EXPECT_EQ(controller.submit_transfer(usb::endpoint_address{0x81U}, int_buf), error::stall);
    ASSERT_EQ(controller.clear_stall(usb::endpoint_address{0x81U}), error::ok);
    EXPECT_EQ(hw.read32(diepctl(1U)) & k_epctl_stall, 0U);
    EXPECT_NE(hw.read32(diepctl(1U)) & k_epctl_sd0pid, 0U);

    // Bus reset cancels active transfer and clears DIEPEMPMSK.
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x83U}, int_buf), error::ok);
    hw.regs[k_gintsts / 4U] |= k_gintsts_usbrst;
    controller.handle_irq();
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    EXPECT_EQ(hw.read32(k_diepempmsk), 0U);

    // Soft disconnect cancels active transfer and asserts SDIS.
    ASSERT_EQ(controller.connect(), error::ok);
    EXPECT_EQ(hw.read32(k_dctl) & k_dctl_sdis, 0U);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x83U}, int_buf), error::ok);
    ASSERT_EQ(controller.disconnect(), error::ok);
    EXPECT_NE(hw.read32(k_dctl) & k_dctl_sdis, 0U);
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
}

TEST(dwc2_slave_device, invalid_config_rejected)
{
    slave_hardware hw{};
    dwc2_dcd_config bad_ep = stm32f407_config();
    bad_ep.endpoint_count = 0U;
    EXPECT_EQ(dwc2_dcd(hw, bad_ep).init(), error::invalid_argument);
    bad_ep.endpoint_count = 9U;
    EXPECT_EQ(dwc2_dcd(hw, bad_ep).init(), error::invalid_argument);

    dwc2_dcd_config bad_fifo = stm32f407_config();
    bad_fifo.rx_fifo_words = 300U;
    bad_fifo.ep0_tx_fifo_words = 32U;
    EXPECT_EQ(dwc2_dcd(hw, bad_fifo).init(), error::invalid_argument);
}

TEST(dwc2_slave_device, soft_reconnect_sgonak_rxflvl_and_usbrst_recovery)
{
    struct strict_goutnak_hardware final : slave_hardware
    {
        uint32_t cgonak_writes{0U};
        bool epdis_pending_rxflvl{false};
        uint8_t epdis_ep{0U};

        [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
        {
            if (offset == k_grxstsp)
            {
                const uint32_t word = slave_hardware::read32(offset);
                const uint32_t pktsts = (word & k_grxstsp_pktsts_mask) >> k_grxstsp_pktsts_shift;
                if (pktsts == 1U)
                {
                    regs[k_gintsts / 4U] |= k_gintsts_goutnakeff;
                }
                if (epdis_pending_rxflvl && rx_status_head == rx_status_tail)
                {
                    regs[doepctl(epdis_ep) / 4U] &= ~(k_epctl_epena | k_epctl_epdis);
                    regs[doepint(epdis_ep) / 4U] |= k_epint_epdisd;
                    epdis_pending_rxflvl = false;
                }
                return word;
            }
            return slave_hardware::read32(offset);
        }

        void write32(uint32_t offset, uint32_t value) noexcept override
        {
            if (offset == k_dctl)
            {
                if ((value & k_dctl_sgonak) != 0U)
                {
                    // Hardware pushes Global OUT NAK Effective (PKTSTS=1) into RxFIFO;
                    // GOUTNAKEFF only asserts once software pops GRXSTSP.
                    push_rx_status(0U, 0U, 1U);
                }
                if ((value & k_dctl_cgonak) != 0U)
                {
                    ++cgonak_writes;
                    regs[k_gintsts / 4U] &= ~k_gintsts_goutnakeff;
                }
                regs[offset / 4U] = value & ~(k_dctl_sgonak | k_dctl_cgonak);
                return;
            }
            if (offset >= doepctl(1U) && offset < doepctl(8U) &&
                ((offset - doepctl(0U)) & 0x1FU) == 0U && (value & k_epctl_epdis) != 0U)
            {
                // Emulate STM32F407 OTG_FS: EPENA stays set until unread RXFLVL status is drained.
                const uint8_t ep = static_cast<uint8_t>((offset - doepctl(0U)) / 0x20U);
                regs[offset / 4U] = value;
                if (rx_status_head < rx_status_tail)
                {
                    epdis_pending_rxflvl = true;
                    epdis_ep = ep;
                }
                else
                {
                    regs[offset / 4U] &= ~(k_epctl_epena | k_epctl_epdis);
                    regs[doepint(ep) / 4U] |= k_epint_epdisd;
                }
                return;
            }
            slave_hardware::write32(offset, value);
        }
    };

    strict_goutnak_hardware hw{};
    dwc2_dcd controller{hw, stm32f407_config()};
    ASSERT_EQ(controller.init(), error::ok);
    ASSERT_EQ(controller.connect(), error::ok);

    const pal::dcd_endpoint_config ep1_out{usb::endpoint_address{0x01U}, usb::transfer_type::bulk,
                                           64U, 1U};
    ASSERT_EQ(controller.open_endpoint(ep1_out), error::ok);

    // Arm Bulk OUT EP1 (DOEPCTL1.EPENA=1), then close_endpoint() with a pending RXFLVL entry.
    std::array<uint8_t, 64U> rx_buf{};
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x01U}, rx_buf), error::ok);
    EXPECT_NE(hw.read32(doepctl(1U)) & k_epctl_epena, 0U);

    // Push a stale OUT-complete entry so EPENA cannot clear until stop() drains RXFLVL.
    hw.push_rx_status(1U, 0U, k_grxstsp_pktsts_out_comp);
    ASSERT_EQ(controller.close_endpoint(usb::endpoint_address{0x01U}), error::ok);
    EXPECT_EQ(hw.read32(doepctl(1U)) & k_epctl_epena, 0U);
    EXPECT_EQ(hw.read32(k_gintsts) & k_gintsts_goutnakeff, 0U);
    EXPECT_GE(hw.cgonak_writes, 1U);

    pal::dcd_event event{};
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.type, pal::dcd_event_type::transfer_complete);
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);

    // Re-open Bulk OUT EP1, arm it, perform soft disconnect -> reconnect -> USBRST with
    // GOUTNAKEFF set, then verify close_endpoint() + re-open succeeds (no EP0 stall on SET_CONFIG).
    ASSERT_EQ(controller.open_endpoint(ep1_out), error::ok);
    ASSERT_EQ(controller.submit_transfer(usb::endpoint_address{0x01U}, rx_buf), error::ok);
    ASSERT_EQ(controller.disconnect(), error::ok);
    ASSERT_TRUE(controller.poll_event(event));
    EXPECT_EQ(event.status, pal::transfer_status::cancelled);
    ASSERT_EQ(controller.connect(), error::ok);

    const uint32_t cgonak_before_reset = hw.cgonak_writes;
    hw.regs[k_gintsts / 4U] |= k_gintsts_usbrst | k_gintsts_goutnakeff;
    controller.handle_irq();
    EXPECT_GT(hw.cgonak_writes, cgonak_before_reset);
    EXPECT_EQ(hw.read32(k_gintsts) & k_gintsts_goutnakeff, 0U);
    EXPECT_NE(hw.read32(doepctl(1U)) & k_epctl_snak, 0U);

    ASSERT_EQ(controller.close_endpoint(usb::endpoint_address{0x01U}), error::ok);
    ASSERT_EQ(controller.open_endpoint(ep1_out), error::ok);
}
} // namespace
