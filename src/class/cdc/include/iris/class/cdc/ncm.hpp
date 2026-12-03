// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file ncm.hpp
/// @brief CDC NCM NTB16/NTB32 codecs, streaming NTB parser, control requests and data plane.
/// @note Spec: USB-CDC-NCM-1.0 (Errata 1) §§3.2–3.7, 6.2.1–6.2.7, 6.2.10–6.2.11, 7.1–7.2;
///       Tables 3-1..3-5, 6-1..6-4.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/class/cdc/ecm.hpp"
#include "iris/class/cdc/wire.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <type_traits>

namespace iris::cdc
{

// ── constants ────────────────────────────────────────────────

inline constexpr uint32_t k_nth16_signature = 0x484D434EU;      ///< "NCMH" (Table 3-1).
inline constexpr uint32_t k_nth32_signature = 0x686D636EU;      ///< "ncmh" (Table 3-2).
inline constexpr uint32_t k_ndp16_signature_ncm0 = 0x304D434EU; ///< "NCM0": no CRC-32.
inline constexpr uint32_t k_ndp16_signature_ncm1 = 0x314D434EU; ///< "NCM1": CRC-32 appended.
inline constexpr uint32_t k_ndp32_signature_ncm0 = 0x306D636EU; ///< "ncm0": no CRC-32.
inline constexpr uint32_t k_ndp32_signature_ncm1 = 0x316D636EU; ///< "ncm1": CRC-32 appended.
inline constexpr uint16_t k_nth16_header_length = 0x000CU;      ///< NTH16 wHeaderLength.
inline constexpr uint16_t k_nth32_header_length = 0x0010U;      ///< NTH32 wHeaderLength.

inline constexpr uint8_t k_request_get_ntb_parameters = 0x80U; ///< Table 6-2.
inline constexpr uint8_t k_request_get_ntb_format = 0x83U;     ///< Table 6-2.
inline constexpr uint8_t k_request_set_ntb_format = 0x84U;     ///< Table 6-2.
inline constexpr uint8_t k_request_get_ntb_input_size = 0x85U; ///< Table 6-2 (Required).
inline constexpr uint8_t k_request_set_ntb_input_size = 0x86U; ///< Table 6-2 (Required).
inline constexpr uint8_t k_request_get_crc_mode = 0x89U;       ///< Table 6-2.
inline constexpr uint8_t k_request_set_crc_mode = 0x8AU;       ///< Table 6-2.

inline constexpr uint16_t k_ntb_formats_16 = 0x0001U; ///< bmNtbFormatsSupported D0.
inline constexpr uint16_t k_ntb_formats_32 = 0x0002U; ///< bmNtbFormatsSupported D1.

inline constexpr uint8_t k_ncm_cap_crc_mode = 0x10U;    ///< bmNetworkCapabilities D4.
inline constexpr uint8_t k_ncm_cap_ntb_input_8 = 0x20U; ///< bmNetworkCapabilities D5.

inline constexpr uint32_t k_ntb_min_in_size = 2048U; ///< Smallest legal dwNtbInMaxSize (6.2.7).
inline constexpr size_t k_ncm_crc_size = 4U;         ///< Trailing CRC-32 in "NCM1" datagrams.

/// @brief NTB format selector (SetNtbFormat wValue, 6.2.5).
enum class ntb_format : uint8_t
{
    ntb16 = 0U, ///< 16-bit NTB (NTH16/NDP16).
    ntb32 = 1U, ///< 32-bit NTB (NTH32/NDP32).
};

// ── transfer headers ─────────────────────────────────────────

/// @brief 16-bit NCM Transfer Header (Table 3-1).
struct nth16
{
    static constexpr size_t k_size = 12U;            ///< Wire size.
    uint32_t dw_signature{k_nth16_signature};        ///< "NCMH".
    uint16_t w_header_length{k_nth16_header_length}; ///< Always 12.
    uint16_t w_sequence{0U};                         ///< NTB sequence number.
    uint16_t w_block_length{0U};                     ///< NTB length; 0 = short-packet terminated.
    uint16_t w_ndp_index{0U};                        ///< Offset of the first NDP16.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes NTB bytes.
    /// @return Header, invalid_length if truncated, malformed on bad signature, length, or a
    ///         wNdpIndex that is unaligned or points into the header.
    [[nodiscard]] static core::result<nth16> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief 32-bit NCM Transfer Header (Table 3-2).
struct nth32
{
    static constexpr size_t k_size = 16U;            ///< Wire size.
    uint32_t dw_signature{k_nth32_signature};        ///< "ncmh".
    uint16_t w_header_length{k_nth32_header_length}; ///< Always 16.
    uint16_t w_sequence{0U};                         ///< NTB sequence number.
    uint32_t dw_block_length{0U};                    ///< NTB length; 0 = short-packet terminated.
    uint32_t dw_ndp_index{0U};                       ///< Offset of the first NDP32.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes NTB bytes.
    /// @return Header, invalid_length if truncated, malformed on bad signature, length, or a
    ///         dwNdpIndex that is unaligned or points into the header.
    [[nodiscard]] static core::result<nth32> decode(std::span<const uint8_t> bytes) noexcept;
};

// ── datagram pointers ────────────────────────────────────────

/// @brief One NDP16 datagram pointer entry.
struct ndp16_datagram
{
    uint16_t index{0U};  ///< wDatagramIndex.
    uint16_t length{0U}; ///< wDatagramLength.
};

/// @brief One NDP32 datagram pointer entry.
struct ndp32_datagram
{
    uint32_t index{0U};  ///< dwDatagramIndex.
    uint32_t length{0U}; ///< dwDatagramLength.
};

/// @brief Whether a datagram pointer entry is Null (NCM10 Errata §3.7: index OR length zero).
/// @param index Datagram index field.
/// @param length Datagram length field.
/// @return true if the entry terminates the NDP.
[[nodiscard]] constexpr bool ndp_entry_is_null(const uint32_t index, const uint32_t length) noexcept
{
    return index == 0U || length == 0U;
}

/// @brief 16-bit NCM Datagram Pointer table with bounded entry storage (Table 3-3).
/// @tparam MaxDatagrams Maximum non-Null entries held.
template <size_t MaxDatagrams>
struct ndp16
{
    static_assert(MaxDatagrams >= 1U);
    static constexpr size_t k_header_size = 8U; ///< Signature, wLength, wNextNdpIndex.
    static constexpr size_t k_entry_size = 4U;  ///< Index + length.
    static constexpr size_t k_max_size = k_header_size + (MaxDatagrams + 1U) * k_entry_size;

