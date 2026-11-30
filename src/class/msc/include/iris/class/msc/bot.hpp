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
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc
{

inline constexpr uint32_t k_cbw_signature = 0x43425355U; ///< "USBC" LE (Table 5.1).
inline constexpr uint32_t k_csw_signature = 0x53425355U; ///< "USBS" LE (Table 5.2).
inline constexpr size_t k_cbw_size = 31U;
inline constexpr size_t k_csw_size = 13U;
inline constexpr uint8_t k_bot_request_reset = 0xFFU; ///< Bulk-Only Mass Storage Reset.
inline constexpr uint8_t k_bot_request_get_max_lun = 0xFEU;
inline constexpr uint8_t k_bot_bm_request_type_out = 0x21U; ///< Class | Interface | H2D.
inline constexpr uint8_t k_bot_bm_request_type_in = 0xA1U;  ///< Class | Interface | D2H.

enum class csw_status : uint8_t
{
    passed = 0x00U,
    failed = 0x01U,
    phase_error = 0x02U,
};

struct cbw
{
    uint32_t d_cbw_signature{0U};
    uint32_t d_cbw_tag{0U};
    uint32_t d_cbw_data_transfer_length{0U};
    uint8_t bm_cbw_flags{0U};
    uint8_t b_cbw_lun{0U};
    uint8_t b_cbw_cb_length{0U};
    std::array<uint8_t, 16U> cbwcb{};

    [[nodiscard]] constexpr bool data_in() const noexcept
    {
        return (bm_cbw_flags & 0x80U) != 0U;
    }

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<cbw> decode(std::span<const uint8_t> bytes) noexcept;
};

struct csw
{
    uint32_t d_csw_signature{k_csw_signature};
    uint32_t d_csw_tag{0U};
    uint32_t d_csw_data_residue{0U};
    csw_status b_csw_status{csw_status::passed};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<csw> decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Halt / clear hooks for BOT reset recovery (USB-BOT-002).
class bot_endpoint_control
{
public:
    [[nodiscard]] virtual core::error halt_bulk_in() noexcept = 0;
    [[nodiscard]] virtual core::error halt_bulk_out() noexcept = 0;
    [[nodiscard]] virtual core::error clear_bulk_in() noexcept = 0;
    [[nodiscard]] virtual core::error clear_bulk_out() noexcept = 0;

protected:
    ~bot_endpoint_control() noexcept = default;
};

/// @brief Device-side BOT state machine bound to a SCSI block engine.
class bot_device final : public device::control_handler
{
public:
    bot_device(scsi_block_device& scsi, bot_endpoint_control& endpoints, uint8_t max_lun = 0U,
               uint8_t interface_number = 0U) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    void on_endpoint_halt_cleared(usb::endpoint_address address) noexcept override;

    /// @brief Accept Bulk-OUT bytes (CBW or data-out).
    [[nodiscard]] core::error feed_bulk_out(std::span<const uint8_t> bytes) noexcept;

    /// @brief Fill Bulk-IN buffer (data-in or CSW).
    [[nodiscard]] core::result<size_t> pull_bulk_in(std::span<uint8_t> out) noexcept;

    [[nodiscard]] bool needs_reset() const noexcept
    {
        return m_needs_reset;
    }

    [[nodiscard]] bool expecting_csw() const noexcept
    {
        return m_phase == phase::status;
    }

private:
    enum class phase : uint8_t
    {
        idle,
        data_out,
        data_in,
        status,
    };

    [[nodiscard]] core::error accept_cbw(std::span<const uint8_t> bytes) noexcept;
    void prepare_csw(csw_status status, uint32_t residue) noexcept;
    void enter_needs_reset() noexcept;

    scsi_block_device& m_scsi;
    bot_endpoint_control& m_endpoints;
    uint8_t m_max_lun{0U};
    uint8_t m_interface{0U};
    phase m_phase{phase::idle};
    bool m_needs_reset{false};
    bool m_phase_error{false};
    bool m_command_failed{false};
    bool m_csw_ready{false};
    cbw m_cbw{};
    csw m_csw{};
    std::array<uint8_t, 512U> m_data{};
    uint32_t m_data_length{0U};   ///< Bytes to move on the bulk data pipe this phase.
    uint32_t m_data_offset{0U};   ///< Bytes already moved.
    uint32_t m_device_length{0U}; ///< Bytes the SCSI engine intends (may be < host).
};

} // namespace iris::msc
