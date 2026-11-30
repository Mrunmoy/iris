// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file eem.cpp
/// @brief CDC EEM header codec and Echo handling (USB-EEM-001).

#include "iris/class/cdc/eem.hpp"

#include "iris/core/byte_order.hpp"

namespace iris::cdc
{

uint16_t eem_header::encode_raw() const noexcept
{
    if (type == eem_packet_kind::data)
    {
        uint16_t raw = static_cast<uint16_t>(length_or_param & 0x3FFFU);
        if (crc_calculated)
        {
            raw = static_cast<uint16_t>(raw | 0x4000U);
        }
        return raw; // bmType = 0
    }
    uint16_t raw = 0x8000U; // bmType = 1
    raw = static_cast<uint16_t>(
        raw | (static_cast<uint16_t>(static_cast<uint8_t>(command) & 0x07U) << 11U));
    raw = static_cast<uint16_t>(raw | (length_or_param & 0x07FFU));
    return raw;
}

core::result<eem_header> eem_header::decode_raw(const uint16_t raw) noexcept
{
    eem_header out{};
    if ((raw & 0x8000U) == 0U)
    {
        out.type = eem_packet_kind::data;
        out.crc_calculated = (raw & 0x4000U) != 0U;
        out.length_or_param = static_cast<uint16_t>(raw & 0x3FFFU);
        return out;
    }
    out.type = eem_packet_kind::command;
    out.command = static_cast<eem_command>((raw >> 11U) & 0x07U);
    out.length_or_param = static_cast<uint16_t>(raw & 0x07FFU);
    return out;
}

core::error eem_header::encode(const std::span<uint8_t> out) const noexcept
{
    return core::store_le16(out, 0U, encode_raw());
}

core::result<eem_header> eem_header::decode(const std::span<const uint8_t> bytes) noexcept
{
    const auto raw = core::load_le16(bytes, 0U);
    if (!raw.has_value())
    {
        return core::error::invalid_length;
    }
    return decode_raw(raw.value());
}

core::result<size_t> eem_build_echo_response(const std::span<uint8_t> out,
                                             const std::span<const uint8_t> echo_payload) noexcept
{
    if (echo_payload.size() > 0x07FFU)
    {
        return core::error::invalid_length;
    }
    const size_t total = 2U + echo_payload.size();
    if (out.size() < total)
    {
        return core::error::invalid_length;
    }
    eem_header hdr{};
    hdr.type = eem_packet_kind::command;
    hdr.command = eem_command::echo_response;
    hdr.length_or_param = static_cast<uint16_t>(echo_payload.size());
    const auto err = hdr.encode(out);
    if (err != core::error::ok)
    {
        return err;
    }
    for (size_t i = 0U; i < echo_payload.size(); ++i)
    {
        out[2U + i] = echo_payload[i];
    }
    return total;
}

eem_device::eem_device(bridge::network_interface& net) noexcept
    : m_net(net)
{
}

core::result<size_t> eem_device::handle_packet(const std::span<const uint8_t> packet,
                                               const std::span<uint8_t> response_out) noexcept
{
    const auto hdr = eem_header::decode(packet);
    if (!hdr.has_value())
    {
        return hdr.err();
    }
    if (hdr.value().type == eem_packet_kind::data)
    {
        const size_t frame_len = hdr.value().length_or_param;
        if (packet.size() < 2U + frame_len)
        {
            return core::error::invalid_length;
        }
        // Frame includes trailing 4-byte CRC or sentinel; bridge wants payload without FCS.
        if (frame_len < 18U) // 14 header + 4 CRC
        {
            return core::error::invalid_length;
        }
        const auto frame = packet.subspan(2U, frame_len - 4U);
        const auto err = m_net.send_frame(frame);
        if (err != core::error::ok)
        {
            return err;
        }
        return size_t{0U};
    }

    if (hdr.value().command == eem_command::echo)
    {
        const size_t payload_len = hdr.value().length_or_param;
        if (packet.size() < 2U + payload_len)
        {
            return core::error::invalid_length;
        }
        return eem_build_echo_response(response_out, packet.subspan(2U, payload_len));
    }
    return size_t{0U};
}

} // namespace iris::cdc
