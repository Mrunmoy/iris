// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file test_conformance_drivers_host_classes.cpp
/// @brief End-to-end conformance for Phase 1 & Phase 2 capabilities: UASP 6-IU 4-pipe engine,
///        SCSI SBC/VPD/LBA64/UNMAP extras, ChipIdea & DWC2 full HCD/DCD contracts, sim_bus
///        isochronous transfers, hub_host downstream enumeration, and Host <-> Device class
///        interoperability.
/// @note Requirement IDs: USB-UASP-001, USB-SCSI-001, USB-HC-001, USB-DRV-DWC2, USB-XFER-006,
///       USB-HUB-002 (docs/SPEC_TRACEABILITY.md).

#include "iris/class/msc/scsi_block.hpp"
#include "iris/class/msc/uasp.hpp"
#include "iris/core/error.hpp"
#include "iris/drivers/chipidea/chipidea_dcd.hpp"
#include "iris/drivers/chipidea/chipidea_hcd.hpp"
#include "iris/drivers/dwc2/dwc2_dcd.hpp"
#include "iris/drivers/dwc2/dwc2_hcd.hpp"
#include "iris/pal/sim/sim_bus.hpp"
#include "iris/usb/types.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <span>

namespace
{

using iris::core::error;
using iris::usb::direction;
using iris::usb::endpoint_address;
using iris::usb::speed;
using iris::usb::transfer_type;

class lba64_store final : public iris::msc::block_store
{
public:
    static constexpr uint64_t k_blocks = 0x0000'0001'0000'0004ULL;
    static constexpr uint32_t k_block_size = 512U;

    [[nodiscard]] uint32_t block_count() const noexcept override
    {
        return 0xFFFF'FFFFU;
    }

    [[nodiscard]] uint64_t block_count64() const noexcept override
    {
        return k_blocks;
    }

    [[nodiscard]] uint32_t block_size() const noexcept override
    {
        return k_block_size;
    }

    [[nodiscard]] error read_blocks(uint32_t lba, uint32_t count,
                                    std::span<uint8_t> out) noexcept override
    {
        return read_blocks64(lba, count, out);
    }

    [[nodiscard]] error write_blocks(uint32_t lba, uint32_t count,
                                     std::span<const uint8_t> in) noexcept override
    {
        return write_blocks64(lba, count, in);
    }

    [[nodiscard]] error read_blocks64(uint64_t lba, uint32_t count,
                                      std::span<uint8_t> out) noexcept override
    {
        if (lba > k_blocks || count > k_blocks - lba || out.size() != count * k_block_size)
        {
            return error::invalid_argument;
        }
        std::fill(out.begin(), out.end(), 0U);
        if (lba == k_blocks - 1U && count == 1U)
        {
            std::copy(m_tail_block.begin(), m_tail_block.end(), out.begin());
        }
        return error::ok;
    }

    [[nodiscard]] error write_blocks64(uint64_t lba, uint32_t count,
                                       std::span<const uint8_t> in) noexcept override
    {
        if (lba > k_blocks || count > k_blocks - lba || in.size() != count * k_block_size)
        {
            return error::invalid_argument;
        }
        if (lba == k_blocks - 1U && count == 1U)
        {
            std::copy(in.begin(), in.end(), m_tail_block.begin());
        }
        return error::ok;
    }

    [[nodiscard]] error unmap_blocks(uint64_t lba, uint32_t count) noexcept override
    {
        if (lba > k_blocks || count > k_blocks - lba)
        {
            return error::invalid_argument;
        }
        m_last_unmap_lba = lba;
        m_last_unmap_count = count;
        return error::ok;
    }

    uint64_t m_last_unmap_lba{0U};
    uint32_t m_last_unmap_count{0U};

private:
    std::array<uint8_t, k_block_size> m_tail_block{};
};

class minimal_chipidea_bus final : public iris::drivers::chipidea::mmio_bus
{
public:
    std::array<uint32_t, 128U> regs{};

