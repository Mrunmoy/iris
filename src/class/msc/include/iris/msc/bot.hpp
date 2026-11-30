// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bot.hpp
/// @brief USB Mass Storage Bulk-Only Transport (BOT) CBW/CSW and device state machine.
/// @note Spec: USB-MSC-BOT-1.0 (`usbmassbulk_10.pdf`) §3.1–§3.2, §5.1–§5.3, §6.2–§6.7.

#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/msc/scsi_block.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc
{

// ── BOT constants (USB-MSC-BOT-1.0) ──────────────────────────

/// @brief dCBWSignature: little-endian 0x43425355 ("USBC") — §5.1.
inline constexpr uint32_t k_cbw_signature = 0x43425355U;

/// @brief dCSWSignature: little-endian 0x53425355 ("USBS") — §5.2.
inline constexpr uint32_t k_csw_signature = 0x53425355U;

/// @brief CBW wire size in bytes (§5.1: exactly 31 / 1Fh).
inline constexpr size_t k_cbw_size = 31U;

/// @brief CSW wire size in bytes (§5.2: exactly 13 / 0Dh).
inline constexpr size_t k_csw_size = 13U;

/// @brief Bulk-Only Mass Storage Reset bRequest (§3.1: FFh).
inline constexpr uint8_t k_bot_request_reset = 0xFFU;

/// @brief Get Max LUN bRequest (§3.2: FEh).
inline constexpr uint8_t k_bot_request_get_max_lun = 0xFEU;

/// @brief bmRequestType for Bulk-Only Reset: Class, Interface, host-to-device (0x21) — §3.1.
inline constexpr uint8_t k_bot_bm_request_reset = 0x21U;

/// @brief bmRequestType for Get Max LUN: Class, Interface, device-to-host (0xA1) — §3.2.
inline constexpr uint8_t k_bot_bm_request_get_max_lun = 0xA1U;

/// @brief Maximum LUN index (§3.2: 0..15).
inline constexpr uint8_t k_bot_max_lun_limit = 15U;

/// @brief Internal buffer for small Di command responses (INQUIRY, MODE SENSE, etc.).
inline constexpr size_t k_bot_data_capacity = 512U;

/// @brief bCSWStatus values (Table 5.3).
enum class csw_status : uint8_t
{
    passed = 0x00U,      ///< Command Passed.
    failed = 0x01U,      ///< Command Failed.
    phase_error = 0x02U, ///< Phase Error (Reset Recovery required).
};

/// @brief BOT transport phase visible to the bulk path.
enum class bot_phase : uint8_t
{
    idle,        ///< Ready for the next CBW.
    data_out,    ///< Expecting host Data-Out.
    data_in,     ///< Providing device Data-In.
    csw,         ///< CSW ready to pull on Bulk-In.
    needs_reset, ///< Invalid CBW; stalled until Bulk-Only Reset (§6.6.1).
};

/// @brief Decoded Command Block Wrapper (Table 5.1).
struct cbw
{
    uint32_t d_cbw_signature{0U};                ///< Must be @ref k_cbw_signature.
    uint32_t d_cbw_tag{0U};                      ///< Echoed in CSW.
    uint32_t d_cbw_data_transfer_length{0U};     ///< Host expected data length.
    uint8_t bm_cbw_flags{0U};                    ///< Bit 7 = direction (1 = Data-In).
    uint8_t b_cbw_lun{0U};                       ///< Logical unit (low 4 bits).
    uint8_t b_cbw_cb_length{0U};                 ///< Significant CBWCB bytes (1..16).
    std::array<uint8_t, k_scsi_cdb_max> cbwcb{}; ///< Command block.

    /// @brief Encode this CBW into 31 wire bytes (little-endian multi-byte fields).
    /// @param out Destination; at least @ref k_cbw_size bytes.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode wire bytes into a CBW (does not enforce signature validity).
    /// @param wire Source; must be at least @ref k_cbw_size bytes.
    [[nodiscard]] static core::result<cbw> decode(std::span<const uint8_t> wire) noexcept;

    /// @brief true when bit 7 of bmCBWFlags requests Data-In (§5.1).
    [[nodiscard]] constexpr bool host_data_in() const noexcept
    {
        return (bm_cbw_flags & 0x80U) != 0U;
    }
};

/// @brief Decoded Command Status Wrapper (Table 5.2).
struct csw
{
    uint32_t d_csw_signature{k_csw_signature}; ///< Must be @ref k_csw_signature.
    uint32_t d_csw_tag{0U};                    ///< Copy of dCBWTag.
    uint32_t d_csw_data_residue{0U};           ///< Unprocessed / non-relevant bytes.
    csw_status b_csw_status{csw_status::passed};

    /// @brief Encode this CSW into 13 wire bytes.
    /// @param out Destination; at least @ref k_csw_size bytes.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Decode wire bytes into a CSW.
    /// @param wire Source; must be at least @ref k_csw_size bytes.
    [[nodiscard]] static core::result<csw> decode(std::span<const uint8_t> wire) noexcept;
};

/// @brief Halt / clear hooks for the BOT bulk endpoints (no `std::function`).
/// @note Prefer wiring to `device_stack_core::halt_endpoint` / `clear_endpoint_halt`.
class bot_endpoint_control
{
public:
    /// @brief STALL the Bulk-IN pipe.
    [[nodiscard]] virtual core::error halt_in() noexcept = 0;

    /// @brief STALL the Bulk-OUT pipe.
    [[nodiscard]] virtual core::error halt_out() noexcept = 0;

    /// @brief Clear Halt on Bulk-IN (data toggle reset).
    [[nodiscard]] virtual core::error clear_halt_in() noexcept = 0;

    /// @brief Clear Halt on Bulk-OUT (data toggle reset).
    [[nodiscard]] virtual core::error clear_halt_out() noexcept = 0;

protected:
    ~bot_endpoint_control() noexcept = default;
};

/// @brief Bulk-Only Transport device: class requests + CBW/data/CSW state machine.
class bot_device final : public device::control_handler
{
public:
    // ── construction ─────────────────────────────────────────

    /// @brief Construct a BOT device bound to SCSI and endpoint control.
    /// @param scsi SCSI block device; must outlive this object.
    /// @param endpoints Halt/clear hooks; must outlive this object.
    /// @param max_lun Highest LUN index (0..15). Get Max LUN returns this value.
    /// @param interface_number bInterfaceNumber for class request wIndex checks.
    bot_device(scsi_block_device& scsi, bot_endpoint_control& endpoints, uint8_t max_lun = 0U,
               uint8_t interface_number = 0U) noexcept;

    bot_device(const bot_device&) = delete;
    bot_device& operator=(const bot_device&) = delete;
    bot_device(bot_device&&) = delete;
    bot_device& operator=(bot_device&&) = delete;

    // ── control_handler ──────────────────────────────────────

    /// @brief Handle Bulk-Only Reset and Get Max LUN (§3.1–§3.2).
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    /// @brief CLEAR_FEATURE(ENDPOINT_HALT) on a owned bulk endpoint (Reset Recovery step).
    void on_endpoint_halt_cleared(usb::endpoint_address address) noexcept override;

    // ── bulk path ────────────────────────────────────────────

    /// @brief Feed Bulk-OUT bytes (CBW or Data-Out).
    /// @param data Received OUT payload (may be a short packet).
    /// @return @ref core::error::ok, or a halt / state error.
    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> data) noexcept;

    /// @brief Pull Bulk-IN bytes (Data-In or CSW).
    /// @param out Destination buffer; may be smaller than the remaining transfer.
    /// @return Number of bytes written, or an error.
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current BOT phase.
    [[nodiscard]] bot_phase phase() const noexcept
    {
        return m_phase;
    }

    /// @brief Configured maximum LUN index.
    [[nodiscard]] uint8_t max_lun() const noexcept
    {
        return m_max_lun;
    }

    /// @brief true while waiting for Reset Recovery after an invalid CBW.
    [[nodiscard]] bool needs_reset() const noexcept
    {
        return m_phase == bot_phase::needs_reset;
    }

private:
    [[nodiscard]] core::error enter_needs_reset() noexcept;
    [[nodiscard]] core::error accept_cbw(std::span<const uint8_t> data) noexcept;
    [[nodiscard]] bool cbw_meaningful(const cbw& wrapper) const noexcept;
    [[nodiscard]] core::error apply_matrix(const cbw& wrapper,
                                           const scsi_command_result& scsi) noexcept;
    void prepare_csw(csw_status status, uint32_t residue) noexcept;
    [[nodiscard]] core::result<size_t> pull_data_in(std::span<uint8_t> out) noexcept;
    [[nodiscard]] core::result<size_t> pull_csw(std::span<uint8_t> out) noexcept;
    [[nodiscard]] core::error feed_data_out(std::span<const uint8_t> data) noexcept;

    scsi_block_device& m_scsi;
    bot_endpoint_control& m_endpoints;
    bot_phase m_phase{bot_phase::idle};
    uint8_t m_max_lun{0U};
    uint8_t m_interface_number{0U};
    cbw m_cbw{};
    csw m_csw{};
    scsi_command_result m_scsi_result{};
    std::array<uint8_t, k_bot_data_capacity> m_data{};
    std::array<uint8_t, k_csw_size> m_csw_wire{};
    uint32_t m_data_length{0U};
    uint32_t m_data_offset{0U};
    uint32_t m_host_length{0U};
    uint32_t m_processed{0U};
    uint32_t m_csw_offset{0U};
    bool m_stream_read{false};
    bool m_stall_after_data{false};
};

} // namespace iris::msc
