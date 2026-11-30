// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_stream.hpp
/// @brief VS_PROBE_CONTROL / VS_COMMIT_CONTROL negotiation (USB-UVC-002).
/// @note Spec: UVC 1.5 Class §4.3.1.1, Tables 4-75/4-76/4-77, Appendix A.8–A.9.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uvc
{

inline constexpr uint8_t k_set_cur = 0x01U;
inline constexpr uint8_t k_get_cur = 0x81U;
inline constexpr uint8_t k_get_min = 0x82U;
inline constexpr uint8_t k_get_max = 0x83U;
inline constexpr uint8_t k_get_res = 0x84U;
inline constexpr uint8_t k_get_len = 0x85U;
inline constexpr uint8_t k_get_info = 0x86U;
inline constexpr uint8_t k_get_def = 0x87U;

inline constexpr uint8_t k_vs_probe_control = 0x01U;
inline constexpr uint8_t k_vs_commit_control = 0x02U;

/// @brief Video Probe and Commit Controls parameter block (Table 4-75, wLength 48).
struct probe_commit_controls
{
    static constexpr size_t k_size = 48U;

    uint16_t bm_hint{0U};
    uint8_t b_format_index{1U};
    uint8_t b_frame_index{1U};
    uint32_t dw_frame_interval{333333U};
    uint16_t w_key_frame_rate{0U};
    uint16_t w_p_frame_rate{0U};
    uint16_t w_comp_quality{0U};
    uint16_t w_comp_window_size{0U};
    uint16_t w_delay{0U};
    uint32_t dw_max_video_frame_size{0U};
    uint32_t dw_max_payload_transfer_size{0U};
    uint32_t dw_clock_frequency{48000000U};
    uint8_t bm_framing_info{0U};
    uint8_t b_prefered_version{0U};
    uint8_t b_min_version{0U};
    uint8_t b_max_version{0U};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<probe_commit_controls>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Negotiates Probe and Commit controls for one VideoStreaming interface.
class uvc_stream_negotiator
{
public:
    explicit uvc_stream_negotiator(uint8_t interface_number = 1U) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept;

    [[nodiscard]] const probe_commit_controls& probe() const noexcept
    {
        return m_probe;
    }
    [[nodiscard]] const probe_commit_controls& commit() const noexcept
    {
        return m_commit;
    }
    [[nodiscard]] bool committed() const noexcept
    {
        return m_committed;
    }

    void set_defaults(const probe_commit_controls& defaults) noexcept;

private:
    uint8_t m_interface{1U};
    probe_commit_controls m_probe{};
    probe_commit_controls m_min{};
    probe_commit_controls m_max{};
    probe_commit_controls m_def{};
    probe_commit_controls m_commit{};
    bool m_committed{false};
};

} // namespace iris::uvc
