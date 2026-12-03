// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.hpp
/// @brief UAC1/UAC2 AudioControl and AudioStreaming descriptor codecs (USB-UAC-001).
/// @note Specs: audio10.pdf §4.3/§4.5; Audio2 consolidated §4.7/§4.9; frmts10.pdf §2.2.5–§2.2.6.1.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uac
{

inline constexpr uint8_t k_cs_interface = 0x24U; ///< CS_INTERFACE (UAC1 Table A-4).
inline constexpr uint8_t k_cs_endpoint = 0x25U;  ///< CS_ENDPOINT (UAC1 Table A-4).

inline constexpr uint8_t k_audio_class = 0x01U;           ///< AUDIO (Table A-1).
inline constexpr uint8_t k_subclass_audiocontrol = 0x01U; ///< AUDIOCONTROL.
inline constexpr uint8_t k_subclass_audiostreaming = 0x02U;
inline constexpr uint8_t k_subclass_midistreaming = 0x03U;

inline constexpr uint8_t k_ip_version_02_00 = 0x20U; ///< UAC2 IP_VERSION_02_00.

enum class ac_subtype : uint8_t
{
    header = 0x01U,
    input_terminal = 0x02U,
    output_terminal = 0x03U,
    feature_unit = 0x06U,
    clock_source = 0x0AU, ///< UAC2 only (Table A-9).
};

enum class as_subtype : uint8_t
{
    general = 0x01U,
    format_type = 0x02U,
};

inline constexpr uint8_t k_format_type_i = 0x01U;
inline constexpr uint16_t k_format_tag_pcm = 0x0001U; ///< TYPE_I PCM (Formats 1.0).

inline constexpr uint16_t k_terminal_usb_streaming = 0x0101U;
inline constexpr uint16_t k_terminal_microphone = 0x0201U;
inline constexpr uint16_t k_terminal_speaker = 0x0301U;

/// @brief UAC1 AC header with a single subordinate streaming interface (Table 4-2, n=1).
struct ac_header_descriptor_uac1
{
    static constexpr size_t k_size = 9U;
    uint16_t bcd_adc{0x0100U};
    uint16_t w_total_length{0U};
    uint8_t b_in_collection{1U};
    uint8_t ba_interface_nr{1U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<ac_header_descriptor_uac1>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief UAC1 Input Terminal (Table 4-3).
struct input_terminal_descriptor
{
    static constexpr size_t k_size = 12U;
    uint8_t b_terminal_id{1U};
    uint16_t w_terminal_type{k_terminal_microphone};
    uint8_t b_assoc_terminal{0U};
    uint8_t b_nr_channels{1U};
    uint16_t w_channel_config{0U};
    uint8_t i_channel_names{0U};
    uint8_t i_terminal{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<input_terminal_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief UAC1 Output Terminal (Table 4-4).
struct output_terminal_descriptor
{
    static constexpr size_t k_size = 9U;
    uint8_t b_terminal_id{2U};
    uint16_t w_terminal_type{k_terminal_usb_streaming};
    uint8_t b_assoc_terminal{0U};
    uint8_t b_source_id{1U};
    uint8_t i_terminal{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<output_terminal_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief UAC1 Feature Unit with master + one channel, bControlSize = 1 (Table 4-7).
struct feature_unit_descriptor_uac1
{
    static constexpr size_t k_size = 9U;
    static constexpr uint8_t k_control_size = 1U;
    static constexpr uint8_t k_channels = 1U;
    uint8_t b_unit_id{3U};
    uint8_t b_source_id{1U};
    uint8_t bma_controls_master{0x03U}; ///< Mute | Volume.
    uint8_t bma_controls_ch1{0x03U};
    uint8_t i_feature{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<feature_unit_descriptor_uac1>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief UAC2 Clock Source (Table 4-6).
struct clock_source_descriptor
{
    static constexpr size_t k_size = 8U;
    uint8_t b_clock_id{4U};
    uint8_t bm_attributes{0x03U}; ///< Internal programmable clock.
    uint8_t bm_controls{0x03U};   ///< Frequency readable+programmable.
    uint8_t b_assoc_terminal{0U};
    uint8_t i_clock_source{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<clock_source_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief UAC1 class-specific AS interface general descriptor (Table 4-19).
struct as_general_descriptor_uac1
{
    static constexpr size_t k_size = 7U;
    uint8_t b_terminal_link{2U};
    uint8_t b_delay{1U};
    uint16_t w_format_tag{k_format_tag_pcm};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<as_general_descriptor_uac1>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Type I Format Type descriptor with one discrete sampling frequency (Tables 2-1/2-3).
struct type_i_format_descriptor
{
    static constexpr size_t k_size = 11U;
    uint8_t b_nr_channels{2U};
    uint8_t b_subframe_size{2U};
    uint8_t b_bit_resolution{16U};
    uint32_t t_sam_freq{48000U}; ///< Hz; encoded as 3 LE bytes.

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<type_i_format_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Describes the UAC2-required zero-bandwidth alternate setting 0 pattern.
struct as_alternate_setting_info
{
    uint8_t alternate_setting{0U};
    uint8_t num_endpoints{0U};
    uint8_t endpoint_attributes{0x01U}; ///< Actual data endpoint bmAttributes.
};

/// @brief Validate UAC2 zero-bandwidth alt 0 plus an active alt with an isoc data endpoint.
/// @param alts Alternate summaries including endpoint attributes. @return Valid layout.
[[nodiscard]] bool
has_zero_bandwidth_alt0_pattern(std::span<const as_alternate_setting_info> alts) noexcept;

// ── UAC2 descriptors ─────────────────────────────────────────
/// @brief Fixed-layout UAC2 ac_header_descriptor_uac2 wire codec.
struct ac_header_descriptor_uac2
{
    static constexpr size_t k_size = 9U;
    uint16_t bcd_adc{0x0200U};
    uint8_t b_category{0U};
    uint16_t w_total_length{9U};
    uint8_t bm_controls{0U};
    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<ac_header_descriptor_uac2>
    decode(std::span<const uint8_t> bytes) noexcept;
};
/// @brief Fixed-layout UAC2 as_general_descriptor_uac2 wire codec.
struct as_general_descriptor_uac2
{
    static constexpr size_t k_size = 16U;
    uint8_t b_terminal_link{2U};
    uint8_t bm_controls{0U};
    uint8_t b_format_type{1U};
    uint32_t bm_formats{1U};
    uint8_t b_nr_channels{2U};
    uint32_t bm_channel_config{3U};
    uint8_t i_channel_names{0U};
    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<as_general_descriptor_uac2>
    decode(std::span<const uint8_t> bytes) noexcept;
};
/// @brief Fixed-layout UAC2 type_i_format_descriptor_uac2 wire codec.
struct type_i_format_descriptor_uac2
{
    static constexpr size_t k_size = 6U;
    uint8_t b_format_type{1U};
    uint8_t b_subslot_size{2U};
    uint8_t b_bit_resolution{16U};
    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<type_i_format_descriptor_uac2>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Validate alternate settings and the active data endpoint transfer type.
/// @param alts Alternate descriptor summaries. @return Whether the layout is valid.
[[nodiscard]] inline bool
is_valid_alt_setting_layout(std::span<const as_alternate_setting_info> alts) noexcept
{
    return has_zero_bandwidth_alt0_pattern(alts);
}

} // namespace iris::uac
