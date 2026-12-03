// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#include "iris/usb/packet.hpp"

#include "iris/usb/crc.hpp"
namespace iris::usb
{
// ── file-local ──────────────────────────────────────────────
namespace
{
[[nodiscard]] bool addressed(pid type) noexcept
{
    return type == pid::out || type == pid::in || type == pid::setup || type == pid::ping;
}
[[nodiscard]] core::error encode_field(pid type, uint16_t field, std::span<uint8_t> out) noexcept
{
    if (out.size() < 3U)
    {
        return core::error::invalid_length;
    }
    const uint16_t wire =
        static_cast<uint16_t>(field | (static_cast<uint16_t>(crc5(field)) << 11U));
    out[0] = encode_pid_byte(type);
    out[1] = static_cast<uint8_t>(wire);
    out[2] = static_cast<uint8_t>(wire >> 8U);
    return core::error::ok;
}
[[nodiscard]] core::result<uint16_t> decode_field(std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() != 3U)
    {
        return core::error::invalid_length;
    }
    const uint16_t wire = static_cast<uint16_t>(bytes[1] | (static_cast<uint16_t>(bytes[2]) << 8U));
    if (!check_crc5(wire))
    {
        return core::error::malformed;
    }
    return static_cast<uint16_t>(wire & 0x7FFU);
}
} // namespace
// ── packet identifiers ──────────────────────────────────────
core::result<pid> decode_pid_byte(uint8_t byte) noexcept
{
    // USB-2.0 Table 8-1: all nonzero four-bit values are assigned.
    const uint8_t p = byte & 0x0FU;
    if (p == 0U || p != ((~(byte >> 4U)) & 0x0FU))
    {
        return core::error::malformed;
    }
    return static_cast<pid>(p);
}
// ── tokens ──────────────────────────────────────────────────
core::error encode_token(token_packet token, std::span<uint8_t> out) noexcept
{
    if (!addressed(token.type) || token.address > 127U || token.endpoint > 15U)
    {
        return core::error::invalid_argument;
    }
    return encode_field(token.type, token_field(token.address, token.endpoint), out);
}
core::result<token_packet> decode_token(std::span<const uint8_t> bytes) noexcept
{
    const core::result<uint16_t> field = decode_field(bytes);
    if (!field)
    {
        return field.err();
    }
    const core::result<pid> type = decode_pid_byte(bytes[0]);
    if (!type || !addressed(type.value()))
    {
        return core::error::malformed;
    }
    return token_packet{type.value(), static_cast<uint8_t>(field.value() & 127U),
                        static_cast<uint8_t>(field.value() >> 7U)};
}
core::error encode_sof(uint16_t frame, std::span<uint8_t> out) noexcept
{
    if (frame > 2047U)
    {
        return core::error::invalid_argument;
    }
    return encode_field(pid::sof, frame, out);
}
core::result<uint16_t> decode_sof(std::span<const uint8_t> bytes) noexcept
{
    const core::result<uint16_t> field = decode_field(bytes);
    if (!field)
    {
        return field.err();
    }
    const core::result<pid> type = decode_pid_byte(bytes[0]);
    if (!type || type.value() != pid::sof)
    {
        return core::error::malformed;
    }
    return field.value();
}
} // namespace iris::usb