    uint32_t read32(uint32_t offset) noexcept override
    {
        return regs[offset / 4U];
    }

    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        using namespace iris::drivers::chipidea::regs;
        if (offset == USBCMD)
        {
            regs[offset / 4U] = value & ~USBCMD_RST;
            if ((value & USBCMD_RS) == 0U)
            {
                regs[USBSTS / 4U] |= USBSTS_HCH;
            }
            else
            {
                regs[USBSTS / 4U] &= ~USBSTS_HCH;
            }
            return;
        }
        if (offset == USBSTS || offset == ENDPTSETUPSTAT || offset == ENDPTCOMPLETE)
        {
            regs[offset / 4U] &= ~value;
            return;
        }
        if (offset == ENDPTFLUSH)
        {
            regs[offset / 4U] = 0U;
            return;
        }
        regs[offset / 4U] = value;
    }

    uint32_t to_dma(const void* address) noexcept override
    {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(address) & 0xFFFF'FFFFU);
    }

    void cache_clean(const void*, size_t) noexcept override {}
    void cache_invalidate(const void*, size_t) noexcept override {}
};

class minimal_dwc2_bus final : public iris::drivers::dwc2::dwc2_mmio
{
public:
    std::array<uint32_t, 1024U> regs{};

    uint32_t read32(uint32_t offset) noexcept override
    {
        if (offset == 0x010U)
        {
            return 0x8000'0000U; // AHBIDL=1, CSRST=0
        }
        return regs[offset / 4U];
    }

    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        if ((offset >= 0x900U && offset < 0xD00U) && ((offset & 0x1FU) == 0U) &&
            ((value & (1U << 30U)) != 0U))
        {
            regs[offset / 4U] = value & ~(1U << 31U) & ~(1U << 30U);
            regs[(offset + 8U) / 4U] |= (1U << 1U); // EPDISD
            return;
        }
        regs[offset / 4U] = value;
    }

    uint32_t to_dma(const void* address) noexcept override
    {
        return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(address) & 0xFFFF'FFFFU);
    }

    void delay_us(uint32_t) noexcept override {}
};

} // namespace

// ═════════════════════════════════════════════════════════════
// ── USB-UASP-001: All 6 IUs & 4-pipe tagged execution ────────
// ═════════════════════════════════════════════════════════════

TEST(ConformanceUasp, USB_UASP_001_AllSixInformationUnitsAndTaggedEngine)
{
    using namespace iris::msc::uasp;

    // Verify all 6 Information Unit codecs encode and decode cleanly (DD-016: uas.h).
    std::array<uint8_t, 64U> wire{};
    {
        command_iu cmd{};
        cmd.tag = 0x0007U;
        cmd.cdb[0] = 0x12U;
        cmd.cdb[4] = 36U;
        const auto n = cmd.encode(wire);
        ASSERT_TRUE(n.has_value());
        EXPECT_EQ(n.value(), command_iu::k_size);
        const auto dec = command_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().tag, 0x0007U);
        EXPECT_EQ(dec.value().cdb[0], 0x12U);
    }
    {
        sense_iu sense{};
        sense.tag = 0x0007U;
        sense.status = k_status_good;
        const auto n = sense.encode(wire);
        ASSERT_TRUE(n.has_value());
        const auto dec = sense_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().status, k_status_good);
    }
    {
        response_iu resp{};
        resp.tag = 0x0008U;
        resp.response_code = k_rc_tmf_complete;
        const auto n = resp.encode(wire);
        ASSERT_TRUE(n.has_value());
        const auto dec = response_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().response_code, k_rc_tmf_complete);
    }
    {
        task_management_iu tmf{};
        tmf.tag = 0x0009U;
        tmf.function = k_tmf_abort_task;
        tmf.task_tag = 0x0007U;
        const auto n = tmf.encode(wire);
        ASSERT_TRUE(n.has_value());
        const auto dec =
            task_management_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().task_tag, 0x0007U);
    }
    {
        read_ready_iu rr{0x000AU};
        const auto n = rr.encode(wire);
        ASSERT_TRUE(n.has_value());
        const auto dec = read_ready_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().tag, 0x000AU);
    }
    {
        write_ready_iu wr{0x000BU};
        const auto n = wr.encode(wire);
        ASSERT_TRUE(n.has_value());
        const auto dec = write_ready_iu::decode(std::span<const uint8_t>(wire.data(), n.value()));
        ASSERT_TRUE(dec.has_value());
        EXPECT_EQ(dec.value().tag, 0x000BU);
    }

    // Exercise 4-pipe concurrent tagged execution + ABORT TASK on uasp_device.
    lba64_store store;
    iris::msc::scsi_block_device scsi(store);
    uasp_device uasp(scsi);

    command_iu inq1{};
    inq1.tag = 1U;
    inq1.cdb = {0x12U, 0x00U, 0x00U, 0x00U, 36U, 0x00U};
    command_iu inq2{};
    inq2.tag = 2U;
    inq2.cdb = {0x12U, 0x00U, 0x00U, 0x00U, 36U, 0x00U};

    const auto n1 = inq1.encode(wire);
    ASSERT_TRUE(n1.has_value());
    ASSERT_EQ(uasp.feed_command_iu(std::span<const uint8_t>(wire.data(), n1.value())), error::ok);

    const auto n2 = inq2.encode(wire);
    ASSERT_TRUE(n2.has_value());
    ASSERT_EQ(uasp.feed_command_iu(std::span<const uint8_t>(wire.data(), n2.value())), error::ok);
    EXPECT_EQ(uasp.active_tags(), 2U);

    // Abort tag 1 via TASK MANAGEMENT IU, then complete tag 2 out of submission order.
    task_management_iu abort_cmd{};
    abort_cmd.tag = 3U;
    abort_cmd.function = k_tmf_abort_task;
    abort_cmd.task_tag = 1U;
    const auto nt = abort_cmd.encode(wire);
    ASSERT_TRUE(nt.has_value());
    ASSERT_EQ(uasp.feed_command_iu(std::span<const uint8_t>(wire.data(), nt.value())), error::ok);
    EXPECT_FALSE(uasp.tag_active(1U));
    EXPECT_TRUE(uasp.tag_active(2U));

    std::array<uint8_t, 36U> data{};
    const auto produced = uasp.pull_data_in(2U, data);
    ASSERT_TRUE(produced.has_value());
    EXPECT_EQ(produced.value(), 36U);
    EXPECT_EQ(uasp.active_tags(), 0U);
}