    uint32_t dw_signature{k_ndp16_signature_ncm0};        ///< "NCM0" or "NCM1".
    uint16_t w_next_ndp_index{0U};                        ///< Next NDP16 in the chain, 0 = last.
    uint16_t count{0U};                                   ///< Valid entries in @ref datagrams.
    std::array<ndp16_datagram, MaxDatagrams> datagrams{}; ///< Non-Null entries.

    /// @brief wLength for the current entry count (entries plus Null terminator).
    /// @return Wire length in bytes.
    [[nodiscard]] uint16_t wire_length() const noexcept
    {
        return static_cast<uint16_t>(k_header_size + (count + 1U) * k_entry_size);
    }

    /// @brief Serialise into @p out, appending the Null terminator.
    /// @param out Destination; must hold @ref wire_length bytes.
    /// @return ok, invalid_length if @p out is too small or count exceeds MaxDatagrams.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse entries up to the first Null entry.
    /// @param bytes Bytes starting at the NDP16.
    /// @return Table, invalid_length if truncated, malformed on bad signature/length or a missing
    ///         Null terminator, overflow if more than MaxDatagrams entries precede it.
    [[nodiscard]] static core::result<ndp16> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief 32-bit NCM Datagram Pointer table with bounded entry storage (Table 3-4).
/// @tparam MaxDatagrams Maximum non-Null entries held.
template <size_t MaxDatagrams>
struct ndp32
{
    static_assert(MaxDatagrams >= 1U);
    static constexpr size_t k_header_size = 16U; ///< Signature, wLength, next index, reserved.
    static constexpr size_t k_entry_size = 8U;   ///< Index + length.
    static constexpr size_t k_max_size = k_header_size + (MaxDatagrams + 1U) * k_entry_size;

