// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file dfu.hpp
/// @brief DFU functional descriptor, 11-state FSM, and class requests (USB-DFU-001/002).
/// @note Spec: USB-DFU-1.1 §§3–6, Appendix A.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::dfu
{

// ── interface and descriptor constants ──────────────────────

inline constexpr uint8_t k_interface_class = 0xFEU;    ///< Application Specific (§4.1.1).
inline constexpr uint8_t k_interface_subclass = 0x01U; ///< Device Firmware Upgrade (§4.1.1).
inline constexpr uint8_t k_protocol_runtime = 0x01U;   ///< Runtime protocol (§4.1.1).
inline constexpr uint8_t k_protocol_dfu_mode = 0x02U;  ///< DFU mode protocol (§4.2.1).

inline constexpr uint8_t k_descriptor_type_functional = 0x21U; ///< DFU FUNCTIONAL (Table 4.2).

inline constexpr uint8_t k_attr_can_dnload = 0x01U;             ///< bitCanDnload.
inline constexpr uint8_t k_attr_can_upload = 0x02U;             ///< bitCanUpload.
inline constexpr uint8_t k_attr_manifestation_tolerant = 0x04U; ///< bitManifestationTolerant.
inline constexpr uint8_t k_attr_will_detach = 0x08U;            ///< bitWillDetach.
inline constexpr uint8_t k_attr_reserved_mask = 0xF0U;          ///< bmAttributes bits 7..4.

// ── class requests (Table 3.2) ───────────────────────────────

inline constexpr uint8_t k_request_detach = 0x00U;     ///< DFU_DETACH.
inline constexpr uint8_t k_request_dnload = 0x01U;     ///< DFU_DNLOAD.
inline constexpr uint8_t k_request_upload = 0x02U;     ///< DFU_UPLOAD.
inline constexpr uint8_t k_request_get_status = 0x03U; ///< DFU_GETSTATUS.
inline constexpr uint8_t k_request_clr_status = 0x04U; ///< DFU_CLRSTATUS.
inline constexpr uint8_t k_request_get_state = 0x05U;  ///< DFU_GETSTATE.
inline constexpr uint8_t k_request_abort = 0x06U;      ///< DFU_ABORT.

inline constexpr uint16_t k_bcd_dfu_version = 0x0110U; ///< DFU 1.1 BCD.

/// @brief Largest value representable in the 24-bit bwPollTimeout field (§6.1.2).
inline constexpr uint32_t k_max_poll_timeout_ms = 0x00FFFFFFU;

// ── states and status codes ──────────────────────────────────

/// @brief DFU interface states (§6.1.2, Appendix A).
enum class dfu_state : uint8_t
{
    app_idle = 0U,
    app_detach = 1U,
    dfu_idle = 2U,
    dfu_dnload_sync = 3U,
    dfu_dnbusy = 4U,
    dfu_dnload_idle = 5U,
    dfu_manifest_sync = 6U,
    dfu_manifest = 7U,
    dfu_manifest_wait_reset = 8U,
    dfu_upload_idle = 9U,
    dfu_error = 10U,
};

/// @brief DFU status codes (§6.1.2).
enum class dfu_status : uint8_t
{
    ok = 0x00U,
    err_target = 0x01U,
    err_file = 0x02U,
    err_write = 0x03U,
    err_erase = 0x04U,
    err_check_erased = 0x05U,
    err_prog = 0x06U,
    err_verify = 0x07U,
    err_address = 0x08U,
    err_notdone = 0x09U,
    err_firmware = 0x0AU,
    err_vendor = 0x0BU,
    err_usbr = 0x0CU,
    err_por = 0x0DU,
    err_unknown = 0x0EU,
    err_stalledpkt = 0x0FU,
};

// ── wire codecs ──────────────────────────────────────────────

/// @brief 9-byte DFU Functional Descriptor (Table 4.2).
struct functional_descriptor
{
    static constexpr size_t k_size = 9U;
    uint8_t bm_attributes{k_attr_can_dnload | k_attr_can_upload | k_attr_manifestation_tolerant};
    uint16_t w_detach_timeout{1000U};
    uint16_t w_transfer_size{64U};
    uint16_t bcd_dfu_version{k_bcd_dfu_version};

    /// @brief Serialize the descriptor.
    /// @param out Destination of at least @ref k_size bytes.
    /// @return @ref core::error::invalid_length if @p out is short,
    ///         @ref core::error::invalid_argument if reserved bmAttributes bits 7..4 are set or
    ///         bcdDFUVersion is zero, otherwise @ref core::error::ok.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse and validate a functional descriptor.
    /// @param bytes Raw descriptor bytes.
    /// @return Decoded descriptor, @ref core::error::invalid_length if truncated, or
    ///         @ref core::error::malformed on wrong bLength/bDescriptorType, reserved
    ///         bmAttributes bits 7..4 set, or zero bcdDFUVersion.
    [[nodiscard]] static core::result<functional_descriptor>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief 6-byte DFU_GETSTATUS payload (§6.1.2).
struct status_response
{
    static constexpr size_t k_size = 6U;
    uint8_t b_status{static_cast<uint8_t>(dfu_status::ok)};
    uint32_t bw_poll_timeout{0U}; ///< 24-bit milliseconds.
    uint8_t b_state{static_cast<uint8_t>(dfu_state::app_idle)};
    uint8_t i_string{0U};

    /// @brief Serialize the status response (bwPollTimeout truncated to 24 bits).
    /// @param out Destination of at least @ref k_size bytes.
    /// @return @ref core::error::ok or @ref core::error::invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse a status response.
    /// @param bytes Raw response bytes.
    /// @return Decoded response or @ref core::error::invalid_length.
    [[nodiscard]] static core::result<status_response>
    decode(std::span<const uint8_t> bytes) noexcept;
};

// ── firmware storage ─────────────────────────────────────────

/// @brief Firmware image sink/source for DNLOAD/UPLOAD and manifestation.
class firmware_store
{
public:
    /// @brief Program one downloaded block.
    /// @param block_num wValue block sequence number.
    /// @param data Block payload (non-empty).
    /// @return @ref core::error::ok when programmed synchronously; @ref core::error::busy when
    ///         accepted but still programming (device enters dfuDNBUSY until
    ///         @ref dfu_device::complete_block); any other error reports errWRITE.
    [[nodiscard]] virtual core::error write_block(uint16_t block_num,
                                                  std::span<const uint8_t> data) noexcept = 0;

    /// @brief Read one block of the current image for UPLOAD.
    /// @param block_num wValue block sequence number.
    /// @param out Destination buffer.
    /// @return Bytes produced (fewer than @p out size marks end of image), or an error.
    [[nodiscard]] virtual core::result<size_t> read_block(uint16_t block_num,
                                                          std::span<uint8_t> out) noexcept = 0;

    /// @brief Size of the stored image in bytes.
    /// @return Image length.
    [[nodiscard]] virtual size_t image_size() const noexcept = 0;

    /// @brief Start manifestation after the final zero-length DNLOAD.
    /// @return @ref core::error::ok when complete; @ref core::error::busy when in progress
    ///         (finish with @ref dfu_device::complete_manifestation); any other error
    ///         reports errPROG.
    [[nodiscard]] virtual core::error manifest() noexcept
    {
        return core::error::ok;
    }

    /// @brief Verify the manifested image before it is marked valid.
    /// @return @ref core::error::ok when the image is valid; any error reports errVERIFY.
    [[nodiscard]] virtual core::error verify() noexcept
    {
        return core::error::ok;
    }

protected:
    ~firmware_store() noexcept = default;
};

// ── device ───────────────────────────────────────────────────

/// @brief DFU class driver implementing the normative 11-state FSM (Appendix A).
/// @note Not reentrant. @ref handle_request, @ref tick, and the completion hooks must be
///       called from the same execution context.
class dfu_device final : public device::control_handler
{
public:
    /// @brief Upper bound on wTransferSize this driver accepts; larger values are clamped.
    static constexpr size_t k_max_transfer = 256U;

    /// @brief Construct in Runtime (appIDLE) or DFU Mode (dfuIDLE).
    /// @param interface_number Interface index in wIndex.
    /// @param desc Functional descriptor; wTransferSize is clamped to @ref k_max_transfer.
    /// @param start_in_dfu_mode When true, begin in dfuIDLE (post re-enumeration).
    /// @param store Firmware image; DNLOAD/UPLOAD STALL with errTARGET when null.
    explicit dfu_device(uint8_t interface_number, const functional_descriptor& desc,
                        bool start_in_dfu_mode = false, firmware_store* store = nullptr) noexcept;

    // ── control requests ─────────────────────────────────────

    /// @brief Serve one DFU class request.
    /// @param setup Decoded SETUP packet.
    /// @param data EP0 data-stage buffer.
    /// @return Bytes written for IN requests, 0 for OUT requests, or an error (STALL).
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    // ── observers ────────────────────────────────────────────

    /// @brief Current FSM state.
    /// @return bState as reported by DFU_GETSTATE.
    [[nodiscard]] dfu_state state() const noexcept
    {
        return m_state;
    }

    /// @brief Current status code.
    /// @return bStatus as reported by DFU_GETSTATUS.
    [[nodiscard]] dfu_status status() const noexcept
    {
        return m_status;
    }

    /// @brief Effective functional descriptor (after wTransferSize clamping).
    /// @return Reference valid for the object lifetime.
    [[nodiscard]] const functional_descriptor& descriptor() const noexcept
    {
        return m_desc;
    }

    /// @brief Whether a USB reset will now enter DFU mode.
    /// @return True in appDETACH while the detach window is open.
    [[nodiscard]] bool wants_usb_reset_to_dfu() const noexcept
    {
        return m_awaiting_reset_to_dfu;
    }

    /// @brief Whether the device must generate its own detach-attach (bitWillDetach).
    /// @return True after DFU_DETACH when bitWillDetach is set, until reset or abort.
    [[nodiscard]] bool will_self_detach() const noexcept
    {
        return m_will_self_detach;
    }

    /// @brief Whether the application firmware is valid (decides reset target, Appendix A).
    /// @return False from the first DNLOAD block until manifestation and verification succeed.
    [[nodiscard]] bool firmware_valid() const noexcept
    {
        return m_firmware_valid;
    }

    /// @brief Currently configured busy poll interval.
    /// @return bwPollTimeout reported on entry to dfuDNBUSY / dfuMANIFEST.
    [[nodiscard]] uint32_t poll_timeout_ms() const noexcept
    {
        return m_poll_timeout_ms;
    }

    // ── configuration ────────────────────────────────────────

    /// @brief Override the application-firmware validity flag (e.g. after a boot-time check).
    /// @param valid New validity.
    void set_firmware_valid(bool valid) noexcept
    {
        m_firmware_valid = valid;
    }

    /// @brief Set the bwPollTimeout reported while a block or manifestation is busy.
    /// @param poll_ms Milliseconds; clamped to @ref k_max_poll_timeout_ms. Zero reports 1 ms.
    void set_poll_timeout_ms(uint32_t poll_ms) noexcept;

    /// @brief Declare whether a zero-length DNLOAD is accepted as end-of-image.
    /// @param complete False makes the final DNLOAD fail with errNOTDONE.
    void set_download_complete(bool complete) noexcept
    {
        m_download_agrees_complete = complete;
    }

    // ── events ───────────────────────────────────────────────

    /// @brief USB reset (Appendix A): appDETACH → dfuIDLE; DFU mode → appIDLE if firmware is
    ///        valid, otherwise dfuERROR with errFIRMWARE.
    void on_usb_reset() noexcept;

    /// @brief Advance detach / poll timers.
    /// @param now_ms Monotonic milliseconds; wrap-around is handled.
    void tick(uint32_t now_ms) noexcept;

    /// @brief Mark the block just received in dfuDNLOAD-SYNC as still programming.
    /// @param poll_ms bwPollTimeout to report (see @ref set_poll_timeout_ms).
    /// @return @ref core::error::ok, or @ref core::error::invalid_state outside dfuDNLOAD-SYNC.
    [[nodiscard]] core::error begin_block_busy(uint32_t poll_ms) noexcept;

    /// @brief Programming of the current block finished; the next DFU_GETSTATUS after the poll
    ///        timeout reports dfuDNLOAD-IDLE.
    void complete_block() noexcept;

    /// @brief Programming of the current block failed.
    /// @param st Error status to report (for example @ref dfu_status::err_prog).
    void fail_block(dfu_status st) noexcept;

    /// @brief Manifestation finished; runs @ref firmware_store::verify and marks the firmware
    ///        valid on success, otherwise enters dfuERROR with errVERIFY.
    void complete_manifestation() noexcept;

    /// @brief Manifestation failed.
    /// @param st Error status to report (for example @ref dfu_status::err_prog).
    void fail_manifestation(dfu_status st) noexcept;

private:
    [[nodiscard]] bool interface_matches(const usb::setup_packet& setup) const noexcept;
    [[nodiscard]] bool can_dnload() const noexcept;
    [[nodiscard]] bool can_upload() const noexcept;
    [[nodiscard]] bool manifestation_tolerant() const noexcept;
    [[nodiscard]] bool will_detach_attr() const noexcept;
    [[nodiscard]] bool deadline_reached(uint32_t deadline_ms) const noexcept;
    [[nodiscard]] uint32_t busy_poll_ms() const noexcept;

    void enter_error(dfu_status st) noexcept;
    [[nodiscard]] core::result<size_t> stall_error(dfu_status st) noexcept;
    void start_manifestation() noexcept;
    void finish_manifestation() noexcept;

    [[nodiscard]] core::result<size_t> handle_detach(const usb::setup_packet& setup) noexcept;
    [[nodiscard]] core::result<size_t> handle_dnload(const usb::setup_packet& setup,
                                                     std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> write_block(uint16_t block,
                                                   std::span<const uint8_t> payload) noexcept;
    [[nodiscard]] core::result<size_t> handle_upload(const usb::setup_packet& setup,
                                                     std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_get_status(std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_clr_status() noexcept;
    [[nodiscard]] core::result<size_t> handle_get_state(std::span<uint8_t> data) noexcept;
    [[nodiscard]] core::result<size_t> handle_abort() noexcept;

    uint8_t m_interface{0U};
    functional_descriptor m_desc{};
    firmware_store* m_store{nullptr};
    dfu_state m_state{dfu_state::app_idle};
    dfu_status m_status{dfu_status::ok};
    uint32_t m_poll_timeout_ms{0U};
    uint32_t m_busy_deadline_ms{0U};
    uint32_t m_detach_deadline_ms{0U};
    uint32_t m_now_ms{0U};
    bool m_block_busy{false};
    bool m_manifest_busy{false};
    bool m_manifest_started{false};
    bool m_awaiting_reset_to_dfu{false};
    bool m_will_self_detach{false};
    bool m_download_agrees_complete{true};
    bool m_firmware_valid{true};
};

} // namespace iris::dfu