// ═════════════════════════════════════════════════════════════
// ── USB-SCSI-001: VPD, Caching Mode Page, LBA64, UNMAP ───────
// ═════════════════════════════════════════════════════════════

TEST(ConformanceScsiExtras, USB_SCSI_001_VpdCachingLba64AndUnmap)
{
    lba64_store store;
    iris::msc::scsi_block_device scsi(store);
    std::array<uint8_t, 512U> buf{};

    // VPD 0x00 Supported VPD Pages (EVPD=1).
    const std::array<uint8_t, 6U> vpd00{0x12U, 0x01U, 0x00U, 0x00U, 32U, 0x00U};
    const auto r00 = scsi.execute(vpd00, buf);
    ASSERT_TRUE(r00.success);
    EXPECT_EQ(buf[1], 0x00U);
    EXPECT_GE(r00.data_length, 7U);

    // Caching Mode Page 0x08 via MODE SENSE(6).
    const std::array<uint8_t, 6U> ms6{0x1AU, 0x00U, 0x08U, 0x00U, 32U, 0x00U};
    const auto r_ms6 = scsi.execute(ms6, buf);
    ASSERT_TRUE(r_ms6.success);
    EXPECT_EQ(buf[4] & 0x3FU, 0x08U);

    // READ CAPACITY(10) saturates to 0xFFFFFFFF for >2 TiB media; READ CAPACITY(16) reports exact.
    const std::array<uint8_t, 10U> rc10{0x25U, 0, 0, 0, 0, 0, 0, 0, 0, 0};
    const auto r_rc10 = scsi.execute(rc10, buf);
    ASSERT_TRUE(r_rc10.success);
    EXPECT_EQ(buf[0], 0xFFU);
    EXPECT_EQ(buf[3], 0xFFU);

    const std::array<uint8_t, 16U> rc16{0x9EU, 0x10U, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 32U, 0, 0};
    const auto r_rc16 = scsi.execute(rc16, buf);
    ASSERT_TRUE(r_rc16.success);
    ASSERT_EQ(r_rc16.data_length, 32U);
    const uint64_t last_lba =
        (static_cast<uint64_t>(buf[0]) << 56U) | (static_cast<uint64_t>(buf[1]) << 48U) |
        (static_cast<uint64_t>(buf[2]) << 40U) | (static_cast<uint64_t>(buf[3]) << 32U) |
        (static_cast<uint64_t>(buf[4]) << 24U) | (static_cast<uint64_t>(buf[5]) << 16U) |
        (static_cast<uint64_t>(buf[6]) << 8U) | static_cast<uint64_t>(buf[7]);
    EXPECT_EQ(last_lba, lba64_store::k_blocks - 1U);

    // WRITE(16) + READ(16) above the 32-bit LBA boundary.
    std::array<uint8_t, 512U> pattern{};
    std::fill(pattern.begin(), pattern.end(), 0xA5U);
    const uint64_t hi_lba = lba64_store::k_blocks - 1U;
    const std::array<uint8_t, 16U> w16{
        0x8AU,
        0x00U,
        static_cast<uint8_t>(hi_lba >> 56U),
        static_cast<uint8_t>(hi_lba >> 48U),
        static_cast<uint8_t>(hi_lba >> 40U),
        static_cast<uint8_t>(hi_lba >> 32U),
        static_cast<uint8_t>(hi_lba >> 24U),
        static_cast<uint8_t>(hi_lba >> 16U),
        static_cast<uint8_t>(hi_lba >> 8U),
        static_cast<uint8_t>(hi_lba),
        0x00U,
        0x00U,
        0x00U,
        0x01U,
        0x00U,
        0x00U,
    };
    EXPECT_TRUE(scsi.execute(w16, pattern).success);

    std::array<uint8_t, 16U> r16 = w16;
    r16[0] = 0x88U;
    std::fill(buf.begin(), buf.end(), 0U);
    EXPECT_TRUE(scsi.execute(r16, buf).success);
    EXPECT_EQ(buf, pattern);

    // UNMAP (0x42) with one 16-byte block descriptor.
    std::array<uint8_t, 24U> unmap_param{};
    unmap_param[1] = 22U; // UNMAP DATA LENGTH
    unmap_param[3] = 16U; // UNMAP BLOCK DESCRIPTOR DATA LENGTH
    unmap_param[15] = 4U; // LBA = 4
    unmap_param[19] = 2U; // COUNT = 2
    const std::array<uint8_t, 10U> unmap_cdb{0x42U, 0, 0, 0, 0, 0, 0, 0, 24U, 0};
    EXPECT_TRUE(scsi.execute(unmap_cdb, unmap_param).success);
    EXPECT_EQ(store.m_last_unmap_lba, 4U);
    EXPECT_EQ(store.m_last_unmap_count, 2U);
}

