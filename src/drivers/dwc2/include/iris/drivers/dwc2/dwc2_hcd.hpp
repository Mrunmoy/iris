// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_hcd.hpp
/// @brief Allocation-free DWC2 DMA host controller.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS chapters;
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. See README.md.
#pragma once

#include "iris/core/ring_buffer.hpp"
#include "iris/drivers/dwc2/dwc2_host_channel.hpp"
#include "iris/drivers/dwc2/dwc2_regs.hpp"
#include "iris/pal/host_controller.hpp"

#include <array>
#include <span>

namespace iris::drivers::dwc2
{
/// @brief Caller-owned DMA channel state; do not modify while bound to a controller.
struct dwc2_channel
{
    pal::hcd_transfer_request request{};         ///< Accepted request and caller buffer.
    pal::hcd_transfer_handle handle{};           ///< Generation-tagged ownership token.
    alignas(4) std::array<uint8_t, 3072U> dma{}; ///< One microframe of DMA bounce storage.
    std::array<uint8_t, 8U> setup{}; ///< Encoded SETUP, independent of native structure layout.
    uint32_t irq_flags{0U};          ///< Accumulated causes until the channel halts.
    uint32_t actual{0U};             ///< Data-stage bytes completed.
    uint32_t packet_length{0U};      ///< Current logical packet length.
    uint32_t programmed_length{0U};  ///< DMA receive capacity.
    uint8_t stage{0U};               ///< 0 SETUP, 1 data, 2 status.
    uint8_t retries{0U};             ///< Bounded handshake retry counter.
    pid data_pid{pid::data0};        ///< Next data toggle.
    bool active{false};              ///< Owns an outstanding completion reservation.
    bool cancelling{false};          ///< Awaiting channel halt acknowledgement.
    bool complete_split{false};      ///< Complete-split handshake in progress.
    bool input{false};               ///< Current token direction.
};

/// @brief DWC2 host controller with sixteen caller-owned channels.
/// @note Serialize all calls including handle_irq with the stack. Storage and MMIO outlive this
/// object. Internal bounce storage must be coherent DMA RAM. PHY/VBUS setup belongs to the board.
class dwc2_hcd final : public pal::host_controller
{
public:
    static constexpr uint8_t k_max_channels = 16U; ///< Hardware channel bound.
    // ── construction ─────────────────────────────────────────
    /// @brief Bind caller-owned channel storage and maximum bus speed (full or high).
    dwc2_hcd(dwc2_mmio& io, std::span<dwc2_channel, k_max_channels> channels,
             usb::speed max_speed = usb::speed::high) noexcept;
    // ── controller contract ──────────────────────────────────
    /// @brief Reset core, allocate FIFOs and enable host DMA interrupts.
    [[nodiscard]] core::error init() noexcept override;
    /// @brief Report one root port, sixteen channels and split support.
    [[nodiscard]] pal::hcd_capabilities capabilities() const noexcept override;
    /// @brief Switch port 1 power while preserving HPRT change indications.
    [[nodiscard]] core::error set_port_power(uint8_t port, bool on) noexcept override;
    /// @brief Drive a 50 ms reset pulse; PENCHNG reports completion asynchronously.
    [[nodiscard]] core::error reset_port(uint8_t port) noexcept override;
    /// @brief Reserve a channel and completion; buffers remain owned until completion.
    [[nodiscard]] core::result<pal::hcd_transfer_handle>
    submit_transfer(const pal::hcd_transfer_request& request) noexcept override;
    /// @brief Request a halt; ownership is returned only after CHH.
    [[nodiscard]] core::error cancel_transfer(pal::hcd_transfer_handle handle) noexcept override;
    /// @brief Read the 14-bit frame counter.
    [[nodiscard]] uint16_t frame_number() const noexcept override;
    /// @brief Pop one queued event, returning false if empty.
    [[nodiscard]] bool poll_event(pal::hcd_event& event) noexcept override;
    /// @brief Service masked interrupts in the serialized controller context.
    void handle_irq() noexcept;

private:
    void program(uint8_t channel) noexcept;
    void finish(uint8_t channel, pal::hcd_transfer_status status) noexcept;
    void channel_irq(uint8_t channel, uint32_t flags) noexcept;
    [[nodiscard]] bool queue(const pal::hcd_event& event, bool completion = false) noexcept;
    dwc2_mmio& m_io;
    std::span<dwc2_channel, k_max_channels> m_channels;
    core::ring_buffer<pal::hcd_event, 64U> m_events{};
    std::array<uint32_t, 128U> m_toggles{};
    usb::speed m_max_speed;
    uint16_t m_next_handle{0U};
    uint8_t m_pending{0U};
    bool m_initialized{false};
};
} // namespace iris::drivers::dwc2
