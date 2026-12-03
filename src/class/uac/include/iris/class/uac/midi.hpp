// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file midi.hpp
/// @brief USB-MIDI 1.0 32-bit Event Packet codecs (USB-MIDI-001).
/// @note Spec: midi10.pdf §3.2.1, §4 / Table 4-1.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uac
{

// ── public protocol types and codecs ─────────────────────────

inline constexpr size_t k_midi_event_packet_size = 4U;

/// @brief USB-MIDI Table 4-1 Code Index Number.
enum class midi_cin : uint8_t
{
    miscellaneous = 0x0U,
    cable_events = 0x1U,
    system_common_2 = 0x2U,
    system_common_3 = 0x3U,
    sysex_starts = 0x4U,
    system_common_1_or_sysex_ends_1 = 0x5U,
    sysex_ends_2 = 0x6U,
    sysex_ends_3 = 0x7U,
    note_off = 0x8U,
    note_on = 0x9U,
    poly_keypress = 0xAU,
    control_change = 0xBU,
    program_change = 0xCU,
    channel_pressure = 0xDU,
    pitch_bend = 0xEU,
    single_byte = 0xFU,
};

/// @brief One 32-bit USB-MIDI Event Packet (Cable + CIN + 3 MIDI bytes).
struct midi_event_packet
{
    uint8_t cable{0U}; ///< 0..15 Embedded MIDI Jack number.
    midi_cin cin{midi_cin::note_on};
    std::array<uint8_t, 3U> midi{{0U, 0U, 0U}};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<midi_event_packet>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Expected MIDI_x payload size for a CIN (Table 4-1); 0 means reserved/variable.
/// @param cin Code Index Number. @return Significant MIDI byte count.
[[nodiscard]] constexpr uint8_t midi_cin_payload_size(const midi_cin cin) noexcept
{
    switch (cin)
    {
        case midi_cin::system_common_2:
        case midi_cin::sysex_ends_2:
        case midi_cin::program_change:
        case midi_cin::channel_pressure: return 2U;
        case midi_cin::system_common_3:
        case midi_cin::sysex_starts:
        case midi_cin::sysex_ends_3:
        case midi_cin::note_off:
        case midi_cin::note_on:
        case midi_cin::poly_keypress:
        case midi_cin::control_change:
        case midi_cin::pitch_bend: return 3U;
        case midi_cin::system_common_1_or_sysex_ends_1:
        case midi_cin::single_byte: return 1U;
        default: return 0U;
    }
}

} // namespace iris::uac
