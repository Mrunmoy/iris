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

inline constexpr uint8_t k_interface_class = 0xFEU;    ///< Application Specific.
inline constexpr uint8_t k_interface_subclass = 0x01U; ///< Device Firmware Upgrade.
inline constexpr uint8_t k_protocol_runtime = 0x01U;
inline constexpr uint8_t k_protocol_dfu_mode = 0x02U;

inline constexpr uint8_t k_descriptor_type_functional = 0x21U;

inline constexpr uint8_t k_attr_can_dnload = 0x01U;
inline constexpr uint8_t k_attr_can_upload = 0x02U;
inline constexpr uint8_t k_attr_manifestation_tolerant = 0x04U;
inline constexpr uint8_t k_attr_will_detach = 0x08U;

inline constexpr uint8_t k_request_detach = 0x00U;
inline constexpr uint8_t k_request_dnload = 0x01U;
inline constexpr uint8_t k_request_upload = 0x02U;
inline constexpr uint8_t k_request_get_status = 0x03U;
inline constexpr uint8_t k_request_clr_status = 0x04U;
inline constexpr uint8_t k_request_get_state = 0x05U;
inline constexpr uint8_t k_request_abort = 0x06U;

inline constexpr uint16_t k_bcd_dfu_version = 0x0110U; ///< DFU 1.1 BCD.

/// @brief DFU interface states (Table after §6.1.2 / Appendix A).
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

/// @brief 9-byte DFU Functional Descriptor (Table 4.2).
struct functional_descriptor
{
    static constexpr size_t k_size = 9U;
    uint8_t bm_attributes{k_attr_can_dnload | k_attr_can_upload | k_attr_manifestation_tolerant};
    uint16_t w_detach_timeout{1000U};
    uint16_t w_transfer_size{64U};
    uint16_t bcd_dfu_version{k_bcd_dfu_version};

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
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

    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept;
    [[nodiscard]] static core::result<status_response>
    decode(std::span<const uint8_t> bytes) noexcept;
};

/// @brief Optional firmware image sink/source for DNLOAD/UPLOAD.
class firmware_store
{
public:
    [[nodiscard]] virtual core::error write_block(uint16_t block_num,
                                                  std::span<const uint8_t> data) noexcept = 0;
    [[nodiscard]] virtual core::result<size_t> read_block(uint16_t block_num,
                                                          std::span<uint8_t> out) noexcept = 0;
    [[nodiscard]] virtual size_t image_size() const noexcept = 0;

protected:
    ~firmware_store() noexcept = default;
};

/// @brief DFU class driver implementing the normative 11-state FSM.
class dfu_device final : public device::control_handler
{
public:
    static constexpr size_t k_max_transfer = 256U;

    /// @brief Construct in Runtime (appIDLE) or DFU Mode (dfuIDLE).
    /// @param interface_number Interface index in wIndex.
    /// @param desc Functional descriptor attributes and sizes.
    /// @param start_in_dfu_mode When true, begin in dfuIDLE (post re-enumeration).
    /// @param store Optional firmware image; required for non-empty DNLOAD/UPLOAD.
    explicit dfu_device(uint8_t interface_number, const functional_descriptor& desc,
                        bool start_in_dfu_mode = false, firmware_store* store = nullptr) noexcept;

    [[nodiscard]] core::result<size_t> handle_request(const usb::setup_packet& setup,
                                                      std::span<uint8_t> data) noexcept override;

    [[nodiscard]] dfu_state state() const noexcept
    {
        return m_state;
    }
    [[nodiscard]] dfu_status status() const noexcept
    {
        return m_status;
    }
    [[nodiscard]] const functional_descriptor& descriptor() const noexcept
    {
        return m_desc;
    }
    [[nodiscard]] bool wants_usb_reset_to_dfu() const noexcept
    {
        return m_awaiting_reset_to_dfu;
    }
    [[nodiscard]] bool will_self_detach() const noexcept
    {
        return m_will_self_detach;
    }

    /// @brief USB reset while detach timer running → enter DFU mode (dfuIDLE).
    void on_usb_reset() noexcept;

    /// @brief Advance detach / poll timers; @p now_ms is monotonic milliseconds.
    void tick(uint32_t now_ms) noexcept;

    /// @brief Mark the current DNLOAD block as programmed (leave dfuDNBUSY path).
    void complete_block() noexcept;

    /// @brief Mark manifestation complete (leave dfuMANIFEST).
    void complete_manifestation() noexcept;

    /// @brief Whether the device accepted a zero-length DNLOAD as end-of-image.
    void set_download_complete(bool complete) noexcept
    {
        m_download_agrees_complete = complete;
    }

private:
    [[nodiscard]] bool interface_matches(const usb::setup_packet& setup) const noexcept;
    [[nodiscard]] bool can_dnload() const noexcept;
    [[nodiscard]] bool can_upload() const noexcept;
    [[nodiscard]] bool manifestation_tolerant() const noexcept;
    [[nodiscard]] bool will_detach_attr() const noexcept;

    void enter_error(dfu_status st) noexcept;
    [[nodiscard]] core::result<size_t> stall_error(dfu_status st) noexcept;

    [[nodiscard]] core::result<size_t> handle_detach(const usb::setup_packet& setup) noexcept;
    [[nodiscard]] core::result<size_t> handle_dnload(const usb::setup_packet& setup,
                                                     std::span<uint8_t> data) noexcept;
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
    bool m_awaiting_reset_to_dfu{false};
    bool m_will_self_detach{false};
    bool m_download_agrees_complete{true};
    bool m_firmware_valid{true};
};

} // namespace iris::dfu