    uint32_t dw_signature{k_ndp32_signature_ncm0};        ///< "ncm0" or "ncm1".
    uint32_t dw_next_ndp_index{0U};                       ///< Next NDP32 in the chain, 0 = last.
    uint16_t count{0U};                                   ///< Valid entries in @ref datagrams.
    std::array<ndp32_datagram, MaxDatagrams> datagrams{}; ///< Non-Null entries.

    /// @brief wLength for the current entry count (entries plus Null terminator).
    /// @return Wire length in bytes.
    [[nodiscard]] uint16_t wire_length() const noexcept
    {
        return static_cast<uint16_t>(k_header_size + (count + 1U) * k_entry_size);
    }

    /// @brief Serialise into @p out, appending the Null terminator.
    /// @param out Destination; must hold @ref wire_length bytes.
    /// @return ok, invalid_length if @p out is too small or count exceeds MaxDatagrams.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse entries up to the first Null entry.
    /// @param bytes Bytes starting at the NDP32.
    /// @return Table, invalid_length if truncated, malformed on bad signature/length or a missing
    ///         Null terminator, overflow if more than MaxDatagrams entries precede it.
    [[nodiscard]] static core::result<ndp32> decode(std::span<const uint8_t> bytes) noexcept;
};

// ── ntb parameters ───────────────────────────────────────────

/// @brief NTB Parameter Structure returned by GET_NTB_PARAMETERS (Table 6-3).
struct ntb_parameters
{
    static constexpr size_t k_size = 0x1CU;              ///< Structure size (28 bytes).
    uint16_t w_length{k_size};                           ///< Always 0x1C.
    uint16_t bm_ntb_formats_supported{k_ntb_formats_16}; ///< D0 NTB16 (mandatory), D1 NTB32.
    uint32_t dw_ntb_in_max_size{2048U};                  ///< Largest IN NTB the function sends.
    uint16_t w_ndp_in_divisor{4U};                       ///< IN datagram payload alignment divisor.
    uint16_t w_ndp_in_payload_remainder{0U};             ///< IN payload remainder.
    uint16_t w_ndp_in_alignment{4U};                     ///< IN NDP alignment (power of 2, >= 4).
    uint16_t reserved14{0U};                             ///< Transmitted as zero.
    uint32_t dw_ntb_out_max_size{2048U};                 ///< Largest OUT NTB the host may send.
    uint16_t w_ndp_out_divisor{4U};           ///< OUT datagram payload alignment divisor.
    uint16_t w_ndp_out_payload_remainder{0U}; ///< OUT payload remainder.
    uint16_t w_ndp_out_alignment{4U};         ///< OUT NDP alignment (power of 2, >= 4).
    uint16_t w_ntb_out_max_datagrams{0U};     ///< OUT datagrams per NTB, 0 = no limit.

