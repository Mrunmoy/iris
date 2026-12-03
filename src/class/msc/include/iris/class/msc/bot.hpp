// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file bot.hpp
/// @brief USB Mass Storage Bulk-Only Transport (BOT) 1.0.
/// @note Spec: USB-MSC-BOT-1.0 (`usbmassbulk_10.pdf`) §§3, 5–6.

#pragma once

#include "iris/class/msc/scsi_block.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/device/control_handler.hpp"
#include "iris/pal/device_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc
{

// ── wire constants ───────────────────────────────────────────

inline constexpr uint32_t k_cbw_signature = 0x43425355U;    ///< "USBC" LE (Table 5.1).
inline constexpr uint32_t k_csw_signature = 0x53425355U;    ///< "USBS" LE (Table 5.2).
inline constexpr size_t k_cbw_size = 31U;                   ///< CBW length (§6.2.1).
inline constexpr size_t k_csw_size = 13U;                   ///< CSW length (§6.3.1).
inline constexpr uint8_t k_bot_request_reset = 0xFFU;       ///< Bulk-Only Mass Storage Reset.
inline constexpr uint8_t k_bot_request_get_max_lun = 0xFEU; ///< Get Max LUN.
inline constexpr uint8_t k_bot_bm_request_type_out = 0x21U; ///< Class | Interface | H2D.
inline constexpr uint8_t k_bot_bm_request_type_in = 0xA1U;  ///< Class | Interface | D2H.
inline constexpr uint8_t k_bot_max_luns = 16U;              ///< LUN 0..15 (§3.2).
inline constexpr size_t k_bot_staging_bytes = 512U;         ///< Bulk-OUT staging buffer.

/// @brief bCSWStatus values (Table 5.3).
enum class csw_status : uint8_t
{
    passed = 0x00U,      ///< Command Passed ("good status").
    failed = 0x01U,      ///< Command Failed.
    phase_error = 0x02U, ///< Phase Error.
};

// ── codecs ───────────────────────────────────────────────────

/// @brief Command Block Wrapper (Table 5.1).
struct cbw
{
    uint32_t d_cbw_signature{0U};            ///< Must equal @ref k_cbw_signature.
    uint32_t d_cbw_tag{0U};                  ///< Echoed in dCSWTag.
    uint32_t d_cbw_data_transfer_length{0U}; ///< Host expectation in bytes.
    uint8_t bm_cbw_flags{0U};                ///< Bit 7: direction (1 = Data-In).
    uint8_t b_cbw_lun{0U};                   ///< Target LUN (bits 3..0).
    uint8_t b_cbw_cb_length{0U};             ///< Valid CBWCB bytes, 1..16.
    std::array<uint8_t, 16U> cbwcb{};        ///< Command block.

    /// @brief Whether the host expects Data-In.
    /// @return true when bmCBWFlags bit 7 is set.
    [[nodiscard]] constexpr bool data_in() const noexcept
    {
        return (bm_cbw_flags & 0x80U) != 0U;
    }

    /// @brief Serialise into @p out.
    /// @param out Destination; at least @ref k_cbw_size bytes.
    /// @return @ref core::error::ok or @ref core::error::invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse exactly @ref k_cbw_size bytes (signature not validated).
    /// @param bytes Wire bytes.
    /// @return Decoded CBW or @ref core::error::invalid_length.
    [[nodiscard]] static core::result<cbw> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Command Status Wrapper (Table 5.2).
struct csw
{
    uint32_t d_csw_signature{k_csw_signature};   ///< "USBS".
    uint32_t d_csw_tag{0U};                      ///< Copy of dCBWTag.
    uint32_t d_csw_data_residue{0U};             ///< Unprocessed / unsent bytes.
    csw_status b_csw_status{csw_status::passed}; ///< Command status.

    /// @brief Serialise into @p out.
    /// @param out Destination; at least @ref k_csw_size bytes.
    /// @return @ref core::error::ok or @ref core::error::invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;

    /// @brief Parse exactly @ref k_csw_size bytes.
    /// @param bytes Wire bytes.
    /// @return Decoded CSW or @ref core::error::invalid_length.
    [[nodiscard]] static core::result<csw> decode(std::span<const uint8_t> bytes) noexcept;
};

// ── endpoint control ─────────────────────────────────────────

/// @brief Halt / clear hooks for the BOT bulk pipes (USB-BOT-002).
class bot_endpoint_control
{
public:
    /// @brief Set ENDPOINT_HALT on Bulk-IN.
    /// @return @ref core::error::ok or the controller error.
    [[nodiscard]] virtual core::error halt_bulk_in() noexcept = 0;

    /// @brief Set ENDPOINT_HALT on Bulk-OUT.
    /// @return @ref core::error::ok or the controller error.
    [[nodiscard]] virtual core::error halt_bulk_out() noexcept = 0;

    /// @brief Clear ENDPOINT_HALT on Bulk-IN.
    /// @return @ref core::error::ok or the controller error.
    [[nodiscard]] virtual core::error clear_bulk_in() noexcept = 0;

    /// @brief Clear ENDPOINT_HALT on Bulk-OUT.
    /// @return @ref core::error::ok or the controller error.
    [[nodiscard]] virtual core::error clear_bulk_out() noexcept = 0;

protected:
    ~bot_endpoint_control() noexcept = default;
};

// ── device transport ─────────────────────────────────────────

/// @brief Device-side BOT state machine bound to one SCSI block engine per LUN.
/// @note Transport contract: Bulk-OUT payloads go to @ref feed_bulk_out. Bulk-IN payloads are
///       produced by @ref pull_bulk_in and must be acknowledged with @ref on_data_in_sent or
///       @ref on_csw_sent (or the equivalent @ref on_transfer_complete event) once the
///       controller reports the IN transfer complete. State never advances past a data chunk
///       or CSW before that acknowledgement, so STALLs land after the last byte on the bus.
class bot_device final : public device::control_handler
{
public:
    /// @brief Transport phase.
    enum class bot_state : uint8_t
    {
        idle,                     ///< Waiting for a CBW.
        data_out,                 ///< Receiving Do bytes.
        data_in,                  ///< Sending Di bytes.
        status,                   ///< CSW ready; waiting for @ref pull_bulk_in.
        csw_in_flight,            ///< CSW handed to the controller; awaiting completion.
        recovery_wait_reset,      ///< Invalid CBW: both pipes halted until Mass Storage Reset.
        recovery_wait_halt_clear, ///< Reset seen; awaiting CLEAR_FEATURE on both pipes.
    };

    // ── construction ─────────────────────────────────────────

    /// @brief Single-LUN transport (Get Max LUN returns 0).
    /// @param scsi SCSI engine for LUN 0; must outlive this object.
    /// @param endpoints Bulk pipe halt control; must outlive this object.
    /// @param interface_number bInterfaceNumber matched against wIndex.
    bot_device(scsi_block_device& scsi, bot_endpoint_control& endpoints,
               uint8_t interface_number = 0U) noexcept;

    /// @brief Multi-LUN transport with one independent SCSI engine per LUN.
    /// @param luns Engines for LUN 0..n-1 (at most @ref k_bot_max_luns; a null entry ends
    ///        the list). Copied into a bounded table; pointees must outlive this object.
    /// @param endpoints Bulk pipe halt control; must outlive this object.
    /// @param interface_number bInterfaceNumber matched against wIndex.
    bot_device(std::span<scsi_block_device* const> luns, bot_endpoint_control& endpoints,
               uint8_t interface_number = 0U) noexcept;

    bot_device(const bot_device&) = delete;
    bot_device& operator=(const bot_device&) = delete;

    // ── control requests ─────────────────────────────────────

    /// @brief Serve Bulk-Only Mass Storage Reset and Get Max LUN (§3.1, §3.2).
    /// @param setup Decoded SETUP packet.
    /// @param data EP0 data buffer (Get Max LUN response).
    /// @return Bytes written to @p data, or @ref core::error::unsupported to STALL EP0.
    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    // ── lifecycle notifications ──────────────────────────────

    /// @brief SET_CONFIGURATION changed; aborts any command and clears halt bookkeeping.
    /// @param configuration_value New bConfigurationValue.
    void on_configuration_changed(uint8_t configuration_value) noexcept override;

    /// @brief USB bus reset; same effect as @ref on_configuration_changed.
    void on_bus_reset() noexcept;

    /// @brief CLEAR_FEATURE(ENDPOINT_HALT) completed on a bulk pipe (§5.3.4 steps b/c).
    /// @param address Endpoint whose halt was cleared; direction selects IN or OUT.
    void on_endpoint_halt_cleared(usb::endpoint_address address) noexcept override;

    /// @brief Controller completion; IN completions are forwarded to @ref on_data_in_sent /
    ///        @ref on_csw_sent.
    /// @param event transfer_complete event for an endpoint this handler owns.
    void on_transfer_complete(const pal::dcd_event& event) noexcept override;

    // ── bulk data path ───────────────────────────────────────

    /// @brief Accept Bulk-OUT bytes (CBW or Data-Out payload, any length).
    /// @param bytes Received payload.
    /// @return @ref core::error::ok; @ref core::error::malformed for an invalid or
    ///         non-meaningful CBW (both pipes halted); @ref core::error::stall when the pipe
    ///         is halted or recovery is pending (bytes discarded); or a halt failure.
    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> bytes) noexcept;

    /// @brief Produce the next Bulk-IN payload (data chunk or CSW).
    /// @param out Transfer buffer; data chunks honour the SCSI transfer granularity.
    /// @return Bytes to transmit; @ref core::error::stall while Bulk-IN is halted;
    ///         @ref core::error::busy while a previous payload is unacknowledged;
    ///         @ref core::error::invalid_state when nothing is pending.
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    /// @brief Acknowledge that a data chunk from @ref pull_bulk_in reached the host.
    /// @param bytes Bytes the controller reports as transferred.
    /// @return @ref core::error::ok, @ref core::error::invalid_state, or a halt failure.
    [[nodiscard]] core::error on_data_in_sent(size_t bytes) noexcept;

    /// @brief Acknowledge that the CSW reached the host; the next CBW may follow.
    /// @return @ref core::error::ok or @ref core::error::invalid_state.
    [[nodiscard]] core::error on_csw_sent() noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current transport phase.
    /// @return Phase.
    [[nodiscard]] bot_state state() const noexcept
    {
        return m_state;
    }

    /// @brief Whether Reset Recovery is outstanding.
    /// @return true in either recovery state.
    [[nodiscard]] bool needs_reset() const noexcept
    {
        return m_state == bot_state::recovery_wait_reset ||
               m_state == bot_state::recovery_wait_halt_clear;
    }

    /// @brief Whether a CSW is ready to be pulled.
    /// @return true in @ref bot_state::status.
    [[nodiscard]] bool expecting_csw() const noexcept
    {
        return m_state == bot_state::status;
    }

    /// @brief Number of LUNs served.
    /// @return 0..@ref k_bot_max_luns.
    [[nodiscard]] uint8_t lun_count() const noexcept
    {
        return m_lun_count;
    }

    /// @brief Whether this transport halted Bulk-IN and the host has not cleared it.
    /// @return Halt bookkeeping state.
    [[nodiscard]] bool bulk_in_halted() const noexcept
    {
        return m_in_halted;
    }

    /// @brief Whether this transport halted Bulk-OUT and the host has not cleared it.
    /// @return Halt bookkeeping state.
    [[nodiscard]] bool bulk_out_halted() const noexcept
    {
        return m_out_halted;
    }

    /// @brief Last error raised from a notification hook that cannot return one.
    /// @return @ref core::error::ok when none occurred.
    [[nodiscard]] core::error last_error() const noexcept
    {
        return m_last_error;
    }

private:
    [[nodiscard]] core::error accept_cbw(std::span<const uint8_t> bytes) noexcept;
    [[nodiscard]] core::error dispatch_data_in(const scsi_command_plan& planned,
                                               std::span<const uint8_t> cdb) noexcept;
    [[nodiscard]] core::error dispatch_data_out(const scsi_command_plan& planned,
                                                std::span<const uint8_t> cdb) noexcept;
    [[nodiscard]] core::error consume_data_out(std::span<const uint8_t> bytes) noexcept;
    [[nodiscard]] core::error finish_data_in() noexcept;
    [[nodiscard]] core::error finish_data_out() noexcept;
    [[nodiscard]] core::error stall_in() noexcept;
    [[nodiscard]] core::error stall_out() noexcept;
    [[nodiscard]] core::error halt_both() noexcept;
    [[nodiscard]] core::error enter_recovery(core::error cause) noexcept;
    [[nodiscard]] core::error complete(csw_status status, uint32_t residue) noexcept;
    void mass_storage_reset() noexcept;
    void reset_transport() noexcept;
    void clear_command() noexcept;

    std::array<scsi_block_device*, k_bot_max_luns> m_luns{};
    uint8_t m_lun_count{0U};
    bot_endpoint_control& m_endpoints;
    uint8_t m_interface{0U};
    bot_state m_state{bot_state::idle};
    scsi_block_device* m_scsi{nullptr}; ///< Engine for the command in progress.
    cbw m_cbw{};
    csw m_csw{};
    bool m_command_failed{false};
    bool m_in_halted{false};
    bool m_out_halted{false};
    bool m_in_cleared{false};
    bool m_out_cleared{false};
    core::error m_last_error{core::error::ok};
    uint32_t m_host_length{0U};    ///< dCBWDataTransferLength.
    uint32_t m_xfer_length{0U};    ///< Bytes the device intends to move (Di / Do).
    uint32_t m_xfer_done{0U};      ///< Bytes sent (Di) or committed to storage (Do).
    uint32_t m_received{0U};       ///< Bulk-OUT bytes received in this data phase.
    uint32_t m_in_flight{0U};      ///< Bytes handed out by pull_bulk_in, not yet acked.
    uint32_t m_chunk_capacity{0U}; ///< Largest granularity-aligned staging chunk.
    uint32_t m_staged{0U};         ///< Bytes buffered in @ref m_staging.
    std::array<uint8_t, k_bot_staging_bytes> m_staging{};
};

} // namespace iris::msc
