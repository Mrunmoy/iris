// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dwc2_dcd.hpp
/// @brief Allocation-free DWC2 DMA peripheral controller.
/// @note DD-016 secondary provenance: ST RM0090/RM0433 OTG_FS/OTG_HS chapters and
/// upstream Linux drivers/usb/dwc2/{hw.h,hcd.c,gadget.c}. See README.md.
#pragma once

#include "iris/core/ring_buffer.hpp"
#include "iris/drivers/dwc2/dwc2_regs.hpp"
#include "iris/pal/device_controller.hpp"

#include <array>

namespace iris::drivers::dwc2
{
/// @brief Hardware profile for DWC2 peripheral instances (DMA or Slave/FIFO mode).
struct dwc2_dcd_config
{
    bool dma_enabled{true};                 ///< True for internal DMA, false for Slave/FIFO.
    uint16_t fifo_words{1024U};             ///< Total FIFO RAM size in 32-bit words.
    uint16_t rx_fifo_words{512U};           ///< Shared RxFIFO depth in 32-bit words.
    uint16_t ep0_tx_fifo_words{64U};        ///< EP0 IN TxFIFO depth in 32-bit words.
    uint8_t endpoint_count{8U};             ///< Bidirectional endpoint count including EP0 (1..8).
    usb::speed max_speed{usb::speed::high}; ///< Maximum supported bus speed.
};

/// @brief DWC2 peripheral supporting DMA and Slave/FIFO modes (up to EP0..EP7 bidirectional).
/// @note All calls, including handle_irq, must be serialized with stack calls. In DMA mode, object
/// storage must be coherent DMA RAM. Caller buffers are retained until their completion event.
class dwc2_dcd final : public pal::device_controller
{
public:
    static constexpr uint8_t k_endpoint_count = 8U; ///< Maximum endpoints including EP0.
    // ── construction ─────────────────────────────────────────
    /// @brief Bind MMIO and maximum speed with default DMA configuration.
    explicit dwc2_dcd(dwc2_mmio& io, usb::speed max_speed = usb::speed::high) noexcept;
    /// @brief Bind MMIO with an explicit hardware profile (DMA or Slave/FIFO).
    dwc2_dcd(dwc2_mmio& io, const dwc2_dcd_config& cfg) noexcept;
    // ── controller contract ──────────────────────────────────
    /// @brief Reset core and initialize detached with both EP0 directions open.
    [[nodiscard]] core::error init() noexcept override;
    /// @brief Clear soft disconnect after initialization.
    [[nodiscard]] core::error connect() noexcept override;
    /// @brief Soft disconnect and cancel pending transfers after endpoint quiescence.
    [[nodiscard]] core::error disconnect() noexcept override;
    /// @brief Report configured endpoint count, speed, and remote wakeup capability.
    [[nodiscard]] pal::dcd_capabilities capabilities() const noexcept override;
    /// @brief Defer the 7-bit address until EP0 Status IN completion (USB-2.0 §9.4.6).
    [[nodiscard]] core::error set_address(uint8_t address) noexcept override;
    /// @brief Open a nonzero bulk, interrupt or isochronous endpoint.
    [[nodiscard]] core::error
    open_endpoint(const pal::dcd_endpoint_config& config) noexcept override;
    /// @brief Disable an endpoint and return its pending buffer via a cancelled event.
    [[nodiscard]] core::error close_endpoint(usb::endpoint_address address) noexcept override;
    /// @brief Queue one transfer; returns busy if its completion cannot be reserved.
    [[nodiscard]] core::error submit_transfer(usb::endpoint_address address,
                                              std::span<uint8_t> buffer) noexcept override;
    /// @brief Assert endpoint halt; cancel any pending transfer with stalled status.
    [[nodiscard]] core::error stall_endpoint(usb::endpoint_address address) noexcept override;
    /// @brief Clear halt and reset data toggle to DATA0.
    [[nodiscard]] core::error clear_stall(usb::endpoint_address address) noexcept override;
    /// @brief Signal a 5 ms remote resume while suspended.
    [[nodiscard]] core::error remote_wakeup() noexcept override;
    /// @brief Select hardware test J, K, SE0_NAK or Packet (selectors 1 through 4).
    [[nodiscard]] core::error enter_test_mode(uint8_t selector) noexcept override;
    /// @brief Pop the next event, returning false if empty.
    [[nodiscard]] bool poll_event(pal::dcd_event& event) noexcept override;
    /// @brief Service masked interrupts in the serialized stack context.
    void handle_irq() noexcept;

private:
    struct endpoint
    {
        pal::dcd_endpoint_config config{};
        std::span<uint8_t> buffer{};
        alignas(4) std::array<uint8_t, 3072U> dma{};
        uint16_t fifo_start{0U};
        uint16_t fifo_depth{0U};
        uint32_t actual{0U};
        uint32_t length{0U};
        uint32_t programmed{0U};
        uint32_t fifo_written{0U};
        uint32_t chunk_received{0U};
        bool open{false};
        bool active{false};
        bool stalled{false};
        bool rx_overflow{false};
    };
    [[nodiscard]] endpoint* find(usb::endpoint_address address) noexcept;
    [[nodiscard]] bool stop(endpoint& ep) noexcept;
    [[nodiscard]] bool queue(const pal::dcd_event& event, bool completion = false) noexcept;
    void finish(endpoint& ep, pal::transfer_status status) noexcept;
    void program(endpoint& ep) noexcept;
    void prime_setup() noexcept;
    void flush_rx_fifo() noexcept;
    void flush_tx_fifo(uint8_t num) noexcept;
    void write_tx_fifo(endpoint& ep) noexcept;
    void handle_rxflvl() noexcept;
    void endpoint_irq(endpoint& ep, uint32_t flags) noexcept;
    dwc2_mmio& m_io;
    dwc2_dcd_config m_config;
    std::array<endpoint, 16U> m_endpoints{};
    std::array<uint8_t, 8U> m_setup_buf{};
    core::ring_buffer<pal::dcd_event, 64U> m_events{};
    uint8_t m_pending{0U};
    uint8_t m_address{0U};
    bool m_address_pending{false};
    bool m_initialized{false};
    bool m_suspended{false};
};
} // namespace iris::drivers::dwc2
