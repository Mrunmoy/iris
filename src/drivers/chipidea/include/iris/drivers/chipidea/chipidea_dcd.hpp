// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file chipidea_dcd.hpp
/// @brief Allocation-free CI13xxx device controller.
/// @note Secondary provenance: UG585 chapter 15 and Linux drivers/usb/chipidea/udc.h (DD-016).
#pragma once

#include "iris/core/ring_buffer.hpp"
#include "iris/drivers/chipidea/chipidea_regs.hpp"
#include "iris/pal/device_controller.hpp"

#include <array>

namespace iris::drivers::chipidea
{
// ── hardware layouts ─────────────────────────────────────────
/// @brief Device transfer descriptor, UG585 device DMA layout.
struct alignas(32) dtd
{
    uint32_t next_dtd{1U};                     ///< Terminating next descriptor pointer.
    uint32_t token{0U};                        ///< Status, IOC and remaining bytes.
    std::array<uint32_t, 5U> buffer_pointer{}; ///< Five physical pages.
    uint32_t reserved{0U};                     ///< Reserved hardware word.
};
/// @brief Device queue head, OUT/IN pairs indexed by endpoint number.
struct alignas(64) dqh
{
    uint32_t capabilities{0U};                 ///< MPS, IOS, ZLT and MULT.
    uint32_t current_dtd{0U};                  ///< Hardware current descriptor.
    uint32_t next_dtd{1U};                     ///< Overlay next descriptor.
    uint32_t token{0U};                        ///< Overlay status.
    std::array<uint32_t, 5U> buffer_pointer{}; ///< Overlay buffer pointers.
    uint32_t reserved{0U};                     ///< Reserved word at offset 0x24.
    std::array<uint8_t, 8U> setup_buffer{};    ///< SETUP bytes at offset 0x28.
    std::array<uint32_t, 4U> padding{};        ///< Reserved words.
};
static_assert(sizeof(dqh) == 64U && sizeof(dtd) == 32U);
static_assert(offsetof(dqh, setup_buffer) == 40U);

/// @brief Caller-owned device controller with 8 bidirectional endpoints and bounded events.
/// @note Serialize methods and IRQ service. Keep the object and bus alive until DMA is stopped.
class chipidea_dcd final : public pal::device_controller
{
public:
    // ── lifecycle ────────────────────────────────────────────
    /// @brief Bind a platform bus; storage is inline and never moves.
    explicit chipidea_dcd(mmio_bus& bus) noexcept
        : m_bus(bus)
    {
    }
    chipidea_dcd(const chipidea_dcd&) = delete;
    chipidea_dcd& operator=(const chipidea_dcd&) = delete;
    /// @copydoc pal::device_controller::init
    [[nodiscard]] core::error init() noexcept override;
    /// @copydoc pal::device_controller::connect
    [[nodiscard]] core::error connect() noexcept override;
    /// @copydoc pal::device_controller::disconnect
    [[nodiscard]] core::error disconnect() noexcept override;
    /// @copydoc pal::device_controller::capabilities
    [[nodiscard]] pal::dcd_capabilities capabilities() const noexcept override;
    /// @copydoc pal::device_controller::set_address
    [[nodiscard]] core::error set_address(uint8_t address) noexcept override;
    // ── endpoints ────────────────────────────────────────────
    /// @copydoc pal::device_controller::open_endpoint
    [[nodiscard]] core::error
    open_endpoint(const pal::dcd_endpoint_config& config) noexcept override;
    /// @copydoc pal::device_controller::close_endpoint
    [[nodiscard]] core::error close_endpoint(usb::endpoint_address address) noexcept override;
    /// @copydoc pal::device_controller::submit_transfer
    [[nodiscard]] core::error submit_transfer(usb::endpoint_address address,
                                              std::span<uint8_t> buffer) noexcept override;
    /// @copydoc pal::device_controller::stall_endpoint
    [[nodiscard]] core::error stall_endpoint(usb::endpoint_address address) noexcept override;
    /// @copydoc pal::device_controller::clear_stall
    [[nodiscard]] core::error clear_stall(usb::endpoint_address address) noexcept override;
    /// @copydoc pal::device_controller::remote_wakeup
    [[nodiscard]] core::error remote_wakeup() noexcept override;
    /// @copydoc pal::device_controller::enter_test_mode
    [[nodiscard]] core::error enter_test_mode(uint8_t selector) noexcept override;
    // ── events ───────────────────────────────────────────────
    /// @brief Service pending hardware interrupts in the serialized driver context.
    void handle_irq() noexcept;
    /// @copydoc pal::device_controller::poll_event
    [[nodiscard]] bool poll_event(pal::dcd_event& event) noexcept override;

private:
    [[nodiscard]] core::error validate(usb::endpoint_address address) const noexcept;
    [[nodiscard]] bool flush(uint32_t mask) noexcept;
    void complete(size_t index, pal::transfer_status status) noexcept;
    void notify(const pal::dcd_event& event) noexcept;
    mmio_bus& m_bus;
    alignas(2048) std::array<dqh, 16U> m_heads{};
    std::array<dtd, 16U> m_descriptors{};
    std::array<bool, 16U> m_open{};
    std::array<bool, 16U> m_pending{};
    std::array<std::span<uint8_t>, 16U> m_buffers{};
    core::ring_buffer<pal::dcd_event, 64U> m_events{};
    size_t m_pending_count{0U};
    bool m_initialized{false};
    bool m_suspended{false};
    bool m_setup_pending{false};
    bool m_reset_pending{false};
};
} // namespace iris::drivers::chipidea
