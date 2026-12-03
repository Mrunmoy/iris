// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uvc_host.hpp
/// @brief Zero-allocation UVC host class driver: discovery, Probe/Commit, frame reassembly.
/// @note Specs: UVC 1.1 / UVC 1.5 Class §2.4.3 (VS interface, payload headers), §3.7–§3.9
///       (descriptors), §4.3.1.1 (Probe/Commit); Uncompressed and MJPEG payload §3.1;
///       USB-2.0 §9.4.10 (SET_INTERFACE). Uses DD-014 class-transfer dispatch.

#pragma once

#include "iris/class/uvc/payload.hpp"
#include "iris/class/uvc/uvc_stream.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::uvc
{

// ── discovered stream capabilities ───────────────────────────

/// @brief One VS format descriptor (Uncompressed or MJPEG).
struct uvc_format_info
{
    uint8_t format_index{0U};        ///< bFormatIndex.
    uint8_t subtype{0U};             ///< VS_FORMAT_* subtype.
    uint8_t num_frames{0U};          ///< bNumFrameDescriptors.
    uint8_t bits_per_pixel{0U};      ///< Uncompressed only, else 0.
    std::array<uint8_t, 16U> guid{}; ///< Uncompressed guidFormat.
};

/// @brief One VS frame descriptor (resolution and supported intervals).
struct uvc_frame_info
{
    static constexpr size_t k_max_intervals = 8U; ///< Recorded discrete intervals.

    uint8_t format_index{0U};                          ///< Owning bFormatIndex.
    uint8_t frame_index{0U};                           ///< bFrameIndex.
    uint16_t width{0U};                                ///< wWidth.
    uint16_t height{0U};                               ///< wHeight.
    uint32_t max_frame_buffer_bytes{0U};               ///< dwMaxVideoFrameBufferSize.
    uint32_t default_interval{0U};                     ///< dwDefaultFrameInterval (100 ns).
    uint8_t interval_type{0U};                         ///< 0 = continuous, else discrete count.
    uint8_t interval_count{0U};                        ///< Entries recorded in @ref intervals.
    std::array<uint32_t, k_max_intervals> intervals{}; ///< Discrete list or min/max/step.
};

/// @brief One VS alternate setting carrying an isochronous IN endpoint.
struct uvc_alt_setting
{
    uint8_t alternate_setting{0U};           ///< bAlternateSetting.
    usb::endpoint_address endpoint{};        ///< Isochronous IN endpoint.
    uint16_t max_packet_size{0U};            ///< wMaxPacketSize bits 10..0.
    uint8_t transactions_per_microframe{1U}; ///< wMaxPacketSize bits 12..11 plus one.
    uint8_t interval{0U};                    ///< bInterval.

    /// @brief Bytes this alternate can move per service interval.
    [[nodiscard]] uint32_t payload_capacity() const noexcept
    {
        return static_cast<uint32_t>(max_packet_size) * transactions_per_microframe;
    }
};

/// @brief Metadata of a reassembled frame.
struct uvc_frame_meta
{
    uint32_t size{0U};   ///< Video bytes.
    uint32_t pts{0U};    ///< dwPresentationTime of the frame (if @ref has_pts).
    bool has_pts{false}; ///< Whether any payload carried PTS.
    bool fid{false};     ///< Frame ID bit of the frame.
    bool eof{false};     ///< Ended by EOF (false: implicit FID-toggle boundary).
};

/// @brief Application hook for reassembled frames.
class uvc_frame_listener
{
public:
    // ── notifications ────────────────────────────────────────

    /// @brief A complete, error-free frame is in the caller-owned buffer.
    /// @param frame Borrowed frame bytes; valid until @ref uvc_host::release_frame.
    /// @param meta Frame metadata.
    /// @note Calling @ref uvc_host::release_frame here keeps the stream capturing.
    virtual void on_frame(std::span<const uint8_t> frame, const uvc_frame_meta& meta) noexcept = 0;

protected:
    ~uvc_frame_listener() noexcept = default;
};

/// @brief Host driver for one UVC camera; register for class 0x0E, subclass 0x01.
/// @note Single host-stack context. Must outlive cancellation completions after unbinding.
class uvc_host final : public host::class_driver
{
public:
    /// @brief Stream negotiation phase.
    enum class phase : uint8_t
    {
        unbound,    ///< No camera bound.
        idle,       ///< Bound; no stream.
        probe_set,  ///< SET_CUR(VS_PROBE_CONTROL) in flight.
        probe_get,  ///< GET_CUR(VS_PROBE_CONTROL) in flight.
        commit_set, ///< SET_CUR(VS_COMMIT_CONTROL) in flight.
        select_alt, ///< SET_INTERFACE(vs, alt) in flight.
        streaming,  ///< Isochronous IN payloads flowing.
        stopping,   ///< SET_INTERFACE(vs, 0) in flight.
    };

    static constexpr size_t k_max_formats = 4U;         ///< Recorded format descriptors.
    static constexpr size_t k_max_frames = 16U;         ///< Recorded frame descriptors.
    static constexpr size_t k_max_alt_settings = 8U;    ///< Recorded streaming alternates.
    static constexpr size_t k_max_packet_bytes = 3072U; ///< 3 x 1024 (USB-2.0 Table 9-14).

    // ── construction ─────────────────────────────────────────

    /// @brief Bind to the host that dispatches this driver's completions.
    /// @param host Host stack; must outlive this driver.
    explicit uvc_host(host::host_stack_core& host) noexcept
        : m_host(host)
    {
    }

    uvc_host(const uvc_host&) = delete;
    uvc_host& operator=(const uvc_host&) = delete;
    uvc_host(uvc_host&&) = delete;
    uvc_host& operator=(uvc_host&&) = delete;

    // ── class callbacks ──────────────────────────────────────

    /// @brief Discover UVC version, VS interface, formats/frames, and isochronous alternates.
    /// @param binding VideoControl interface binding with its configuration descriptor.
    /// @return ok, busy when already bound, unsupported for a non-UVC 1.1/1.5 function, or
    ///         malformed / not_found for an inconsistent descriptor set.
    [[nodiscard]] core::error on_bound(const host::interface_binding& binding) noexcept override;

    /// @brief Cancel outstanding requests and forget the camera.
    /// @param binding Interface being removed.
    void on_unbound(const host::interface_binding& binding) noexcept override;

    /// @brief Advance negotiation or reassemble an isochronous payload.
    /// @param handle Completed request.
    /// @param status Controller completion status.
    /// @param actual_length Bytes transferred.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;

    // ── streaming ────────────────────────────────────────────

    /// @brief Negotiate and open a video stream (Probe, Commit, SET_INTERFACE, isochronous IN).
    /// @param format_index Requested bFormatIndex.
    /// @param frame_index Requested bFrameIndex.
    /// @param frame_interval Requested dwFrameInterval (100 ns units).
    /// @param frame_buffer Caller-owned reassembly buffer; must outlive the stream.
    /// @return ok when the first request is submitted, invalid_state when not idle,
    ///         invalid_argument for an empty buffer or zero interval, not_found for an unknown
    ///         format/frame, or the submission error.
    [[nodiscard]] core::error start_stream(uint8_t format_index, uint8_t frame_index,
                                           uint32_t frame_interval,
                                           std::span<uint8_t> frame_buffer) noexcept;

    /// @brief Cancel the isochronous IN transfer and select alternate setting zero.
    /// @return ok when the request is submitted, invalid_state when not streaming, or the
    ///         submission error.
    [[nodiscard]] core::error stop_stream() noexcept;

    /// @brief Release the delivered frame so the next one can be captured.
    void release_frame() noexcept
    {
        m_frame_ready = false;
    }

    /// @brief Install or clear (nullptr) the frame listener.
    /// @param listener Listener; must outlive the stream or be cleared first.
    void set_frame_listener(uvc_frame_listener* listener) noexcept
    {
        m_listener = listener;
    }

    // ── observers ────────────────────────────────────────────

    /// @brief Negotiation / streaming phase.
    [[nodiscard]] phase state() const noexcept
    {
        return m_phase;
    }

    /// @brief Whether isochronous payloads are flowing.
    [[nodiscard]] bool streaming() const noexcept
    {
        return m_phase == phase::streaming;
    }

    /// @brief Probe/Commit layout derived from bcdUVC.
    [[nodiscard]] uvc_version version() const noexcept
    {
        return m_version;
    }

    /// @brief bcdUVC from the VC header.
    [[nodiscard]] uint16_t bcd_uvc() const noexcept
    {
        return m_bcd_uvc;
    }

    /// @brief VideoControl bInterfaceNumber.
    [[nodiscard]] uint8_t vc_interface() const noexcept
    {
        return m_vc_interface;
    }

    /// @brief VideoStreaming bInterfaceNumber.
    [[nodiscard]] uint8_t vs_interface() const noexcept
    {
        return m_vs_interface;
    }

    /// @brief bEndpointAddress from the VS input header.
    [[nodiscard]] usb::endpoint_address vs_endpoint() const noexcept
    {
        return m_vs_endpoint;
    }

    /// @brief Discovered formats.
    [[nodiscard]] std::span<const uvc_format_info> formats() const noexcept
    {
        return {m_formats.data(), m_format_count};
    }

    /// @brief Discovered frames.
    [[nodiscard]] std::span<const uvc_frame_info> frames() const noexcept
    {
        return {m_frames.data(), m_frame_count};
    }

    /// @brief Discovered isochronous alternates.
    [[nodiscard]] std::span<const uvc_alt_setting> alt_settings() const noexcept
    {
        return {m_alts.data(), m_alt_count};
    }

    /// @brief Alternate selected by the last start_stream (0 when none).
    [[nodiscard]] uint8_t selected_alt() const noexcept
    {
        return m_selected_alt;
    }

    /// @brief Parameters returned by GET_CUR(VS_PROBE_CONTROL) and committed.
    [[nodiscard]] const probe_commit_controls& negotiated() const noexcept
    {
        return m_negotiated;
    }

    /// @brief Whether an unreleased frame sits in the buffer.
    [[nodiscard]] bool frame_ready() const noexcept
    {
        return m_frame_ready;
    }

    /// @brief Byte count of the last delivered frame.
    [[nodiscard]] uint32_t last_frame_size() const noexcept
    {
        return m_last.size;
    }

    /// @brief PTS of the last delivered frame.
    [[nodiscard]] uint32_t last_pts() const noexcept
    {
        return m_last.pts;
    }

    /// @brief Metadata of the last delivered frame.
    [[nodiscard]] const uvc_frame_meta& last_frame() const noexcept
    {
        return m_last;
    }

    /// @brief Frames delivered since construction.
    [[nodiscard]] uint32_t frames_received() const noexcept
    {
        return m_frames_received;
    }

    /// @brief Frames dropped because a payload carried ERR or was malformed.
    [[nodiscard]] uint32_t error_frames() const noexcept
    {
        return m_error_frames;
    }

    /// @brief Frames dropped because they exceeded the caller buffer.
    [[nodiscard]] uint32_t overflow_frames() const noexcept
    {
        return m_overflow_frames;
    }

    /// @brief Frames dropped because the previous frame was not yet released.
    [[nodiscard]] uint32_t busy_frames() const noexcept
    {
        return m_busy_frames;
    }

    /// @brief Last asynchronous failure, or ok.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_error;
    }

private:
    enum class drop_reason : uint8_t
    {
        none,
        error,
        overflow,
        busy,
    };

    [[nodiscard]] core::error parse_configuration(std::span<const uint8_t> bytes) noexcept;
    [[nodiscard]] core::error parse_vs_descriptor(std::span<const uint8_t> descriptor) noexcept;
    [[nodiscard]] core::error control(const usb::setup_packet& setup, phase next) noexcept;
    [[nodiscard]] core::error submit_probe_commit(uint8_t request, uint8_t selector,
                                                  phase next) noexcept;
    [[nodiscard]] core::error submit_iso() noexcept;
    void on_control_complete(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void on_iso_complete(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void process_payload(std::span<const uint8_t> packet) noexcept;
    void begin_frame(bool fid) noexcept;
    void end_frame(bool eof) noexcept;
    void fail(core::error error) noexcept;
    void reset_discovery() noexcept;

    host::host_stack_core& m_host;
    host::interface_binding m_binding{};
    uvc_frame_listener* m_listener{nullptr};
    phase m_phase{phase::unbound};
    core::error m_error{core::error::ok};

    // Discovery.
    uvc_version m_version{uvc_version::v1_5};
    uint16_t m_bcd_uvc{0U};
    uint8_t m_vc_interface{0U};
    uint8_t m_vs_interface{0U};
    usb::endpoint_address m_vs_endpoint{};
    std::array<uvc_format_info, k_max_formats> m_formats{};
    size_t m_format_count{0U};
    std::array<uvc_frame_info, k_max_frames> m_frames{};
    size_t m_frame_count{0U};
    std::array<uvc_alt_setting, k_max_alt_settings> m_alts{};
    size_t m_alt_count{0U};

    // Negotiation.
    probe_commit_controls m_negotiated{};
    usb::setup_packet m_setup{};
    std::array<uint8_t, probe_commit_controls::k_size> m_control_buffer{};
    pal::hcd_transfer_handle m_control_handle{};
    bool m_control_inflight{false};
    uint8_t m_selected_alt{0U};
    uvc_alt_setting m_alt{};

    // Reassembly.
    std::array<uint8_t, k_max_packet_bytes> m_packet{};
    pal::hcd_transfer_handle m_iso_handle{};
    bool m_iso_inflight{false};
    std::span<uint8_t> m_buffer{};
    uvc_frame_meta m_current{};
    uvc_frame_meta m_last{};
    drop_reason m_drop{drop_reason::none};
    bool m_in_frame{false};
    bool m_have_last_fid{false};
    bool m_last_fid{false};
    bool m_frame_ready{false};
    uint32_t m_frames_received{0U};
    uint32_t m_error_frames{0U};
    uint32_t m_overflow_frames{0U};
    uint32_t m_busy_frames{0U};
};

} // namespace iris::uvc
