// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file midi.cpp
/// @brief USB-MIDI Event Packet codecs (USB-MIDI-001).

#include "iris/class/uac/midi.hpp"

namespace iris::uac
{

core::error midi_event_packet::encode(const std::span<uint8_t> out) const noexcept
{
    if (out.size() < k_midi_event_packet_size)
    {
        return core::error::invalid_length;
    }
    if (cable > 0x0FU)
    {
        return core::error::invalid_argument;
    }
    out[0] = static_cast<uint8_t>((cable << 4U) | (static_cast<uint8_t>(cin) & 0x0FU));
    out[1] = midi[0];
    out[2] = midi[1];
    out[3] = midi[2];
    return core::error::ok;
}

core::result<midi_event_packet>
midi_event_packet::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_midi_event_packet_size)
    {
        return core::error::invalid_length;
    }
    midi_event_packet out{};
    out.cable = static_cast<uint8_t>((bytes[0] >> 4U) & 0x0FU);
    out.cin = static_cast<midi_cin>(bytes[0] & 0x0FU);
    out.midi[0] = bytes[1];
    out.midi[1] = bytes[2];
    out.midi[2] = bytes[3];
    return out;
}

} // namespace iris::uac
