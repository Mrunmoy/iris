// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.hpp
/// @brief CDC class-specific functional descriptors (USB-CDC-001).
/// @note Spec: USB-CDC-1.2-PACKAGE Tables 12, 13, 15, 16; PSTN120 Tables 3–4; ECM Table 3; NCM
/// Table 5-2.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

// ── constants ────────────────────────────────────────────────

inline constexpr uint8_t k_cs_interface = 0x24U; ///< CS_INTERFACE (CDC120 Table 12).
inline constexpr uint8_t k_cs_endpoint = 0x25U;  ///< CS_ENDPOINT (CDC120 Table 12).

/// @brief bDescriptorSubtype values used by this stack (CDC120 Table 13).
enum class functional_subtype : uint8_t
{
    header = 0x00U,                      ///< Header Functional Descriptor.
    call_management = 0x01U,             ///< Call Management Functional Descriptor (PSTN).
    abstract_control_management = 0x02U, ///< ACM Functional Descriptor (PSTN).
    union_function = 0x06U,              ///< Union Functional Descriptor.
    ethernet_networking = 0x0FU,         ///< Ethernet Networking Functional Descriptor (ECM).
    ncm = 0x1AU,                         ///< NCM Functional Descriptor (NCM10 Table 5-2).
};

// ── header ───────────────────────────────────────────────────

/// @brief Header Functional Descriptor (CDC120 Table 15).
struct header_functional_descriptor
{
    static constexpr size_t k_size = 5U; ///< bFunctionLength.
    uint16_t bcd_cdc{0x0120U};           ///< CDC release number in BCD.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header.
    [[nodiscard]] static core::result<header_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── call management ──────────────────────────────────────────

/// @brief Call Management Functional Descriptor (PSTN120 Table 3).
struct call_management_functional_descriptor
{
    static constexpr size_t k_size = 5U; ///< bFunctionLength.
    uint8_t bm_capabilities{0U};         ///< D0 self call mgmt, D1 call mgmt over data class.
    uint8_t b_data_interface{0U};        ///< Data Class interface used for call management.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header.
    [[nodiscard]] static core::result<call_management_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── abstract control management ──────────────────────────────

/// @brief Abstract Control Management Functional Descriptor (PSTN120 Table 4).
struct acm_functional_descriptor
{
    static constexpr size_t k_size = 4U; ///< bFunctionLength.
    uint8_t bm_capabilities{0U};         ///< ACM capability bitmap.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header.
    [[nodiscard]] static core::result<acm_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── union ────────────────────────────────────────────────────

/// @brief Union Functional Descriptor with 1..@ref k_max_subordinates subordinates.
/// @note CDC120 Table 16: bFunctionLength = 4 + N, N >= 1 subordinate interfaces.
struct union_functional_descriptor
{
    static constexpr size_t k_max_subordinates = 8U; ///< Bounded subordinate storage.
    static constexpr size_t k_min_size = 5U;         ///< Header + control + one subordinate.
    static constexpr size_t k_max_size = 4U + k_max_subordinates;

    uint8_t b_control_interface{0U};                                   ///< Controlling interface.
    std::array<uint8_t, k_max_subordinates> b_subordinate_interface{}; ///< Subordinates.
    uint8_t subordinate_count{1U}; ///< Number of valid entries in b_subordinate_interface.

    /// @brief On-wire bFunctionLength for the current subordinate count.
    /// @return 4 + subordinate_count.
    [[nodiscard]] constexpr size_t wire_length() const noexcept
    {
        return 4U + static_cast<size_t>(subordinate_count);
    }

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref wire_length bytes.
    /// @return ok, invalid_length if @p out is too small, invalid_argument if
    ///         subordinate_count is 0 or exceeds @ref k_max_subordinates.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes (variable length).
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header or
    ///         bFunctionLength < 5, overflow if more than @ref k_max_subordinates subordinates.
    [[nodiscard]] static core::result<union_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── ethernet networking ──────────────────────────────────────

/// @brief Ethernet Networking Functional Descriptor (ECM120 Table 3).
struct ethernet_networking_functional_descriptor
{
    static constexpr size_t k_size = 13U; ///< bFunctionLength.
    uint8_t i_mac_address{0U};            ///< String index of the 12-hex-digit MAC address.
    uint32_t bm_ethernet_statistics{0U};  ///< Statistics capability bitmap.
    uint16_t w_max_segment_size{1514U};   ///< Max frame size, MAC header included, FCS excluded.
    uint16_t w_number_mc_filters{0U};     ///< Multicast filter count and imperfect flag.
    uint8_t b_number_power_filters{0U};   ///< Pattern filters available for wake-up.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header.
    [[nodiscard]] static core::result<ethernet_networking_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── network control model ────────────────────────────────────

/// @brief NCM Functional Descriptor (NCM10 Table 5-2).
struct ncm_functional_descriptor
{
    static constexpr size_t k_size = 6U; ///< bFunctionLength.
    uint16_t bcd_ncm_version{0x0100U};   ///< NCM release number in BCD.
    uint8_t bm_network_capabilities{0U}; ///< Optional request capability bitmap.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes Descriptor bytes starting at bFunctionLength.
    /// @return Decoded descriptor, invalid_length if truncated, malformed on wrong header.
    [[nodiscard]] static core::result<ncm_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

} // namespace iris::cdc
