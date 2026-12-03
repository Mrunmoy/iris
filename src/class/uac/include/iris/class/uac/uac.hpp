// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uac.hpp
/// @brief UAC Mute/Volume/Clock controls and explicit feedback codecs (USB-UAC-002).
/// @note Specs: audio10.pdf §5.2.2.4; Audio2 consolidated §5.2.5.1/§5.2.5.7; USB-2.0 §5.12.4.2.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uac
{

// ── public protocol types and codecs ─────────────────────────

// UAC1 class-specific request codes (Table A-9).
inline constexpr uint8_t k_uac1_set_cur = 0x01U;
inline constexpr uint8_t k_uac1_set_min = 0x02U;
inline constexpr uint8_t k_uac1_set_max = 0x03U;
inline constexpr uint8_t k_uac1_set_res = 0x04U;
inline constexpr uint8_t k_uac1_get_cur = 0x81U;
inline constexpr uint8_t k_uac1_get_min = 0x82U;
inline constexpr uint8_t k_uac1_get_max = 0x83U;
inline constexpr uint8_t k_uac1_get_res = 0x84U;

// UAC2 class-specific request codes (Table A-14).
inline constexpr uint8_t k_uac2_cur = 0x01U;
inline constexpr uint8_t k_uac2_range = 0x02U;

inline constexpr uint8_t k_fu_mute_control = 0x01U;
inline constexpr uint8_t k_fu_volume_control = 0x02U;
inline constexpr uint8_t k_cs_sam_freq_control = 0x01U;

inline constexpr int16_t k_volume_silence = static_cast<int16_t>(0x8000);

/// @brief UAC1 Feature Unit Mute CUR (1 byte) and Volume CUR/MIN/MAX/RES (2 bytes).
struct feature_unit_controls_uac1
{
    uint8_t interface_number{0U}; ///< AudioControl interface address.
    uint8_t entity_id{3U};        ///< Descriptor entity ID.
    uint8_t channel_count{1U};    ///< Highest supported channel; zero is master.

    bool mute{false};
    int16_t volume_cur{0};
    int16_t volume_min{static_cast<int16_t>(0x8001)};
    int16_t volume_max{0x0000};
    int16_t volume_res{0x0100}; ///< 1 dB steps in 1/256 dB units.

    /// @brief Validate and execute a class request.
    /// @param setup Request envelope.
    /// @param data SET payload or GET destination.
    /// @return Response byte count or request error.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept;
};

/// @brief UAC2 Feature Unit Mute CUR and Volume CUR/RANGE (Layout 2).
struct feature_unit_controls_uac2
{
    uint8_t interface_number{0U}; ///< AudioControl interface address.
    uint8_t entity_id{3U};        ///< Descriptor entity ID.
    uint8_t channel_count{1U};    ///< Highest supported channel; zero is master.

    bool mute{false};
    int16_t volume_cur{0};
    int16_t volume_min{static_cast<int16_t>(0x8001)};
    int16_t volume_max{0x0000};
    int16_t volume_res{0x0100};

    /// @brief Validate and execute a class request.
    /// @param setup Request envelope.
    /// @param data SET payload or GET destination.
    /// @return Response byte count or request error.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept;
};

/// @brief UAC2 Clock Source sampling frequency CUR/RANGE (Layout 3, Hz).
struct clock_source_controls
{
    uint8_t interface_number{0U}; ///< AudioControl interface address.
    uint8_t entity_id{4U};        ///< Descriptor entity ID.

    uint32_t sample_freq_cur{48000U};
    uint32_t sample_freq_min{44100U};
    uint32_t sample_freq_max{48000U};
    uint32_t sample_freq_res{100U};

    /// @brief Validate and execute a class request.
    /// @param setup Request envelope.
    /// @param data SET payload or GET destination.
    /// @return Response byte count or request error.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept;
};

/// @brief Explicit feedback sample rate Ff (USB-2.0 §5.12.4.2).
struct feedback_value
{
    uint16_t integer_samples{0U}; ///< Whole samples per (micro)frame.
    uint16_t fraction{0U};        ///< Fractional part; FS uses 14 bits, HS uses 16 bits.
};

/// @brief Encode full-speed explicit feedback as unsigned 10.14 in three LE bytes.
/// @param value Sample rate. @param out Wire destination. @return ok or validation error.
[[nodiscard]] core::error encode_feedback_fs(feedback_value value, std::span<uint8_t> out) noexcept;

/// @brief Decode full-speed 10.14 feedback from three LE bytes.
/// @param bytes Wire feedback. @return Decoded value or validation error.
[[nodiscard]] core::result<feedback_value>
decode_feedback_fs(std::span<const uint8_t> bytes) noexcept;

/// @brief Encode high-speed explicit feedback as unsigned 16.16 in four LE bytes.
/// @param value Sample rate. @param out Wire destination. @return ok or validation error.
[[nodiscard]] core::error encode_feedback_hs(feedback_value value, std::span<uint8_t> out) noexcept;

/// @brief Decode high-speed 16.16 feedback from four LE bytes.
/// @param bytes Wire feedback. @return Decoded value or validation error.
[[nodiscard]] core::result<feedback_value>
decode_feedback_hs(std::span<const uint8_t> bytes) noexcept;

} // namespace iris::uac
