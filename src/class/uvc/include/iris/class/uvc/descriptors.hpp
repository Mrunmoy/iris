// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file descriptors.hpp
/// @brief UVC 1.5 VC/VS descriptor codecs (USB-UVC-001).
/// @note Specs: UVC 1.5 Class §3.6–§3.9, App A/B; Uncompressed/MJPEG payload §3.1.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uvc
{

inline constexpr uint8_t k_cs_interface = 0x24U;
inline constexpr uint8_t k_cc_video = 0x0EU;
inline constexpr uint8_t k_sc_videocontrol = 0x01U;
inline constexpr uint8_t k_sc_videostreaming = 0x02U;
inline constexpr uint8_t k_sc_video_interface_collection = 0x03U;
inline constexpr uint8_t k_pc_protocol_15 = 0x01U;

inline constexpr uint16_t k_itt_camera = 0x0201U;
inline constexpr uint16_t k_tt_streaming = 0x0101U;

enum class vc_subtype : uint8_t
{
    header = 0x01U,
    input_terminal = 0x02U,
    output_terminal = 0x03U,
    processing_unit = 0x05U,
};

enum class vs_subtype : uint8_t
{
    input_header = 0x01U,
    format_uncompressed = 0x04U,
    frame_uncompressed = 0x05U,
    format_mjpeg = 0x06U,
    frame_mjpeg = 0x07U,
};

/// @brief VC header with one VideoStreaming interface (Table 3-3, n=1).
struct vc_header_descriptor
{
    static constexpr size_t k_size = 13U;
    uint16_t bcd_uvc{0x0150U};
    uint16_t w_total_length{0U};
    uint32_t dw_clock_frequency{48000000U};
    uint8_t b_in_collection{1U};
    uint8_t ba_interface_nr{1U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<vc_header_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Camera Terminal (Table 3-6).
struct camera_terminal_descriptor
{
    static constexpr size_t k_size = 18U;
    uint8_t b_terminal_id{1U};
    uint8_t b_assoc_terminal{0U};
    uint8_t i_terminal{0U};
    uint16_t w_objective_focal_length_min{0U};
    uint16_t w_objective_focal_length_max{0U};
    uint16_t w_ocular_focal_length{0U};
    std::array<uint8_t, 3U> bm_controls{{0U, 0U, 0U}};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<camera_terminal_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Processing Unit (Table 3-8).
struct processing_unit_descriptor
{
    static constexpr size_t k_size = 13U;
    uint8_t b_unit_id{2U};
    uint8_t b_source_id{1U};
    uint16_t w_max_multiplier{0U};
    std::array<uint8_t, 3U> bm_controls{{0U, 0U, 0U}};
    uint8_t i_processing{0U};
    uint8_t bm_video_standards{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<processing_unit_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Output Terminal without terminal-type extensions (Table 3-5, x=0).
struct output_terminal_descriptor
{
    static constexpr size_t k_size = 9U;
    uint8_t b_terminal_id{3U};
    uint16_t w_terminal_type{k_tt_streaming};
    uint8_t b_assoc_terminal{0U};
    uint8_t b_source_id{2U};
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

/// @brief Uncompressed Video Format Descriptor (Uncompressed Table 3-1).
struct format_uncompressed_descriptor
{
    static constexpr size_t k_size = 27U;
    uint8_t b_format_index{1U};
    uint8_t b_num_frame_descriptors{1U};
    std::array<uint8_t, 16U> guid_format{};
    uint8_t b_bits_per_pixel{16U};
    uint8_t b_default_frame_index{1U};
    uint8_t b_aspect_ratio_x{16U};
    uint8_t b_aspect_ratio_y{9U};
    uint8_t bm_interlace_flags{0U};
    uint8_t b_copy_protect{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<format_uncompressed_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Uncompressed Frame Descriptor with one discrete frame interval.
struct frame_uncompressed_descriptor
{
    static constexpr size_t k_size = 30U; ///< 26 + 4*1 discrete intervals.
    uint8_t b_frame_index{1U};
    uint8_t bm_capabilities{0U};
    uint16_t w_width{640U};
    uint16_t w_height{480U};
    uint32_t dw_min_bit_rate{0U};
    uint32_t dw_max_bit_rate{0U};
    uint32_t dw_max_video_frame_buffer_size{0U};
    uint32_t dw_default_frame_interval{333333U}; ///< ~30 fps in 100 ns units.
    uint32_t dw_frame_interval{333333U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<frame_uncompressed_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief MJPEG Video Format Descriptor (MJPEG Table 3-1).
struct format_mjpeg_descriptor
{
    static constexpr size_t k_size = 11U;
    uint8_t b_format_index{1U};
    uint8_t b_num_frame_descriptors{1U};
    uint8_t bm_flags{0U};
    uint8_t b_default_frame_index{1U};
    uint8_t b_aspect_ratio_x{16U};
    uint8_t b_aspect_ratio_y{9U};
    uint8_t bm_interlace_flags{0U};
    uint8_t b_copy_protect{0U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<format_mjpeg_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief MJPEG Frame Descriptor with one discrete frame interval.
struct frame_mjpeg_descriptor
{
    static constexpr size_t k_size = 30U;
    uint8_t b_frame_index{1U};
    uint8_t bm_capabilities{0U};
    uint16_t w_width{640U};
    uint16_t w_height{480U};
    uint32_t dw_min_bit_rate{0U};
    uint32_t dw_max_bit_rate{0U};
    uint32_t dw_max_video_frame_buffer_size{0U};
    uint32_t dw_default_frame_interval{333333U};
    uint32_t dw_frame_interval{333333U};

    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<frame_mjpeg_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief IAD field check for a Video Interface Collection (CC/SC/PC).
[[nodiscard]] constexpr bool is_video_iad(const uint8_t function_class,
                                          const uint8_t function_sub_class,
                                          const uint8_t function_protocol) noexcept
{
    return function_class == k_cc_video && function_sub_class == k_sc_video_interface_collection &&
           function_protocol == 0U;
}

// ── streaming input header ───────────────────────────────────
/// @brief UVC Table 3-13 input header with one-byte controls for up to 16 formats.
struct vs_input_header_descriptor
{
    static constexpr size_t k_max_formats = 16U;
    uint8_t b_num_formats{1U};
    uint16_t w_total_length{14U};
    uint8_t b_endpoint_address{0x81U};
    uint8_t bm_info{0U};
    uint8_t b_terminal_link{3U};
    uint8_t b_still_capture_method{0U};
    uint8_t b_trigger_support{0U};
    uint8_t b_trigger_usage{0U};
    std::array<uint8_t, k_max_formats> bma_controls{};
    /// @brief Descriptor wire size. @return Byte count.
    [[nodiscard]] size_t wire_size() const noexcept
    {
        return 13U + b_num_formats;
    }
    /// @brief Encode the bounded input header.
    /// @param out Destination. @return ok or validation error.
    /// @brief Encode fields after validating the wire structure.
    /// @param out Destination buffer.
    /// @return ok or a field/length error.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    /// @brief Decode an input header with one-byte format controls.
    /// @param bytes Wire bytes. @return Header or validation error.
    /// @brief Decode and validate wire fields.
    /// @param bytes Source buffer.
    /// @return Decoded value or a field/length error.
    [[nodiscard]] static core::result<vs_input_header_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};
} // namespace iris::uvc
