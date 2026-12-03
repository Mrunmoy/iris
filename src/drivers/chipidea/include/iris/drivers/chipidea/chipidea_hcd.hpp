// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file chipidea_hcd.hpp
/// @brief Bounded ChipIdea EHCI host controller and 32-bit schedule storage.
#pragma once

#include "iris/core/ring_buffer.hpp"
#include "iris/drivers/chipidea/chipidea_regs.hpp"
#include "iris/drivers/chipidea/ehci_structures.hpp"
#include "iris/pal/host_controller.hpp"

namespace iris::drivers::chipidea
{
// ── hardware layouts ─────────────────────────────────────────
/// @brief EHCI §3.6 32-bit queue head, padded to a 32-byte stride.
struct alignas(32) qh_32
{
    uint32_t horizontal_link{1U};              ///< Horizontal QH link.
    uint32_t endpoint_chars{0U};               ///< Address, speed, packet size, DTC and H.
    uint32_t endpoint_caps{0U};                ///< Split route and periodic masks.
    uint32_t current_qtd{0U};                  ///< Hardware current qTD.
    uint32_t next_qtd{1U};                     ///< Overlay next qTD.
    uint32_t alt_next_qtd{1U};                 ///< Overlay alternate link.
    uint32_t token{0U};                        ///< Overlay transfer status.
    std::array<uint32_t, 5U> buffer_pointer{}; ///< Overlay page pointers.
};
/// @brief Existing EHCI qTD layout used by this controller.
using qtd = ehci_qtd;
static_assert(sizeof(qh_32) == 64U && alignof(qh_32) == 32U);

/// @brief Caller-owned asynchronous EHCI controller with sixteen transfer slots.
/// @note All calls, including IRQ service, must be serialized. Buffers must map to contiguous
/// DMA memory. The requested interrupt/isochronous qTD compatibility path has no periodic
/// timing guarantees; true isochronous service requires iTD/siTD scheduling.
class chipidea_hcd final : public pal::host_controller
{
public:
    /// @brief Maximum simultaneously owned transfers.
    static constexpr uint16_t k_max_transfers = 16U;
    // ── lifecycle ────────────────────────────────────────────
    /// @brief Bind caller-owned platform bus; controller storage must not move while running.
    explicit chipidea_hcd(mmio_bus& bus) noexcept
        : m_bus(bus)
    {
    }
    chipidea_hcd(const chipidea_hcd&) = delete;
    chipidea_hcd& operator=(const chipidea_hcd&) = delete;
    /// @copydoc pal::host_controller::init
    [[nodiscard]] core::error init() noexcept override;
    /// @copydoc pal::host_controller::capabilities
    [[nodiscard]] pal::hcd_capabilities capabilities() const noexcept override;
    /// @copydoc pal::host_controller::set_port_power
    [[nodiscard]] core::error set_port_power(uint8_t port, bool on) noexcept override;
    /// @copydoc pal::host_controller::reset_port
    [[nodiscard]] core::error reset_port(uint8_t port) noexcept override;
    // ── transfers ────────────────────────────────────────────
    /// @copydoc pal::host_controller::submit_transfer
    [[nodiscard]] core::result<pal::hcd_transfer_handle>
    submit_transfer(const pal::hcd_transfer_request& request) noexcept override;
    /// @copydoc pal::host_controller::cancel_transfer
    [[nodiscard]] core::error cancel_transfer(pal::hcd_transfer_handle handle) noexcept override;
    /// @copydoc pal::host_controller::frame_number
    [[nodiscard]] uint16_t frame_number() const noexcept override;
    // ── events ───────────────────────────────────────────────
    /// @brief Service pending interrupts and retire completed DMA ownership.
    void handle_irq() noexcept;
    /// @copydoc pal::host_controller::poll_event
    [[nodiscard]] bool poll_event(pal::hcd_event& event) noexcept override;

private:
    struct slot
    {
        qh_32 head{};
        std::array<qtd, 3U> descriptors{};
        std::array<uint8_t, 8U> setup{};
        pal::hcd_transfer_request request{};
        pal::hcd_transfer_handle handle{};
        uint8_t count{0U};
        uint8_t data_index{0U};
        bool active{false};
        bool cancelling{false};
        bool awaiting_advance{false};
    };
    void service_port_reset() noexcept;
    void unlink(slot& transfer) noexcept;
    void ring_doorbell() noexcept;
    void complete(slot& transfer, pal::hcd_transfer_status status, uint32_t actual) noexcept;
    void notify(const pal::hcd_event& event) noexcept;
    [[nodiscard]] bool pause_schedule() noexcept;
    mmio_bus& m_bus;
    qh_32 m_head{};
    std::array<slot, k_max_transfers> m_slots{};
    core::ring_buffer<pal::hcd_event, 64U> m_events{};
    size_t m_pending_count{0U};
    std::array<uint32_t, 128U> m_toggles{};
    uint16_t m_reset_frame{0U};
    uint16_t m_next_handle{0U};
    bool m_initialized{false};
    bool m_reset_pending{false};
    bool m_doorbell_pending{false};
};
} // namespace iris::drivers::chipidea
