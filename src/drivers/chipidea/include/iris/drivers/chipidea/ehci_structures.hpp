// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ehci_structures.hpp
/// @brief EHCI QH / qTD / iTD / siTD overlays (USB-HC-001).
/// @note Spec: EHCI 1.0 §3.3–§3.6 (printed pp.33–51). 32-byte alignment required.

#pragma once

#include <array>
#include <cstdint>

// ── implementation ───────────────────────────────────────────

namespace iris::drivers::chipidea
{

inline constexpr uint32_t k_link_terminate = 1U << 0U;
inline constexpr uint32_t k_link_type_itd = 0U << 1U;
inline constexpr uint32_t k_link_type_qh = 1U << 1U;
inline constexpr uint32_t k_link_type_sitd = 2U << 1U;
inline constexpr uint32_t k_link_type_fstn = 3U << 1U;

inline constexpr uint32_t k_qtd_active = 1U << 7U;
inline constexpr uint32_t k_qtd_halted = 1U << 6U;
inline constexpr uint32_t k_qtd_pid_out = 0U << 8U;
inline constexpr uint32_t k_qtd_pid_in = 1U << 8U;
inline constexpr uint32_t k_qtd_pid_setup = 2U << 8U;

/// @brief Build a schedule link pointer (EHCI §3.1 / Table 3-1).
/// @param address Aligned descriptor address.
/// @param type Encoded schedule object type.
/// @param terminate Whether the link terminates the list.
/// @return Link DWORD.
[[nodiscard]] constexpr uint32_t make_link(const uint32_t address, const uint32_t type,
                                           const bool terminate = false) noexcept
{
    return (address & 0xFFFFFFE0U) | (type & 0x6U) | (terminate ? k_link_terminate : 0U);
}

/// @brief Terminated (invalid) link pointer with T=1.
/// @param type Encoded schedule object type.
/// @return Terminated link DWORD.
[[nodiscard]] constexpr uint32_t terminate_link(const uint32_t type = 0U) noexcept
{
    return make_link(0U, type, true);
}

/// @brief Pack qTD token DWORD (EHCI Table 3-16).
/// @param total_bytes Transfer byte count, at most five pages (20480).
/// @param ioc Interrupt on completion.
/// @param c_page Current buffer page, 0..4.
/// @param cerr Transaction error retry count.
/// @param pid Encoded PID bits 9:8.
/// @param status Status byte.
/// @param dt Data toggle (bit 31).
/// @return Packed token, or inactive halted token for an invalid page/length.
[[nodiscard]] constexpr uint32_t pack_qtd_token(const uint32_t total_bytes, const bool ioc,
                                                const uint32_t c_page, const uint32_t cerr,
                                                const uint32_t pid, const uint32_t status,
                                                const bool dt = false) noexcept
{
    // Invalid tokens are halted and cannot be dispatched by hardware.
    if (c_page > 4U || total_bytes > 20480U)
    {
        return k_qtd_halted;
    }
    return (dt ? (1U << 31U) : 0U) | ((total_bytes & 0x7FFFU) << 16U) | (ioc ? (1U << 15U) : 0U) |
           ((c_page & 0x7U) << 12U) | ((cerr & 0x3U) << 10U) | (pid & 0x300U) | (status & 0xFFU);
}

/// @brief Unpack fields from a qTD token DWORD (EHCI Table 3-16).
struct qtd_token_fields
{
    uint32_t total_bytes{0U};
    bool ioc{false};
    bool dt{false}; ///< Data toggle, token bit 31.
    uint32_t c_page{0U};
    uint32_t cerr{0U};
    uint32_t pid{0U};
    uint32_t status{0U};
};

/// @brief Decode a hardware qTD token.
/// @param token Token DWORD.
/// @return Decoded token fields.
[[nodiscard]] constexpr qtd_token_fields unpack_qtd_token(const uint32_t token) noexcept
{
    qtd_token_fields fields{};
    fields.dt = (token & (1U << 31U)) != 0U;
    fields.total_bytes = (token >> 16U) & 0x7FFFU;
    fields.ioc = (token & (1U << 15U)) != 0U;
    fields.c_page = (token >> 12U) & 0x7U;
    fields.cerr = (token >> 10U) & 0x3U;
    fields.pid = token & 0x300U;
    fields.status = token & 0xFFU;
    return fields;
}

/// @brief Queue Element Transfer Descriptor (EHCI Figure 3-6 / §3.5) — 32 bytes.
struct alignas(32) ehci_qtd
{
    uint32_t next_qtd{k_link_terminate};
    uint32_t alt_next_qtd{k_link_terminate};
    uint32_t token{0U};
    std::array<uint32_t, 5U> buffer_pointer{};
};

/// @brief Queue Head (EHCI Figure 3-7 / §3.6) — 68-byte hardware layout padded to 96 for 32-byte
/// alignment.
/// @note Dwords 12–16 are the 64-bit address extension region (unused in 32-bit mode).
struct alignas(32) ehci_qh
{
    uint32_t horizontal_link{k_link_terminate | k_link_type_qh};
    uint32_t endpoint_chars{0U};
    uint32_t endpoint_caps{0U};
    uint32_t current_qtd{0U};
    // Overlay (matches qTD starting at Next qTD Pointer) — dwords 4–11.
    uint32_t next_qtd{k_link_terminate};
    uint32_t alt_next_qtd{k_link_terminate};
    uint32_t token{0U};
    std::array<uint32_t, 5U> buffer_pointer{};
    std::array<uint32_t, 5U> ext_buffer_pointer{}; ///< Appendix B Figure B-4, offsets 0x30..0x40.
};

/// @brief Isochronous Transfer Descriptor (EHCI Figure 3-4 / §3.3) — 64 bytes.
struct alignas(32) ehci_itd
{
    uint32_t next_link{k_link_terminate};
    std::array<uint32_t, 8U> transaction{};
    std::array<uint32_t, 7U> buffer_pointer{};
};

/// @brief Split Transaction Isochronous TD (EHCI Figure 3-5 / §3.4) — 32 bytes.
struct alignas(32) ehci_sitd
{
    uint32_t next_link{k_link_terminate};
    uint32_t endpoint_chars{0U};
    uint32_t uframe_sched{0U};
    uint32_t transfer_state{0U};
    uint32_t buffer_pointer0{0U};
    uint32_t buffer_pointer1{0U};
    uint32_t back_link{k_link_terminate};
};

static_assert(sizeof(ehci_qtd) == 32U);
static_assert(sizeof(ehci_qh) == 96U);
static_assert(sizeof(ehci_itd) == 64U);
static_assert(sizeof(ehci_sitd) == 28U || sizeof(ehci_sitd) == 32U);
static_assert(alignof(ehci_qtd) == 32U);
static_assert(alignof(ehci_qh) == 32U);
static_assert(alignof(ehci_itd) == 32U);
static_assert(alignof(ehci_sitd) == 32U);

/// @brief Encode QH endpoint characteristics.
/// @param device_address USB device address.
/// @param endpoint Endpoint number.
/// @param eps Encoded endpoint speed.
/// @param max_packet Maximum packet size.
/// @param dtc Use qTD data toggle control.
/// @return Endpoint characteristics DWORD.
[[nodiscard]] constexpr uint32_t qh_endpoint_chars(const uint8_t device_address,
                                                   const uint8_t endpoint, const uint8_t eps,
                                                   const uint16_t max_packet,
                                                   const bool dtc = true) noexcept
{
    return (static_cast<uint32_t>(device_address) & 0x7FU) |
           ((static_cast<uint32_t>(endpoint) & 0xFU) << 8U) |
           ((static_cast<uint32_t>(eps) & 0x3U) << 12U) | (dtc ? (1U << 14U) : 0U) |
           ((static_cast<uint32_t>(max_packet) & 0x7FFU) << 16U);
}

} // namespace iris::drivers::chipidea