    /// @brief Serialise into @p out.
    /// @param out Destination; must hold @ref k_size bytes.
    /// @return ok, or invalid_length if @p out is too small.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse from @p bytes.
    /// @param bytes At least @ref k_size bytes.
    /// @return Structure, or invalid_length if truncated.
    [[nodiscard]] static core::result<ntb_parameters>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── ntb builder ──────────────────────────────────────────────

inline constexpr size_t k_max_ntb_build_datagrams = 16U; ///< Bound on frames per built NTB.

/// @brief Build an NTB16 holding @p frames, datagrams 4-byte aligned, single NDP16 at the end.
/// @param out Destination buffer.
/// @param sequence wSequence.
/// @param frames Ethernet frames (each >= 14 bytes, FCS excluded).
/// @param append_crc Append a CRC-32 to every datagram and use the "NCM1" signature.
/// @return NTB length, invalid_argument on 0 or more than @ref k_max_ntb_build_datagrams
///         frames, invalid_length on a short frame or if @p out (or 0xFFFF) is too small.
[[nodiscard]] core::result<size_t> build_ntb16(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const std::span<const uint8_t>> frames,
                                               bool append_crc = false) noexcept;

/// @brief Build an NTB16 holding a single frame (see the multi-frame overload).
/// @param out Destination buffer.
/// @param sequence wSequence.
/// @param frame Ethernet frame (>= 14 bytes, FCS excluded).
/// @return NTB length, or the error of the multi-frame overload.
[[nodiscard]] core::result<size_t> build_ntb16(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const uint8_t> frame) noexcept;

/// @brief Build a single-frame OUT NTB16 honoring negotiated payload and NDP alignment.
/// @param out Bounded output storage, also capped by dwNtbOutMaxSize.
/// @param sequence Transfer sequence.
/// @param frame Ethernet frame including its 14-byte MAC header.
/// @param parameters Device GET_NTB_PARAMETERS response.
/// @return Encoded size, invalid_argument for invalid alignment, or invalid_length on overflow.
[[nodiscard]] core::result<size_t> build_ntb16(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const uint8_t> frame,
                                               const ntb_parameters& parameters) noexcept;

/// @brief Build an NTB32 holding @p frames, datagrams 4-byte aligned, single NDP32 at the end.
/// @param out Destination buffer.
/// @param sequence wSequence.
/// @param frames Ethernet frames (each >= 14 bytes, FCS excluded).
/// @param append_crc Append a CRC-32 to every datagram and use the "ncm1" signature.
/// @return NTB length, or the errors of @ref build_ntb16.
[[nodiscard]] core::result<size_t> build_ntb32(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const std::span<const uint8_t>> frames,
                                               bool append_crc = false) noexcept;

/// @brief Build an NTB32 holding a single frame.
/// @param out Destination buffer.
/// @param sequence wSequence.
/// @param frame Ethernet frame (>= 14 bytes, FCS excluded).
/// @return NTB length, or the error of the multi-frame overload.
[[nodiscard]] core::result<size_t> build_ntb32(std::span<uint8_t> out, uint16_t sequence,
                                               std::span<const uint8_t> frame) noexcept;

// ── ntb parser ───────────────────────────────────────────────

inline constexpr size_t k_max_ndp_chain = 16U; ///< Default bound on NDPs walked per NTB.

/// @brief Receive-side policy for the streaming NTB parser.
struct ntb_parse_options
{
    bool crc_mode{false};             ///< Accept "NCM1"/"ncm1" NDPs; verify and strip the CRC-32.
    size_t max_datagrams{0U};         ///< Reject NTBs with more datagrams; 0 = no limit.
    size_t max_ndps{k_max_ndp_chain}; ///< Bound on the wNextNdpIndex chain length.
};

/// @brief Type-erased datagram consumer used by the parser core.
/// @note Returning anything but ok stops the walk and is propagated to the caller.
using ntb_datagram_sink = core::error (*)(void* context,
                                          std::span<const uint8_t> datagram) noexcept;

/// @brief Validate an NTB and hand every datagram, in order, to @p sink.
/// @param ntb Received NTB bytes.
/// @param format NTB16 or NTB32 layout.
/// @param options Receive policy.
/// @param sink Consumer invoked once per datagram (CRC stripped when present).
/// @param context Opaque pointer forwarded to @p sink.
/// @return Number of datagrams delivered (0 for an all-Null NTB), invalid_length if truncated,
///         malformed on any structural violation (bad signature, alignment, bounds, missing Null
///         terminator, overlap with NTH/NDP, NDP chain cycle or chain longer than
///         options.max_ndps), unsupported for a CRC NDP without crc_mode, crc_error on CRC
///         mismatch, overflow above options.max_datagrams, or the first error from @p sink.
/// @note Every NDP is fully validated before any of its datagrams is delivered.
[[nodiscard]] core::result<size_t> walk_ntb(std::span<const uint8_t> ntb, ntb_format format,
                                            const ntb_parse_options& options,
                                            ntb_datagram_sink sink, void* context) noexcept;

namespace detail
{

template <typename Callback>
[[nodiscard]] core::error invoke_ntb_callback(void* context,
                                              const std::span<const uint8_t> datagram) noexcept
{
    return (*static_cast<Callback*>(context))(datagram);
}

template <typename Callback>
[[nodiscard]] core::result<size_t>
for_each_ntb_datagram(const std::span<const uint8_t> ntb, const ntb_format format,
                      Callback& callback, const ntb_parse_options& options) noexcept
{
    using callable = std::remove_reference_t<Callback>;
    void* const context =
        const_cast<void*>(static_cast<const volatile void*>(std::addressof(callback)));
    return walk_ntb(ntb, format, options, &invoke_ntb_callback<callable>, context);
}

} // namespace detail

/// @brief Invoke @p callback for every datagram of an NTB16, following NDP chains.
/// @tparam Callback Callable as `core::error(std::span<const uint8_t>)`.
/// @param ntb Received NTB bytes.
/// @param callback Datagram consumer; a non-ok return stops the walk.
/// @param options Receive policy.
/// @return See @ref walk_ntb.
template <typename Callback>
[[nodiscard]] core::result<size_t>
for_each_ntb16_datagram(const std::span<const uint8_t> ntb, Callback&& callback,
                        const ntb_parse_options& options = {}) noexcept
{
    return detail::for_each_ntb_datagram(ntb, ntb_format::ntb16, callback, options);
}

/// @brief Invoke @p callback for every datagram of an NTB32, following NDP chains.
/// @tparam Callback Callable as `core::error(std::span<const uint8_t>)`.
/// @param ntb Received NTB bytes.
/// @param callback Datagram consumer; a non-ok return stops the walk.
/// @param options Receive policy.
/// @return See @ref walk_ntb.
template <typename Callback>
[[nodiscard]] core::result<size_t>
for_each_ntb32_datagram(const std::span<const uint8_t> ntb, Callback&& callback,
                        const ntb_parse_options& options = {}) noexcept
{
    return detail::for_each_ntb_datagram(ntb, ntb_format::ntb32, callback, options);
}

/// @brief Copy the first datagram of an NTB16 into @p frame_out.
/// @param ntb Received NTB bytes.
/// @param frame_out Destination for the datagram.
/// @param options Receive policy.
/// @return Datagram length, not_found if the NTB holds no datagram, no_buffer if @p frame_out
///         is too small, or any parser error (see @ref walk_ntb).
[[nodiscard]] core::result<size_t>
parse_ntb16_first_datagram(std::span<const uint8_t> ntb, std::span<uint8_t> frame_out,
                           const ntb_parse_options& options = {}) noexcept;

// ── device ───────────────────────────────────────────────────

/// @brief Static configuration of an NCM function.
struct ncm_config
{
    uint8_t comm_interface{0U};            ///< Communications interface (request wIndex).
    uint8_t data_interface{1U};            ///< Data interface (alt 0 idle, alt 1 bulk active).
    uint8_t bm_network_capabilities{0U};   ///< NCM Functional Descriptor bmNetworkCapabilities.
    uint32_t link_speed_bps{100'000'000U}; ///< Reported in CONNECTION_SPEED_CHANGE.
    ntb_parameters params{};               ///< GET_NTB_PARAMETERS response.
};

/// @brief NCM function: required control requests, NTB data plane and notifications.
class ncm_device final : public device::control_handler
{
public:
    /// @brief Largest notification produced by @ref pop_notification.
    static constexpr size_t k_max_notification_size =
        link_notification_queue::k_max_notification_size;