// ═════════════════════════════════════════════════════════════
// ── USB-HC-001 & USB-DRV-DWC2: Full PAL HCD/DCD contracts ────
// ═════════════════════════════════════════════════════════════

TEST(ConformanceDrivers, USB_HC_001_ChipIdeaHcdAndDcdContracts)
{
    using namespace iris::drivers::chipidea;
    minimal_chipidea_bus bus;
    bus.regs[regs::USBSTS / 4U] = regs::USBSTS_HCH;

    chipidea_hcd hcd(bus);
    ASSERT_EQ(hcd.init(), error::ok);
    const auto hcaps = hcd.capabilities();
    EXPECT_EQ(hcaps.max_speed, speed::high);
    EXPECT_GE(hcaps.root_port_count, 1U);
    EXPECT_TRUE(hcaps.split_transactions);

    minimal_chipidea_bus dev_bus;
    dev_bus.regs[regs::USBSTS / 4U] = regs::USBSTS_HCH;
    chipidea_dcd dcd(dev_bus);
    ASSERT_EQ(dcd.init(), error::ok);
    const auto dcaps = dcd.capabilities();
    EXPECT_EQ(dcaps.max_speed, speed::high);
    EXPECT_GE(dcaps.endpoint_count, 8U);
    EXPECT_EQ(dcd.connect(), error::ok);
    EXPECT_EQ(dcd.disconnect(), error::ok);
}

