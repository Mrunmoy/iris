// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_regs.hpp
/// @brief Synopsys DWC2 core / host-channel / device-endpoint register offsets.
/// @note DD-016 secondary provenance: ST RM0090 / RM0433 OTG_FS/OTG_HS register
/// chapters and upstream Linux drivers/usb/dwc2/hw.h, hcd.c, gadget.c.
/// The Synopsys databook is NDA restricted; see README.md for source links.

#pragma once

#include <atomic>
#include <cassert>
#include <cstdint>

// ── implementation ───────────────────────────────────────────

namespace iris::drivers::dwc2
{

/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_gotgctl = 0x000U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_gahbcfg = 0x008U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_gusbcfg = 0x00CU;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_grstctl = 0x010U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_gintsts = 0x014U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_gintmsk = 0x018U;

/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hcfg = 0x400U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hfir = 0x404U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hfnum = 0x408U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hptxsts = 0x410U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_haint = 0x414U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_haintmsk = 0x418U;

/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t hcchar(const uint8_t channel) noexcept
{
    return 0x500U + static_cast<uint32_t>(channel) * 0x20U;
}
/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t hcint(const uint8_t channel) noexcept
{
    return 0x508U + static_cast<uint32_t>(channel) * 0x20U;
}
/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t hctsiz(const uint8_t channel) noexcept
{
    return 0x510U + static_cast<uint32_t>(channel) * 0x20U;
}
/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t hcdma(const uint8_t channel) noexcept
{
    return 0x514U + static_cast<uint32_t>(channel) * 0x20U;
}

/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_dcfg = 0x800U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_dctl = 0x804U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_dsts = 0x808U;

/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t diepctl(const uint8_t ep) noexcept
{
    return 0x900U + static_cast<uint32_t>(ep) * 0x20U;
}
/// @brief DWC2 register offset or field (DD-016 secondary register map).
[[nodiscard]] constexpr uint32_t doepctl(const uint8_t ep) noexcept
{
    return 0xB00U + static_cast<uint32_t>(ep) * 0x20U;
}

// HCCHAR bits
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hcchar_epdir_in = 1U << 15U;
/// @brief DWC2 register offset or field (DD-016 secondary register map).
inline constexpr uint32_t k_hcchar_chena = 1U << 31U;

// ── core, host and device fields ──────────────────────────────
/// @brief GRXSTSR byte offset (receive status debug read).
inline constexpr uint32_t k_grxstsr = 0x01CU;
/// @brief GRXSTSP byte offset (receive status read and pop).
inline constexpr uint32_t k_grxstsp = 0x020U;
/// @brief GRXFSIZ byte offset.
inline constexpr uint32_t k_grxfsiz = 0x024U;
/// @brief GNPTXFSIZ byte offset.
inline constexpr uint32_t k_gnptxfsiz = 0x028U;
/// @brief HPTXFSIZ byte offset.
inline constexpr uint32_t k_hptxfsiz = 0x100U;
/// @brief HPRT byte offset.
inline constexpr uint32_t k_hprt = 0x440U;
/// @brief DIEPMSK byte offset.
inline constexpr uint32_t k_diepmsk = 0x810U;
/// @brief DOEPMSK byte offset.
inline constexpr uint32_t k_doepmsk = 0x814U;
/// @brief DAINT byte offset.
inline constexpr uint32_t k_daint = 0x818U;
/// @brief DAINTMSK byte offset.
inline constexpr uint32_t k_daintmsk = 0x81CU;
/// @brief DIEPEMPMSK byte offset (IN endpoint TxFIFO empty interrupt mask).
inline constexpr uint32_t k_diepempmsk = 0x834U;
/// @brief GAHBCFG_GINTMSK register field.
inline constexpr uint32_t k_gahbcfg_gintmsk = 0x1U;
/// @brief GAHBCFG_DMAEN register field.
inline constexpr uint32_t k_gahbcfg_dmaen = 0x20U;
/// @brief GUSBCFG_PHYSEL register field (embedded FS PHY select).
inline constexpr uint32_t k_gusbcfg_physel = 0x40U;
/// @brief GUSBCFG_TRDT_SHIFT register field (USB turnaround time).
inline constexpr uint32_t k_gusbcfg_trdt_shift = 10U;
/// @brief GUSBCFG_TRDT_MASK register field.
inline constexpr uint32_t k_gusbcfg_trdt_mask = 0x3C00U;
/// @brief GUSBCFG_FHMOD register field.
inline constexpr uint32_t k_gusbcfg_fhmod = 0x20000000U;
/// @brief GUSBCFG_FDMOD register field.
inline constexpr uint32_t k_gusbcfg_fdmod = 0x40000000U;
/// @brief GRSTCTL_CSRST register field.
inline constexpr uint32_t k_grstctl_csrst = 0x1U;
/// @brief GRSTCTL_AHBIDL register field.
inline constexpr uint32_t k_grstctl_ahbidl = 0x80000000U;
/// @brief GRSTCTL_RXFFLSH register field.
inline constexpr uint32_t k_grstctl_rxfflsh = 0x10U;
/// @brief GRSTCTL_TXFFLSH register field.
inline constexpr uint32_t k_grstctl_txfflsh = 0x20U;
/// @brief GRSTCTL_TXFNUM_SHIFT register field.
inline constexpr uint32_t k_grstctl_txfnum_shift = 6U;
/// @brief GRSTCTL_TXFNUM value to flush all TxFIFOs.
inline constexpr uint8_t k_grstctl_txfnum_all = 0x10U;
/// @brief GINTSTS_RXFLVL register field (RxFIFO non-empty).
inline constexpr uint32_t k_gintsts_rxflvl = 0x10U;
/// @brief GINTSTS_GOUTNAKEFF register field (global OUT NAK effective).
inline constexpr uint32_t k_gintsts_goutnakeff = 0x80U;
/// @brief GINTSTS_USBSUSP register field.
inline constexpr uint32_t k_gintsts_usbsusp = 0x800U;
/// @brief GINTSTS_USBRST register field.
inline constexpr uint32_t k_gintsts_usbrst = 0x1000U;
/// @brief GINTSTS_ENUMDNE register field.
inline constexpr uint32_t k_gintsts_enumdne = 0x2000U;
/// @brief GINTSTS_IEPINT register field.
inline constexpr uint32_t k_gintsts_iepint = 0x40000U;
/// @brief GINTSTS_OEPINT register field.
inline constexpr uint32_t k_gintsts_oepint = 0x80000U;
/// @brief GINTSTS_HPRTINT register field.
inline constexpr uint32_t k_gintsts_hprtint = 0x1000000U;
/// @brief GINTSTS_HCINT register field.
inline constexpr uint32_t k_gintsts_hcint = 0x2000000U;
/// @brief GINTSTS_DISCONNINT register field.
inline constexpr uint32_t k_gintsts_disconnint = 0x20000000U;
/// @brief GINTSTS_WKUPINT register field.
inline constexpr uint32_t k_gintsts_wkupint = 0x80000000U;
/// @brief HPRT_PCSTS register field.
inline constexpr uint32_t k_hprt_pcsts = 0x1U;
/// @brief HPRT_PCDET register field.
inline constexpr uint32_t k_hprt_pcdet = 0x2U;
/// @brief HPRT_PENA register field.
inline constexpr uint32_t k_hprt_pena = 0x4U;
/// @brief HPRT_PENCHNG register field.
inline constexpr uint32_t k_hprt_penchng = 0x8U;
/// @brief HPRT_POCA register field.
inline constexpr uint32_t k_hprt_poca = 0x10U;
/// @brief HPRT_POCCHNG register field.
inline constexpr uint32_t k_hprt_pocchng = 0x20U;
/// @brief HPRT_PRST register field.
inline constexpr uint32_t k_hprt_prst = 0x100U;
/// @brief HPRT_PPWR register field.
inline constexpr uint32_t k_hprt_ppwr = 0x1000U;
/// @brief HPRT_PSPD_SHIFT register field.
inline constexpr uint32_t k_hprt_pspd_shift = 0x11U;
/// @brief HPRT_PSPD_MASK register field.
inline constexpr uint32_t k_hprt_pspd_mask = 0x60000U;
/// @brief HPRT_WRITE_CLEAR register field.
inline constexpr uint32_t k_hprt_write_clear = 0x2EU;
/// @brief HCCHAR_CHDIS register field.
inline constexpr uint32_t k_hcchar_chdis = 0x40000000U;
/// @brief HCSPLT_SPLTENA register field.
inline constexpr uint32_t k_hcsplt_spltena = 0x80000000U;
/// @brief HCSPLT_COMPSPLT register field.
inline constexpr uint32_t k_hcsplt_compsplt = 0x10000U;
/// @brief HCINT_XFRC register field.
inline constexpr uint32_t k_hcint_xfrc = 0x1U;
/// @brief HCINT_CHH register field.
inline constexpr uint32_t k_hcint_chh = 0x2U;
/// @brief HCINT_AHBERR register field.
inline constexpr uint32_t k_hcint_ahberr = 0x4U;
/// @brief HCINT_STALL register field.
inline constexpr uint32_t k_hcint_stall = 0x8U;
/// @brief HCINT_NAK register field.
inline constexpr uint32_t k_hcint_nak = 0x10U;
/// @brief HCINT_ACK register field.
inline constexpr uint32_t k_hcint_ack = 0x20U;
/// @brief HCINT_NYET register field.
inline constexpr uint32_t k_hcint_nyet = 0x40U;
/// @brief HCINT_XACTERR register field.
inline constexpr uint32_t k_hcint_xacterr = 0x80U;
/// @brief HCINT_BBLERR register field.
inline constexpr uint32_t k_hcint_bblerr = 0x100U;
/// @brief HCINT_FRMOVRUN register field.
inline constexpr uint32_t k_hcint_frmovrun = 0x200U;
/// @brief HCINT_DATATGLERR register field.
inline constexpr uint32_t k_hcint_datatglerr = 0x400U;
/// @brief DCFG_DSPD_MASK register field.
inline constexpr uint32_t k_dcfg_dspd_mask = 0x3U;
/// @brief DCFG_DAD_SHIFT register field.
inline constexpr uint32_t k_dcfg_dad_shift = 0x4U;
/// @brief DCFG_DAD_MASK register field.
inline constexpr uint32_t k_dcfg_dad_mask = 0x7F0U;
/// @brief DCTL_SDIS register field.
inline constexpr uint32_t k_dctl_sdis = 0x2U;
/// @brief DCTL_RWUSIG register field.
inline constexpr uint32_t k_dctl_rwusig = 0x1U;
/// @brief DCTL_TCTL_SHIFT register field.
inline constexpr uint32_t k_dctl_tctl_shift = 0x4U;
/// @brief DCTL_TCTL_MASK register field.
inline constexpr uint32_t k_dctl_tctl_mask = 0x70U;
/// @brief DCTL_SGONAK register field (set global OUT NAK).
inline constexpr uint32_t k_dctl_sgonak = 0x200U;
/// @brief DCTL_CGONAK register field (clear global OUT NAK).
inline constexpr uint32_t k_dctl_cgonak = 0x400U;
/// @brief DSTS_ENUMSPD_SHIFT register field.
inline constexpr uint32_t k_dsts_enumspd_shift = 0x1U;
/// @brief DSTS_ENUMSPD_MASK register field.
inline constexpr uint32_t k_dsts_enumspd_mask = 0x6U;
/// @brief DSTS_FNSOF_SHIFT register field.
inline constexpr uint32_t k_dsts_fnsof_shift = 0x8U;
/// @brief EPCTL_USBAEP register field.
inline constexpr uint32_t k_epctl_usbaep = 0x8000U;
/// @brief EPCTL_EPTYP_SHIFT register field.
inline constexpr uint32_t k_epctl_eptyp_shift = 0x12U;
/// @brief EPCTL_MPS_MASK register field.
inline constexpr uint32_t k_epctl_mps_mask = 0x7FFU;
/// @brief EPCTL_STALL register field.
inline constexpr uint32_t k_epctl_stall = 0x200000U;
/// @brief EPCTL_CNAK register field.
inline constexpr uint32_t k_epctl_cnak = 0x4000000U;
/// @brief EPCTL_SNAK register field.
inline constexpr uint32_t k_epctl_snak = 0x8000000U;
/// @brief EPCTL_SD0PID register field.
inline constexpr uint32_t k_epctl_sd0pid = 0x10000000U;
/// @brief EPCTL_EPDIS register field.
inline constexpr uint32_t k_epctl_epdis = 0x40000000U;
/// @brief EPCTL_EPENA register field.
inline constexpr uint32_t k_epctl_epena = 0x80000000U;
/// @brief EPINT_XFRC register field.
inline constexpr uint32_t k_epint_xfrc = 0x1U;
/// @brief EPINT_EPDISD register field.
inline constexpr uint32_t k_epint_epdisd = 0x2U;
/// @brief EPINT_AHBERR register field.
inline constexpr uint32_t k_epint_ahberr = 0x4U;
/// @brief EPINT_STUP register field.
inline constexpr uint32_t k_epint_stup = 0x8U;
/// @brief EPINT_TXFE register field (IN endpoint TxFIFO empty, masked by DIEPEMPMSK).
inline constexpr uint32_t k_epint_txfe = 0x80U;
/// @brief DTXFSTS_INEPTFSAV_MASK register field (available 32-bit words in TxFIFO).
inline constexpr uint32_t k_dtxfsts_ineptfsav_mask = 0xFFFFU;
/// @brief GRXSTSP_EPNUM_MASK register field.
inline constexpr uint32_t k_grxstsp_epnum_mask = 0xFU;
/// @brief GRXSTSP_BCNT_SHIFT register field.
inline constexpr uint32_t k_grxstsp_bcnt_shift = 4U;
/// @brief GRXSTSP_BCNT_MASK register field.
inline constexpr uint32_t k_grxstsp_bcnt_mask = 0x7FF0U;
/// @brief GRXSTSP_PKTSTS_SHIFT register field.
inline constexpr uint32_t k_grxstsp_pktsts_shift = 17U;
/// @brief GRXSTSP_PKTSTS_MASK register field.
inline constexpr uint32_t k_grxstsp_pktsts_mask = 0x1E0000U;
/// @brief GRXSTSP PKTSTS value: OUT data packet received.
inline constexpr uint32_t k_grxstsp_pktsts_out_data = 2U;
/// @brief GRXSTSP PKTSTS value: OUT transfer completed.
inline constexpr uint32_t k_grxstsp_pktsts_out_comp = 3U;
/// @brief GRXSTSP PKTSTS value: SETUP transaction completed.
inline constexpr uint32_t k_grxstsp_pktsts_setup_comp = 4U;
/// @brief GRXSTSP PKTSTS value: SETUP data packet received.
inline constexpr uint32_t k_grxstsp_pktsts_setup_data = 6U;
/// @brief TSIZ_PKTCNT_SHIFT register field.
inline constexpr uint32_t k_tsiz_pktcnt_shift = 0x13U;
/// @brief TSIZ_XFRSIZ_MASK register field.
inline constexpr uint32_t k_tsiz_xfrsiz_mask = 0x7FFFFU;
/// @brief DOEPTSIZ_STUPCNT_SHIFT register field.
inline constexpr uint32_t k_doeptsiz_stupcnt_shift = 0x1DU;
/// @brief HCSPLT byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t hcsplt(uint8_t index) noexcept
{
    return 0x504U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief HCINTMSK byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t hcintmsk(uint8_t index) noexcept
{
    return 0x50CU + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DIEPINT byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t diepint(uint8_t index) noexcept
{
    return 0x908U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DIEPTSIZ byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t dieptsiz(uint8_t index) noexcept
{
    return 0x910U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DIEPDMA byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t diepdma(uint8_t index) noexcept
{
    return 0x914U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DTXFSTS byte offset for a zero-based IN endpoint index.
[[nodiscard]] constexpr uint32_t dtxfsts(uint8_t index) noexcept
{
    return 0x918U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DOEPINT byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t doepint(uint8_t index) noexcept
{
    return 0xB08U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DOEPTSIZ byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t doeptsiz(uint8_t index) noexcept
{
    return 0xB10U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DOEPDMA byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t doepdma(uint8_t index) noexcept
{
    return 0xB14U + static_cast<uint32_t>(index) * 0x20U;
}
/// @brief DIEPTXF byte offset for a zero-based channel/endpoint index.
[[nodiscard]] constexpr uint32_t dieptxf(uint8_t index) noexcept
{
    return 0x104U + static_cast<uint32_t>(index) * 4U;
}
/// @brief DFIFO byte offset for a zero-based endpoint index.
[[nodiscard]] constexpr uint32_t dfifo(uint8_t index) noexcept
{
    return 0x1000U + static_cast<uint32_t>(index) * 0x1000U;
}

/// @brief HCCHAR_MPS_MASK register field.
inline constexpr uint32_t k_hcchar_mps_mask = 0x7FFU;
/// @brief HCCHAR_EPNUM_SHIFT register field.
inline constexpr uint32_t k_hcchar_epnum_shift = 0xBU;
/// @brief HCCHAR_EPNUM_MASK register field.
inline constexpr uint32_t k_hcchar_epnum_mask = 0x7800U;
/// @brief HCCHAR_LSDEV register field.
inline constexpr uint32_t k_hcchar_lsdev = 0x20000U;
/// @brief HCCHAR_EPTYPE_SHIFT register field.
inline constexpr uint32_t k_hcchar_eptype_shift = 0x12U;
/// @brief HCCHAR_EPTYPE_MASK register field.
inline constexpr uint32_t k_hcchar_eptype_mask = 0xC0000U;
/// @brief HCCHAR_MC_SHIFT register field.
inline constexpr uint32_t k_hcchar_mc_shift = 0x14U;
/// @brief HCCHAR_MC_MASK register field.
inline constexpr uint32_t k_hcchar_mc_mask = 0x300000U;
/// @brief HCCHAR_DAD_SHIFT register field.
inline constexpr uint32_t k_hcchar_dad_shift = 0x16U;
/// @brief HCCHAR_DAD_MASK register field.
inline constexpr uint32_t k_hcchar_dad_mask = 0x1FC00000U;
/// @brief HCCHAR_ODDFRM register field.
inline constexpr uint32_t k_hcchar_oddfrm = 0x20000000U;
/// @brief HCSPLT_PRTADDR_MASK register field.
inline constexpr uint32_t k_hcsplt_prtaddr_mask = 0x7FU;
/// @brief HCSPLT_HUBADDR_SHIFT register field.
inline constexpr uint32_t k_hcsplt_hubaddr_shift = 0x7U;
/// @brief HCSPLT_HUBADDR_MASK register field.
inline constexpr uint32_t k_hcsplt_hubaddr_mask = 0x3F80U;
/// @brief HCSPLT_XACTPOS_SHIFT register field.
inline constexpr uint32_t k_hcsplt_xactpos_shift = 0xEU;
/// @brief HCSPLT_XACTPOS_MASK register field.
inline constexpr uint32_t k_hcsplt_xactpos_mask = 0xC000U;
/// @brief HCTSIZ_PKTCNT_MASK register field.
inline constexpr uint32_t k_hctsiz_pktcnt_mask = 0x1FF80000U;
/// @brief HCTSIZ_PID_SHIFT register field.
inline constexpr uint32_t k_hctsiz_pid_shift = 0x1DU;
/// @brief HCTSIZ_PID_MASK register field.
inline constexpr uint32_t k_hctsiz_pid_mask = 0x60000000U;
/// @brief DCFG_DSPD register field.
inline constexpr uint32_t k_dcfg_dspd = 0x3U;
/// @brief DCFG_DSPD_HIGH register field.
inline constexpr uint32_t k_dcfg_dspd_high = 0x0U;
/// @brief DCFG_DSPD_FULL register field.
inline constexpr uint32_t k_dcfg_dspd_full = 0x3U;
/// @brief DSTS_FNSOF_MASK register field.
inline constexpr uint32_t k_dsts_fnsof_mask = 0x3FFF00U;
/// @brief EPCTL_EPTYP_MASK register field.
inline constexpr uint32_t k_epctl_eptyp_mask = 0xC0000U;
/// @brief EPCTL_TXFNUM_SHIFT register field.
inline constexpr uint32_t k_epctl_txfnum_shift = 0x16U;
/// @brief EPCTL_TXFNUM_MASK register field.
inline constexpr uint32_t k_epctl_txfnum_mask = 0x3C00000U;
/// @brief EPCTL_SODDFRM register field.
inline constexpr uint32_t k_epctl_soddfrm = 0x20000000U;
/// @brief EPCTL_SEVNFRM register field.
inline constexpr uint32_t k_epctl_sevnfrm = 0x10000000U;
/// @brief HCFG_FSLSPCS_MASK register field.
inline constexpr uint32_t k_hcfg_fslspcs_mask = 0x3U;
/// @brief HCFG_FSLSPCS_48MHZ register field.
inline constexpr uint32_t k_hcfg_fslspcs_48mhz = 0x1U;
/// @brief HCFG_FSLSPCS_6MHZ register field.
inline constexpr uint32_t k_hcfg_fslspcs_6mhz = 0x2U;

// ── platform seam ────────────────────────────────────────────

/// @brief Ordered MMIO and DMA translation supplied by the board or register emulator.
/// @note Calls are serialized with the stack. DMA storage must be coherent and accessible.
class dwc2_mmio
{
public:
    /// @brief Read a 32-bit register at a byte offset from the core base.
    [[nodiscard]] virtual uint32_t read32(uint32_t offset) noexcept = 0;
    /// @brief Write a register, preserving device ordering before an enable write.
    virtual void write32(uint32_t offset, uint32_t value) noexcept = 0;
    /// @brief Translate caller-owned DMA storage to the core's 32-bit bus address.
    [[nodiscard]] virtual uint32_t to_dma(const void* pointer) noexcept = 0;
    /// @brief Wait a specified number of microseconds; emulator advances virtual time.
    virtual void delay_us(uint32_t microseconds) noexcept = 0;

protected:
    ~dwc2_mmio() noexcept = default;
};

/// @brief Identity-mapped volatile MMIO for 32-bit ARM boards with coherent DMA RAM.
/// @note Board configures clocks, PHY, VBUS and non-cacheable DMA memory before init.
class volatile_dwc2_mmio final : public dwc2_mmio
{
public:
    /// @brief Bind the core base and a board timer delay (both must remain valid).
    explicit volatile_dwc2_mmio(uintptr_t base, void (*delay)(uint32_t) noexcept) noexcept
        : m_base(base)
        , m_delay(delay)
    {
        assert(delay != nullptr);
    }
    /// @brief Read the specified register with device memory ordering.
    [[nodiscard]] uint32_t read32(uint32_t offset) noexcept override
    {
        barrier();
        return *reinterpret_cast<volatile uint32_t*>(m_base + offset);
    }
    /// @brief Publish DMA memory before a register write.
    void write32(uint32_t offset, uint32_t value) noexcept override
    {
        barrier();
        *reinterpret_cast<volatile uint32_t*>(m_base + offset) = value;
        barrier();
    }
    /// @brief Convert an identity-mapped DMA pointer; address must fit in 32 bits.
    [[nodiscard]] uint32_t to_dma(const void* pointer) noexcept override
    {
        const uintptr_t address = reinterpret_cast<uintptr_t>(pointer);
        assert(address <= UINT32_MAX);
        return static_cast<uint32_t>(address);
    }
    /// @brief Invoke the board's microsecond delay.
    void delay_us(uint32_t microseconds) noexcept override
    {
        m_delay(microseconds);
    }

private:
    static void barrier() noexcept
    {
#if defined(__arm__) || defined(__aarch64__)
        asm volatile("dsb sy" ::: "memory");
#else
        std::atomic_thread_fence(std::memory_order_seq_cst);
#endif
    }
    uintptr_t m_base;
    void (*m_delay)(uint32_t) noexcept;
};

/// @brief Reset the core with bounded polling; false means inaccessible or stuck hardware.
[[nodiscard]] inline bool reset_core(dwc2_mmio& io) noexcept
{
    for (uint32_t count = 0U; count < 10000U; ++count)
    {
        if ((io.read32(k_grstctl) & k_grstctl_ahbidl) != 0U)
        {
            io.write32(k_grstctl, k_grstctl_csrst);
            for (uint32_t reset = 0U; reset < 10000U; ++reset)
            {
                if ((io.read32(k_grstctl) & k_grstctl_csrst) == 0U)
                {
                    io.delay_us(3U);
                    return true;
                }
                io.delay_us(1U);
            }
            return false;
        }
        io.delay_us(1U);
    }
    return false;
}

} // namespace iris::drivers::dwc2