    /// @brief Create an NCM function.
    /// @param net Bridge the data interface forwards frames to and from.
    /// @param config Interfaces, capabilities and NTB parameters.
    explicit ncm_device(bridge::network_interface& net, const ncm_config& config = {}) noexcept;

    // ── requests ─────────────────────────────────────────────

    /// @brief Serve GET_NTB_PARAMETERS, GET/SET_NTB_FORMAT, GET/SET_NTB_INPUT_SIZE and
    ///        GET/SET_CRC_MODE on the communications interface.
    /// @param setup SETUP packet.
    /// @param data EP0 data buffer.
    /// @return Bytes produced for IN requests, 0 for OUT requests, unsupported for foreign or
    ///         undeclared requests, stall for invalid wValue/wLength/data or a parameter change
    ///         while the data interface is in alternate setting 1.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief SET_INTERFACE on one of this function's interfaces.
    /// @param interface_number bInterfaceNumber.
    /// @param alternate_setting 0 or 1 on the data interface, 0 on the communications interface.
    /// @return ok, invalid_argument for an undefined alternate setting, or the bridge's
    ///         link_up()/link_down() error (state unchanged on failure).
    /// @note Alt 0 resets the function (NCM10 §7.2); alt 1 queues CONNECTION_SPEED_CHANGE then
    ///       NETWORK_CONNECTION (§7.1).
    [[nodiscard]] core::error on_interface_changed(uint8_t interface_number,
                                                   uint8_t alternate_setting) noexcept override;

    // ── data plane ───────────────────────────────────────────