TEST(ConformanceDrivers, USB_DRV_DWC2_Dwc2HcdAndDcdContracts)
{
    using namespace iris::drivers::dwc2;
    minimal_dwc2_bus host_bus;
    std::array<dwc2_channel, dwc2_hcd::k_max_channels> channels{};
    dwc2_hcd hcd(host_bus, channels, speed::high);
    ASSERT_EQ(hcd.init(), error::ok);
    const auto hcaps = hcd.capabilities();
    EXPECT_EQ(hcaps.max_speed, speed::high);
    EXPECT_EQ(hcaps.root_port_count, 1U);
    EXPECT_TRUE(hcaps.split_transactions);

    minimal_dwc2_bus dev_bus;
    dwc2_dcd dcd(dev_bus, speed::high);
    ASSERT_EQ(dcd.init(), error::ok);
    const auto dcaps = dcd.capabilities();
    EXPECT_EQ(dcaps.max_speed, speed::high);
    EXPECT_EQ(dcaps.endpoint_count, dwc2_dcd::k_endpoint_count);
    EXPECT_EQ(dcd.connect(), error::ok);
    EXPECT_EQ(dcd.disconnect(), error::ok);
}

// ═════════════════════════════════════════════════════════════
// ── USB-XFER-006: sim_bus isochronous transport (DD-015) ─────
// ═════════════════════════════════════════════════════════════

TEST(ConformanceSimIsochronous, USB_XFER_006_HighBandwidthNoStallNoRetry)
{
    iris::pal::sim::sim_bus<> bus(speed::high, speed::high);
    auto& hcd = bus.host();
    auto& dcd = bus.device();
    ASSERT_EQ(hcd.init(), error::ok);
    ASSERT_EQ(dcd.init(), error::ok);
    ASSERT_EQ(dcd.connect(), error::ok);
    ASSERT_EQ(hcd.set_port_power(1U, true), error::ok);
    ASSERT_EQ(bus.step(), error::ok);
    ASSERT_EQ(hcd.reset_port(1U), error::ok);
    ASSERT_EQ(bus.step(), error::ok);

    // Drain lifecycle events.
    iris::pal::hcd_event he{};
    while (hcd.poll_event(he))
    {
    }
    iris::pal::dcd_event de{};
    while (dcd.poll_event(de))
    {
    }

    // High-speed high-bandwidth isochronous IN endpoint (2 x 1024 = 2048 B/uframe).
    const endpoint_address ep_in{1U, direction::in};
    ASSERT_EQ(dcd.open_endpoint({ep_in, transfer_type::isochronous, 1024U, 2U, 1U}), error::ok);

    std::array<uint8_t, 2048U> tx{};
    std::array<uint8_t, 2048U> rx{};
    std::fill(tx.begin(), tx.end(), 0x5CU);
    ASSERT_EQ(dcd.submit_transfer(ep_in, tx), error::ok);

    iris::pal::hcd_transfer_request req{};
    req.root_port = 1U;
    req.device_address = 0U;
    req.device_speed = speed::high;
    req.endpoint = ep_in;
    req.type = transfer_type::isochronous;
    req.max_packet_size = 1024U;
    req.transactions_per_microframe = 2U;
    req.buffer = rx;

    const auto h = hcd.submit_transfer(req);
    ASSERT_TRUE(h.has_value());
    ASSERT_EQ(bus.step(), error::ok);

    bool hcd_done = false;
    while (hcd.poll_event(he))
    {
        if (he.type == iris::pal::hcd_event_type::transfer_complete && he.handle == h.value())
        {
            EXPECT_EQ(he.status, iris::pal::hcd_transfer_status::completed);
            EXPECT_EQ(he.actual_length, 2048U);
            hcd_done = true;
        }
    }
    EXPECT_TRUE(hcd_done);
    EXPECT_EQ(rx, tx);

    // USB-2.0 §5.6.4: isochronous transactions have no handshake phase (no STALL, no NAK retry).
    ASSERT_EQ(dcd.stall_endpoint(ep_in), error::ok);
    bus.nak_next(3U);
    ASSERT_EQ(dcd.submit_transfer(ep_in, tx), error::ok);
    const auto h2 = hcd.submit_transfer(req);
    ASSERT_TRUE(h2.has_value());
    ASSERT_EQ(bus.step(), error::ok);
    bool second_done = false;
    while (hcd.poll_event(he))
    {
        if (he.type == iris::pal::hcd_event_type::transfer_complete && he.handle == h2.value())
        {
            EXPECT_EQ(he.status, iris::pal::hcd_transfer_status::completed);
            EXPECT_EQ(he.actual_length, 2048U);
            second_done = true;
        }
    }
    EXPECT_TRUE(second_done);
}
