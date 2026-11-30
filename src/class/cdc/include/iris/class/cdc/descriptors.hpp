// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.hpp
/// @brief CDC class-specific functional descriptors (USB-CDC-001).
/// @note Spec: USB-CDC-1.2-PACKAGE Tables 11–16, 13 (subtype 0x1A); ECM Table 3; NCM Table 5-2.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

inline constexpr uint8_t k_cs_interface = 0x24U; ///< CS_INTERFACE (Table 12).
inline constexpr uint8_t k_cs_endpoint = 0x25U;  ///< CS_ENDPOINT (Table 12).

enum class functional_subtype : uint8_t
{
    header = 0x00U,
    call_management = 0x01U,
    abstract_control_management = 0x02U,
    union_function = 0x06U,
    ethernet_networking = 0x0FU,
    ncm = 0x1AU,
};

struct header_functional_descriptor
{
    static constexpr size_t k_size = 5U;
    uint16_t bcd_cdc{0x0120U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<header_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct call_management_functional_descriptor
{
    static constexpr size_t k_size = 5U;
    uint8_t bm_capabilities{0U};
    uint8_t b_data_interface{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<call_management_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct acm_functional_descriptor
{
    static constexpr size_t k_size = 4U;
    uint8_t bm_capabilities{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<acm_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Union with a single subordinate interface (common ACM/ECM layout).
struct union_functional_descriptor
{
    static constexpr size_t k_size = 5U;
    uint8_t b_control_interface{0U};
    uint8_t b_subordinate_interface0{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<union_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct ethernet_networking_functional_descriptor
{
    static constexpr size_t k_size = 13U;
    uint8_t i_mac_address{0U};
    uint32_t bm_ethernet_statistics{0U};
    uint16_t w_max_segment_size{1514U};
    uint16_t w_number_mc_filters{0U};
    uint8_t b_number_power_filters{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<ethernet_networking_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

struct ncm_functional_descriptor
{
    static constexpr size_t k_size = 6U;
    uint16_t bcd_ncm_version{0x0100U};
    uint8_t bm_network_capabilities{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<ncm_functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

} // namespace iris::cdc