    /// @brief Parse one OUT NTB and forward every datagram to the bridge.
    /// @param ntb Bytes received on bulk OUT in the current NTB format.
    /// @return Frames forwarded, invalid_state if alt 1 is not active, invalid_length if the NTB
    ///         exceeds dwNtbOutMaxSize or a datagram is outside 14..max_frame_bytes, any parser
    ///         error, or the bridge send error.
    /// @note The NTB is validated completely before the first frame is forwarded.
    [[nodiscard]] core::result<size_t> feed_bulk_out(std::span<const uint8_t> ntb) noexcept;

    /// @brief Poll one frame from the bridge and wrap it in an IN NTB.
    /// @param out Bulk IN buffer; at most the negotiated NTB input size is used.
    /// @return NTB length, invalid_state if alt 1 is not active, no_buffer if @p out (or the
    ///         negotiated input size) cannot hold a maximum-size frame, or the bridge error
    ///         (would_block when no frame is pending).
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    // ── notifications ────────────────────────────────────────

    /// @brief Whether a notification is waiting for the interrupt IN endpoint.
    /// @return true if @ref pop_notification would produce bytes.
    [[nodiscard]] bool has_pending_notification() const noexcept
    {
        return m_notifications.has_pending();
    }

    /// @brief Dequeue the oldest notification.
    /// @param out Destination (8 or 16 bytes).
    /// @return Bytes written, would_block if none queued, invalid_length if @p out is too small.
    [[nodiscard]] core::result<size_t> pop_notification(std::span<uint8_t> out) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief NTB parameters reported to the host.
    /// @return Parameter structure.
    [[nodiscard]] const ntb_parameters& parameters() const noexcept
    {
        return m_config.params;
    }

    /// @brief Active NTB format.
    /// @return NTB16 or NTB32.
    [[nodiscard]] ntb_format format() const noexcept
    {
        return m_format;
    }

    /// @brief Negotiated maximum IN NTB size.
    /// @return dwNtbInMaxSize currently in effect.
    [[nodiscard]] uint32_t ntb_in_max_size() const noexcept
    {
        return m_ntb_in_max_size;
    }

    /// @brief Negotiated maximum datagrams per IN NTB.
    /// @return wNtbInMaxDatagrams currently in effect (0 = no limit).
    [[nodiscard]] uint16_t ntb_in_max_datagrams() const noexcept
    {
        return m_ntb_in_max_datagrams;
    }

    /// @brief Whether IN datagrams carry a CRC-32.
    /// @return CRC mode set by SET_CRC_MODE.
    [[nodiscard]] bool crc_mode() const noexcept
    {
        return m_crc_mode;
    }

    /// @brief Whether the data interface is in alternate setting 1.
    /// @return true while bulk endpoints are active.
    [[nodiscard]] bool data_alt_active() const noexcept
    {
        return m_data_alt_active;
    }

