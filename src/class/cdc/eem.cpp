// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file eem.cpp
/// @brief CDC EEM header codec, transfer parser and data packet builder (USB-EEM-001).

#include "iris/class/cdc/eem.hpp"

#include "iris/class/cdc/wire.hpp"
#include "iris/core/byte_order.hpp"

#include <algorithm>

namespace iris::cdc
{

// ── file-local ───────────────────────────────────────────────

namespace
{

constexpr uint16_t k_type_bit = 0x8000U;
constexpr uint16_t k_crc_bit = 0x4000U;      // data: bmCRC
constexpr uint16_t k_reserved_bit = 0x4000U; // command: bmReserved
constexpr uint8_t k_first_reserved_command = 6U;
constexpr size_t k_min_frame = bridge::network_interface::k_ethernet_header_bytes;

} // namespace

// ── header ───────────────────────────────────────────────────

uint16_t eem_header::encode_raw() const noexcept
{
    if (type == eem_packet_kind::data)
    {
        uint16_t raw = static_cast<uint16_t>(length_or_param & k_eem_max_data_length);
        if (crc_calculated)
        {
            raw = static_cast<uint16_t>(raw | k_crc_bit);
        }
        return raw;
    }
    uint16_t raw = k_type_bit;
    raw = static_cast<uint16_t>(
        raw | (static_cast<uint16_t>(static_cast<uint8_t>(command) & 0x07U) << 11U));
    raw = static_cast<uint16_t>(raw | (length_or_param & k_eem_max_command_param));
    return raw;
}

core::result<eem_header> eem_header::decode_raw(const uint16_t raw) noexcept
{
    eem_header out{};
    if ((raw & k_type_bit) == 0U)
    {
        out.type = eem_packet_kind::data;
        out.crc_calculated = (raw & k_crc_bit) != 0U;
        out.length_or_param = static_cast<uint16_t>(raw & k_eem_max_data_length);
        return out;
    }
    // EEM Figure 13: a command with bmReserved set is discarded; codes 6-7 are reserved
    // (Table 9) and carry no defined payload length.
    const auto code = static_cast<uint8_t>((raw >> 11U) & 0x07U);
    if ((raw & k_reserved_bit) != 0U || code >= k_first_reserved_command)
    {
        return core::error::malformed;
    }
    out.type = eem_packet_kind::command;
    out.command = static_cast<eem_command>(code);
    out.length_or_param = static_cast<uint16_t>(raw & k_eem_max_command_param);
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

// ── packet builders ──────────────────────────────────────────

core::result<size_t> eem_build_echo_response(const std::span<uint8_t> out,
                                             const std::span<const uint8_t> echo_payload) noexcept
{
    if (echo_payload.size() > k_eem_max_command_param)
    {
        return core::error::invalid_length;
    }
    const size_t total = k_eem_header_size + echo_payload.size();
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
    std::copy(echo_payload.begin(), echo_payload.end(), out.begin() + 2);
    return total;
}

core::result<size_t> build_data_packet(const std::span<uint8_t> out,
                                       const std::span<const uint8_t> frame,
                                       const bool with_crc) noexcept
{
    const size_t length = frame.size() + k_eem_crc_size;
    if (frame.size() < k_min_frame || length > k_eem_max_data_length)
    {
        return core::error::invalid_length;
    }
    const size_t total = k_eem_header_size + length;
    if (out.size() < total)
    {
        return core::error::invalid_length;
    }
    // CRC first: when the frame already sits at out[2] the copy below is an identity move.
    const uint32_t crc = with_crc ? crc32_ieee(frame) : 0U;
    if (frame.data() != out.data() + k_eem_header_size)
    {
        std::copy(frame.begin(), frame.end(), out.begin() + 2);
    }
    eem_header hdr{};
    hdr.type = eem_packet_kind::data;
    hdr.crc_calculated = with_crc;
    hdr.length_or_param = static_cast<uint16_t>(length);
    wire_writer w{out};
    w.le16(0U, hdr.encode_raw());
    const size_t trailer = k_eem_header_size + frame.size();
    if (with_crc)
    {
        w.le32(trailer, crc); // IEEE 802.3 FCS order: least-significant byte first
    }
    else
    {
        w.be32(trailer, k_eem_sentinel_crc); // bytes DE AD BE EF
    }
    if (w.status() != core::error::ok)
    {
        return w.status();
    }
    return total;
}

// ── device ───────────────────────────────────────────────────

eem_device::eem_device(bridge::network_interface& net) noexcept
    : m_net(net)
{
}

// ── receive ──────────────────────────────────────────────────

core::result<eem_transfer_result>
eem_device::handle_transfer(const std::span<const uint8_t> transfer,
                            const std::span<uint8_t> response_out) noexcept
{
    eem_transfer_result result{};
    size_t offset = 0U;
    // Each packet consumes at least its 2-byte header, bounding the loop by transfer.size()/2.
    while (offset < transfer.size())
    {
        const auto outcome =
            process_one(transfer.subspan(offset), response_out.subspan(result.response_bytes));
        if (!outcome.has_value())
        {
            return outcome.err();
        }
        offset += outcome.value().consumed;
        result.response_bytes += outcome.value().response;
        result.frames += outcome.value().frame ? 1U : 0U;
        ++result.packets;
    }
    return result;
}

core::result<size_t> eem_device::handle_packet(const std::span<const uint8_t> packet,
                                               const std::span<uint8_t> response_out) noexcept
{
    const auto outcome = process_one(packet, response_out);
    if (!outcome.has_value())
    {
        return outcome.err();
    }
    return outcome.value().response;
}

core::result<eem_device::packet_outcome>
eem_device::process_one(const std::span<const uint8_t> bytes,
                        const std::span<uint8_t> response) noexcept
{
    const auto hdr = eem_header::decode(bytes);
    if (!hdr.has_value())
    {
        return hdr.err();
    }
    packet_outcome outcome{};
    const size_t payload_len = hdr.value().length_or_param;

    if (hdr.value().type == eem_packet_kind::data)
    {
        // §5.1.2.3.1: a ZLE (header 0x0000) only pads the transfer to a short packet.
        if (payload_len == 0U && !hdr.value().crc_calculated)
        {
            outcome.consumed = k_eem_header_size;
            return outcome;
        }
        if (bytes.size() - k_eem_header_size < payload_len)
        {
            return core::error::invalid_length;
        }
        const auto err =
            forward_data(bytes.subspan(k_eem_header_size, payload_len), hdr.value().crc_calculated);
        if (err != core::error::ok)
        {
            return err;
        }
        outcome.consumed = k_eem_header_size + payload_len;
        outcome.frame = true;
        return outcome;
    }

    // Only Echo and Echo Response carry a payload; the other parameters are not lengths.
    const bool has_payload = hdr.value().command == eem_command::echo ||
                             hdr.value().command == eem_command::echo_response;
    const size_t consumed = k_eem_header_size + (has_payload ? payload_len : 0U);
    if (bytes.size() < consumed)
    {
        return core::error::invalid_length;
    }
    outcome.consumed = consumed;
    if (hdr.value().command == eem_command::echo)
    {
        const auto built =
            eem_build_echo_response(response, bytes.subspan(k_eem_header_size, payload_len));
        if (!built.has_value())
        {
            return core::error::no_buffer;
        }
        outcome.response = built.value();
    }
    return outcome;
}

core::error eem_device::forward_data(const std::span<const uint8_t> payload,
                                     const bool crc) noexcept
{
    if (payload.size() < k_min_frame + k_eem_crc_size ||
        payload.size() - k_eem_crc_size > m_net.max_frame_bytes())
    {
        return core::error::invalid_length;
    }
    const size_t frame_len = payload.size() - k_eem_crc_size;
    const auto frame = payload.first(frame_len);
    wire_reader r{payload};
    if (crc)
    {
        const uint32_t received = r.le32(frame_len);
        if (r.status() != core::error::ok)
        {
            return r.status();
        }
        if (received != crc32_ieee(frame))
        {
            return core::error::crc_error;
        }
    }
    else
    {
        const uint32_t sentinel = r.be32(frame_len);
        if (r.status() != core::error::ok)
        {
            return r.status();
        }
        if (sentinel != k_eem_sentinel_crc)
        {
            return core::error::crc_error;
        }
    }
    return m_net.send_frame(frame);
}

// ── transmit ─────────────────────────────────────────────────

core::result<size_t> eem_device::pull_bulk_in(const std::span<uint8_t> out,
                                              const bool with_crc) noexcept
{
    const size_t max_frame = m_net.max_frame_bytes();
    if (out.size() < k_eem_header_size + k_eem_crc_size ||
        out.size() - k_eem_header_size - k_eem_crc_size < max_frame)
    {
        return core::error::no_buffer;
    }
    // Receive straight into the payload slot so build_data_packet needs no copy.
    const auto slot = out.subspan(k_eem_header_size, max_frame);
    const auto polled = m_net.poll_rx(slot);
    if (!polled.has_value())
    {
        return polled.err();
    }
    return build_data_packet(out, std::span<const uint8_t>(slot.data(), polled.value()), with_crc);
}

} // namespace iris::cdc
