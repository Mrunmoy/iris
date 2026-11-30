// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ncm.hpp
/// @brief CDC NCM NTB16 parse/build and GetNtbParameters (USB-NCM-001).
/// @note Spec: NCM 1.0 §§3.2–3.4, 6.2.1 Tables 3-1, 3-3, 6-3.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc
{

inline constexpr uint32_t k_nth16_signature = 0x484D434EU;
inline constexpr uint32_t k_ndp16_signature_ncm0 = 0x304D434EU;
inline constexpr uint32_t k_ndp16_signature_ncm1 = 0x314D434EU;
inline constexpr uint16_t k_nth16_header_length = 0x000CU;
inline constexpr uint8_t k_request_get_ntb_parameters = 0x80U;

struct nth16
{
    static constexpr size_t k_size = 12U;
    uint32_t dw_signature{k_nth16_signature};
    uint16_t w_header_length{k_nth16_header_length};
    uint16_t w_sequence{0U};
    uint16_t w_block_length{0U};
    uint16_t w_ndp_index{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<nth16> decode(std::span<const uint8_t> bytes) noexcept;
};

struct ndp16_datagram
{
    uint16_t index{0U};
    uint16_t length{0U};
};

template <size_t MaxDatagrams>
struct ndp16
{
    static_assert(MaxDatagrams >= 1U);
    static constexpr size_t k_header_size = 8U;
    static constexpr size_t k_entry_size = 4U;
    static constexpr size_t k_max_size = k_header_size + (MaxDatagrams + 1U) * k_entry_size;

    uint32_t dw_signature{k_ndp16_signature_ncm0};
    uint16_t w_next_ndp_index{0U};
    uint16_t count{0U};
    std::array<ndp16_datagram, MaxDatagrams> datagrams{};

    [[nodiscard]] uint16_t wire_length() const noexcept
    {
        return static_cast<uint16_t>(k_header_size + (count + 1U) * k_entry_size);
    }

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<ndp16> decode(std::span<const uint8_t> bytes) noexcept;
};

struct ntb_parameters
{
    static constexpr size_t k_size = 0x1CU;
    uint16_t w_length{k_size};
    uint16_t bm_ntb_formats_supported{0x0001U};
    uint32_t dw_ntb_in_max_size{2048U};
    uint16_t w_ndp_in_divisor{4U};
    uint16_t w_ndp_in_payload_remainder{0U};
    uint16_t w_ndp_in_alignment{4U};
    uint16_t reserved14{0U};
    uint32_t dw_ntb_out_max_size{2048U};
    uint16_t w_ndp_out_divisor{4U};
    uint16_t w_ndp_out_payload_remainder{0U};
    uint16_t w_ndp_out_alignment{4U};
    uint16_t w_ntb_out_max_datagrams{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<ntb_parameters>
    decode(std::span<const uint8_t> bytes) noexcept;
};

[[nodiscard]] core::result<size_t> build_ntb16(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const uint8_t> frame) noexcept;

[[nodiscard]] core::result<size_t>
parse_ntb16_first_datagram(std::span<const uint8_t> ntb, std::span<uint8_t> frame_out) noexcept;

class ncm_device final : public device::control_handler
{
public:
    explicit ncm_device(bridge::network_interface& net, uint8_t interface_number = 0U,
                        ntb_parameters params = {}) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] const ntb_parameters& parameters() const noexcept
    {
        return m_params;
    }
    [[nodiscard]] bridge::network_interface& net() noexcept
    {
        return m_net;
    }

private:
    bridge::network_interface& m_net;
    uint8_t m_interface{0U};
    ntb_parameters m_params{};
};

template <size_t MaxDatagrams>
core::error ndp16<MaxDatagrams>::encode(const std::span<uint8_t> out) const noexcept
{
    const uint16_t length = wire_length();
    if (out.size() < length || count > MaxDatagrams)
    {
        return core::error::invalid_length;
    }
    if ((length % 4U) != 0U || length < 16U)
    {
        return core::error::malformed;
    }
    (void)core::store_le32(out, 0U, dw_signature);
    (void)core::store_le16(out, 4U, length);
    (void)core::store_le16(out, 6U, w_next_ndp_index);
    for (uint16_t i = 0U; i < count; ++i)
    {
        const size_t off = k_header_size + static_cast<size_t>(i) * k_entry_size;
        (void)core::store_le16(out, off, datagrams[i].index);
        (void)core::store_le16(out, off + 2U, datagrams[i].length);
    }
    const size_t term = k_header_size + static_cast<size_t>(count) * k_entry_size;
    (void)core::store_le16(out, term, 0U);
    (void)core::store_le16(out, term + 2U, 0U);
    return core::error::ok;
}

template <size_t MaxDatagrams>
core::result<ndp16<MaxDatagrams>>
ndp16<MaxDatagrams>::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < 16U)
    {
        return core::error::invalid_length;
    }
    const auto signature = core::load_le32(bytes, 0U);
    const auto length = core::load_le16(bytes, 4U);
    const auto next = core::load_le16(bytes, 6U);
    if (!signature.has_value() || !length.has_value() || !next.has_value())
    {
        return core::error::invalid_length;
    }
    if (signature.value() != k_ndp16_signature_ncm0 && signature.value() != k_ndp16_signature_ncm1)
    {
        return core::error::malformed;
    }
    if (length.value() < 16U || (length.value() % 4U) != 0U || bytes.size() < length.value())
    {
        return core::error::malformed;
    }
    const size_t entry_bytes = static_cast<size_t>(length.value()) - k_header_size;
    if ((entry_bytes % k_entry_size) != 0U)
    {
        return core::error::malformed;
    }
    const size_t entry_count = entry_bytes / k_entry_size;
    if (entry_count < 1U)
    {
        return core::error::malformed;
    }
    ndp16 out{};
    out.dw_signature = signature.value();
    out.w_next_ndp_index = next.value();
    out.count = 0U;
    for (size_t i = 0U; i + 1U < entry_count; ++i)
    {
        const size_t off = k_header_size + i * k_entry_size;
        const auto index = core::load_le16(bytes, off);
        const auto dlen = core::load_le16(bytes, off + 2U);
        if (!index.has_value() || !dlen.has_value())
        {
            return core::error::invalid_length;
        }
        if (index.value() == 0U && dlen.value() == 0U)
        {
            break;
        }
        if (out.count >= MaxDatagrams)
        {
            return core::error::overflow;
        }
        out.datagrams[out.count].index = index.value();
        out.datagrams[out.count].length = dlen.value();
        ++out.count;
    }
    return out;
}

} // namespace iris::cdc