    /// @brief Bridge this function forwards to.
    /// @return Network interface reference.
    [[nodiscard]] bridge::network_interface& net() noexcept
    {
        return m_net;
    }

private:
    [[nodiscard]] core::result<size_t> handle_in(const usb::setup_packet& setup,
                                                 std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_out(const usb::setup_packet& setup,
                                                  std::span<const uint8_t> data) noexcept;
    [[nodiscard]] bool ntb32_supported() const noexcept;
    void reset_function() noexcept;

    bridge::network_interface& m_net;
    ncm_config m_config{};
    ntb_format m_format{ntb_format::ntb16};
    uint32_t m_ntb_in_max_size{0U};
    uint16_t m_ntb_in_max_datagrams{0U};
    uint16_t m_in_sequence{0U};
    bool m_crc_mode{false};
    bool m_data_alt_active{false};
    link_notification_queue m_notifications;
};

// ── template definitions ─────────────────────────────────────

template <size_t MaxDatagrams>
core::error ndp16<MaxDatagrams>::encode(const std::span<uint8_t> out) const noexcept
{
    if (count > MaxDatagrams)
    {
        return core::error::invalid_length;
    }
    const uint16_t length = wire_length();
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le32(0U, dw_signature);
    w.le16(4U, length);
    w.le16(6U, w_next_ndp_index);
    for (size_t i = 0U; i < count; ++i)
    {
        const size_t off = k_header_size + i * k_entry_size;
        w.le16(off, datagrams[i].index);
        w.le16(off + 2U, datagrams[i].length);
    }
    const size_t term = k_header_size + static_cast<size_t>(count) * k_entry_size;
    w.le16(term, 0U);
    w.le16(term + 2U, 0U);
    return w.status();
}

template <size_t MaxDatagrams>
core::result<ndp16<MaxDatagrams>>
ndp16<MaxDatagrams>::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_header_size + 2U * k_entry_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    const uint32_t signature = r.le32(0U);
    const uint16_t length = r.le16(4U);
    const uint16_t next = r.le16(6U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (signature != k_ndp16_signature_ncm0 && signature != k_ndp16_signature_ncm1)
    {
        return core::error::malformed;
    }
    if (length < 16U || (length % 4U) != 0U)
    {
        return core::error::malformed;
    }
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    ndp16 out{};
    out.dw_signature = signature;
    out.w_next_ndp_index = next;
    const size_t entry_count = (static_cast<size_t>(length) - k_header_size) / k_entry_size;
    for (size_t i = 0U; i < entry_count; ++i)
    {
        const size_t off = k_header_size + i * k_entry_size;
        const uint16_t index = r.le16(off);
        const uint16_t dlen = r.le16(off + 2U);
        if (r.status() != core::error::ok)
        {
            return r.status();
        }
        if (ndp_entry_is_null(index, dlen))
        {
            return out;
        }
        if (out.count >= MaxDatagrams)
        {
            return core::error::overflow;
        }
        out.datagrams[out.count].index = index;
        out.datagrams[out.count].length = dlen;
        ++out.count;
    }
    // NCM10 §3.7: every NDP ends with a Null entry.
    return core::error::malformed;
}

template <size_t MaxDatagrams>
core::error ndp32<MaxDatagrams>::encode(const std::span<uint8_t> out) const noexcept
{
    if (count > MaxDatagrams)
    {
        return core::error::invalid_length;
    }
    const uint16_t length = wire_length();
    if (out.size() < length)
    {
        return core::error::invalid_length;
    }
    wire_writer w{out};
    w.le32(0U, dw_signature);
    w.le16(4U, length);
    w.le16(6U, 0U);
    w.le32(8U, dw_next_ndp_index);
    w.le32(12U, 0U);
    for (size_t i = 0U; i < count; ++i)
    {
        const size_t off = k_header_size + i * k_entry_size;
        w.le32(off, datagrams[i].index);
        w.le32(off + 4U, datagrams[i].length);
    }
    const size_t term = k_header_size + static_cast<size_t>(count) * k_entry_size;
    w.le32(term, 0U);
    w.le32(term + 4U, 0U);
    return w.status();
}

template <size_t MaxDatagrams>
core::result<ndp32<MaxDatagrams>>
ndp32<MaxDatagrams>::decode(const std::span<const uint8_t> bytes) noexcept
{
    if (bytes.size() < k_header_size + 2U * k_entry_size)
    {
        return core::error::invalid_length;
    }
    wire_reader r{bytes};
    const uint32_t signature = r.le32(0U);
    const uint16_t length = r.le16(4U);
    const uint32_t next = r.le32(8U);
    if (r.status() != core::error::ok)
    {
        return r.status();
    }
    if (signature != k_ndp32_signature_ncm0 && signature != k_ndp32_signature_ncm1)
    {
        return core::error::malformed;
    }
    if (length < 32U || (length % 8U) != 0U)
    {
        return core::error::malformed;
    }
    if (bytes.size() < length)
    {
        return core::error::invalid_length;
    }
    ndp32 out{};
    out.dw_signature = signature;
    out.dw_next_ndp_index = next;
    const size_t entry_count = (static_cast<size_t>(length) - k_header_size) / k_entry_size;
    for (size_t i = 0U; i < entry_count; ++i)
    {
        const size_t off = k_header_size + i * k_entry_size;
        const uint32_t index = r.le32(off);
        const uint32_t dlen = r.le32(off + 4U);
        if (r.status() != core::error::ok)
        {
            return r.status();
        }
        if (ndp_entry_is_null(index, dlen))
        {
            return out;
        }
        if (out.count >= MaxDatagrams)
        {
            return core::error::overflow;
        }
        out.datagrams[out.count].index = index;
        out.datagrams[out.count].length = dlen;
        ++out.count;
    }
    return core::error::malformed;
}

} // namespace iris::cdc
