// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file msc_host.hpp
/// @brief Host-side USB Mass Storage Bulk-Only Transport class driver (SCSI transparent set).
/// @note Spec: USB-MSC-BOT-1.0 (`usbmassbulk_10.pdf`) §3.1 (Bulk-Only Mass Storage Reset),
///       §3.2 (Get Max LUN), §5.1–5.3 (CBW / CSW / data transfer conditions), §5.3.4 (Reset
///       Recovery), §6.3 (CSW validity), §6.7 (host error handling); USB-MSC-BOOT-1.0 for the
///       INQUIRY / REQUEST SENSE / READ CAPACITY(10) / READ(10) / WRITE(10) layouts; READ
///       CAPACITY(16) per DD-016 (SBC via `include/scsi/scsi_proto.h`). Transfers use DD-014.

#pragma once

#include "iris/class/msc/bot.hpp"
#include "iris/core/error.hpp"
#include "iris/host/class_driver.hpp"
#include "iris/host/host_stack.hpp"
#include "iris/pal/host_controller.hpp"
#include "iris/usb/types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

namespace iris::msc
{

// ── host types ───────────────────────────────────────────────

/// @brief Bring-up and I/O phase of @ref msc_host.
enum class msc_host_state : uint8_t
{
    unbound,         ///< No interface bound.
    get_max_lun,     ///< Get Max LUN in flight.
    inquiry,         ///< INQUIRY in flight.
    test_unit_ready, ///< TEST UNIT READY (or its REQUEST SENSE) in flight.
    read_capacity,   ///< READ CAPACITY(10) / (16) in flight.
    ready,           ///< Idle; block I/O accepted.
    busy,            ///< Application operation in flight.
    failed,          ///< Bring-up failed; see @ref msc_host::last_transfer_error.
};

/// @brief Application operation reported to @ref msc_host_listener.
enum class msc_operation : uint8_t
{
    none,           ///< No operation.
    read,           ///< @ref msc_host::read_blocks.
    write,          ///< @ref msc_host::write_blocks.
    request_sense,  ///< @ref msc_host::request_sense.
    reset_recovery, ///< @ref msc_host::reset_recovery.
};

/// @brief Application sink for bring-up and operation completion.
/// @note Called from @ref host::host_stack_core::poll; every method defaults to a no-op.
class msc_host_listener
{
public:
    // ── notifications ────────────────────────────────────────

    /// @brief Bring-up finished; capacity and identification are valid.
    virtual void on_ready() noexcept {}

    /// @brief An application operation finished.
    /// @param operation Operation that finished.
    /// @param result ok; io_error for a failed CSW (see REQUEST SENSE); transaction_error after
    ///        a phase error or transport fault that required Reset Recovery; or the transport
    ///        error of a failed recovery step.
    virtual void on_operation_complete(msc_operation /*operation*/, core::error /*result*/) noexcept
    {
    }

protected:
    ~msc_host_listener() noexcept = default;
};

// ── driver ───────────────────────────────────────────────────

/// @brief One BOT interface instance; register for (0x08, 0x06, 0x50).
/// @note Single stack context. Exactly one bulk or control request is in flight at a time, so
///       CBW → Data → CSW ordering is strict. Buffers passed to block I/O are caller-owned and
///       must stay valid until @ref msc_host_listener::on_operation_complete (or until
///       @ref is_busy returns false). Must outlive cancellation completions after unbinding.
class msc_host final : public host::class_driver
{
public:
    static constexpr uint8_t k_interface_class = 0x08U;     ///< Mass Storage.
    static constexpr uint8_t k_interface_sub_class = 0x06U; ///< SCSI transparent command set.
    static constexpr uint8_t k_interface_protocol = 0x50U;  ///< Bulk-Only Transport.
    static constexpr uint8_t k_max_ready_attempts = 8U;     ///< TEST UNIT READY attempts.
    static constexpr size_t k_vendor_length = 8U;           ///< T10 VENDOR IDENTIFICATION.
    static constexpr size_t k_product_length = 16U;         ///< PRODUCT IDENTIFICATION.
    static constexpr size_t k_revision_length = 4U;         ///< PRODUCT REVISION LEVEL.

    // ── construction ─────────────────────────────────────────

    /// @brief Bind to the host stack that dispatches this driver's completions.
    /// @param host Host stack; must outlive this driver.
    explicit msc_host(host::host_stack_core& host) noexcept;

    msc_host(const msc_host&) = delete;
    msc_host& operator=(const msc_host&) = delete;

    // ── configuration ────────────────────────────────────────

    /// @brief Install or clear (nullptr) the listener.
    /// @param listener Listener; must outlive this driver or be cleared first.
    void set_listener(msc_host_listener* listener) noexcept
    {
        m_listener = listener;
    }

    // ── class callbacks ──────────────────────────────────────

    /// @brief Discover the bulk pipes and start Get Max LUN → INQUIRY → TUR → READ CAPACITY.
    /// @param binding BOT interface and its temporary configuration descriptor.
    /// @return ok; unsupported for a non-BOT interface; busy while bound or draining;
    ///         malformed when either bulk endpoint is missing; or a submit error.
    [[nodiscard]] core::error on_bound(const host::interface_binding& binding) noexcept override;

    /// @brief Cancel the outstanding request and forget the medium.
    /// @param binding Interface being removed.
    void on_unbound(const host::interface_binding& binding) noexcept override;

    /// @brief Advance the BOT transport state machine.
    /// @param handle Completed request.
    /// @param status Controller completion status.
    /// @param actual_length Bytes moved.
    void on_transfer_complete(pal::hcd_transfer_handle handle, pal::hcd_transfer_status status,
                              uint32_t actual_length) noexcept override;

    // ── block i/o ────────────────────────────────────────────

    /// @brief Start READ(10) of @p count blocks at @p lba on LUN 0 into @p buffer.
    /// @param lba First logical block.
    /// @param count Number of blocks (nonzero).
    /// @param buffer Destination, at least `count * block_size()` bytes; caller-owned until
    ///        completion.
    /// @return ok when started; invalid_state unless ready; invalid_argument for a zero count;
    ///         invalid_length for a short buffer; or a submit error.
    /// @note The range is not pre-checked: the device is the authority (out-of-range requests
    ///       fail with a CSW and sense data).
    [[nodiscard]] core::error read_blocks(uint32_t lba, uint16_t count,
                                          std::span<uint8_t> buffer) noexcept;

    /// @brief Start WRITE(10) of @p count blocks at @p lba on LUN 0 from @p data.
    /// @param lba First logical block.
    /// @param count Number of blocks (nonzero).
    /// @param data Source, at least `count * block_size()` bytes; caller-owned until completion.
    /// @return As @ref read_blocks.
    [[nodiscard]] core::error write_blocks(uint32_t lba, uint16_t count,
                                           std::span<const uint8_t> data) noexcept;

    /// @brief Start REQUEST SENSE on @p lun; results land in @ref sense_key / @ref asc / @ref ascq.
    /// @param lun Logical unit, at most @ref max_lun.
    /// @return ok when started; invalid_state unless ready; invalid_argument for a bad LUN.
    [[nodiscard]] core::error request_sense(uint8_t lun) noexcept;

    /// @brief Start BOT §5.3.4 Reset Recovery: Mass Storage Reset, then ClearFeature(HALT) on
    ///        Bulk-IN and Bulk-OUT.
    /// @return ok when started; invalid_state unless ready; or a submit error.
    [[nodiscard]] core::error reset_recovery() noexcept;

    // ── observers ────────────────────────────────────────────

    /// @brief Current phase.
    [[nodiscard]] msc_host_state state() const noexcept
    {
        return m_state;
    }

    /// @brief Whether bring-up completed and no operation is in flight.
    [[nodiscard]] bool is_ready() const noexcept
    {
        return m_state == msc_host_state::ready;
    }

    /// @brief Whether an application operation is in flight.
    [[nodiscard]] bool is_busy() const noexcept
    {
        return m_state == msc_host_state::busy;
    }

    /// @brief Highest LUN reported by Get Max LUN (0 when the request STALLs, §3.2).
    [[nodiscard]] uint8_t max_lun() const noexcept
    {
        return m_max_lun;
    }

    /// @brief Number of logical blocks, saturated to 32 bits.
    [[nodiscard]] uint32_t block_count() const noexcept;

    /// @brief Number of logical blocks (last LBA + 1).
    [[nodiscard]] uint64_t block_count64() const noexcept
    {
        return m_block_count;
    }

    /// @brief Logical block length in bytes.
    [[nodiscard]] uint32_t block_size() const noexcept
    {
        return m_block_size;
    }

    /// @brief INQUIRY T10 vendor identification (8 bytes, space padded).
    [[nodiscard]] std::string_view vendor_id() const noexcept
    {
        return {m_vendor.data(), m_vendor.size()};
    }

    /// @brief INQUIRY product identification (16 bytes, space padded).
    [[nodiscard]] std::string_view product_id() const noexcept
    {
        return {m_product.data(), m_product.size()};
    }

    /// @brief INQUIRY product revision level (4 bytes).
    [[nodiscard]] std::string_view revision() const noexcept
    {
        return {m_revision.data(), m_revision.size()};
    }

    /// @brief bCSWStatus of the last valid CSW.
    [[nodiscard]] csw_status last_csw_status() const noexcept
    {
        return m_last_csw_status;
    }

    /// @brief dCSWDataResidue of the last valid CSW.
    [[nodiscard]] uint32_t last_residue() const noexcept
    {
        return m_last_residue;
    }

    /// @brief Last transport-level failure (STALL, timeout, invalid CSW, ...), or ok.
    [[nodiscard]] core::error last_transfer_error() const noexcept
    {
        return m_transfer_error;
    }

    /// @brief Result of the last completed application operation.
    [[nodiscard]] core::error last_operation_result() const noexcept
    {
        return m_operation_result;
    }

    /// @brief SENSE KEY from the last REQUEST SENSE.
    [[nodiscard]] uint8_t sense_key() const noexcept
    {
        return m_sense_key;
    }

    /// @brief ADDITIONAL SENSE CODE from the last REQUEST SENSE.
    [[nodiscard]] uint8_t asc() const noexcept
    {
        return m_asc;
    }

    /// @brief ADDITIONAL SENSE CODE QUALIFIER from the last REQUEST SENSE.
    [[nodiscard]] uint8_t ascq() const noexcept
    {
        return m_ascq;
    }

    /// @brief Number of Reset Recovery sequences performed since bind.
    [[nodiscard]] uint32_t recovery_count() const noexcept
    {
        return m_recovery_count;
    }

    /// @brief Number of ClearFeature(ENDPOINT_HALT) requests issued since bind.
    [[nodiscard]] uint32_t clear_halt_count() const noexcept
    {
        return m_clear_halt_count;
    }

private:
    /// @brief Transport step owning the single in-flight request.
    enum class phase : uint8_t
    {
        idle,
        get_max_lun,
        cbw,
        data,
        clear_data_halt,
        csw,
        clear_csw_halt,
        reset,
        clear_in,
        clear_out,
    };

    /// @brief SCSI command being transported.
    enum class command : uint8_t
    {
        inquiry,
        test_unit_ready,
        request_sense,
        read_capacity_10,
        read_capacity_16,
        read_10,
        write_10,
    };

    /// @brief Data-stage direction of the current command.
    enum class direction : uint8_t
    {
        none,
        in,
        out,
    };

    [[nodiscard]] core::error discover(const host::interface_binding& binding) noexcept;
    [[nodiscard]] pal::hcd_transfer_request base_request() const noexcept;
    [[nodiscard]] core::error submit_control(const usb::setup_packet& setup,
                                             std::span<uint8_t> data, phase next) noexcept;
    [[nodiscard]] core::error submit_bulk(bool in, std::span<uint8_t> data, phase next) noexcept;
    [[nodiscard]] core::error clear_halt(usb::endpoint_address endpoint, phase next) noexcept;
    [[nodiscard]] core::error start_command(command kind, std::span<const uint8_t> cdb,
                                            direction dir, std::span<uint8_t> data,
                                            uint8_t lun) noexcept;
    [[nodiscard]] core::error start_operation(msc_operation operation, command kind,
                                              std::span<const uint8_t> cdb, direction dir,
                                              std::span<uint8_t> data, uint8_t lun) noexcept;
    void on_cbw(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void on_data(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void on_csw(pal::hcd_transfer_status status, uint32_t actual_length) noexcept;
    void on_recovery_step(phase completed, pal::hcd_transfer_status status) noexcept;
    void read_csw() noexcept;
    void begin_recovery(core::error cause) noexcept;
    void finish_command(core::error result) noexcept;
    void advance_bring_up(core::error result) noexcept;
    void test_unit_ready() noexcept;
    void read_capacity_10() noexcept;
    void read_capacity_16() noexcept;
    void finish_bring_up() noexcept;
    void finish_operation(core::error result) noexcept;
    void bring_up_failed(core::error result) noexcept;
    void record(core::error error) noexcept;
    void check(core::error error) noexcept;

    host::host_stack_core& m_host;
    msc_host_listener* m_listener{nullptr};
    host::interface_binding m_binding{};
    msc_host_state m_state{msc_host_state::unbound};
    msc_operation m_operation{msc_operation::none};
    phase m_phase{phase::idle};
    usb::endpoint_address m_bulk_in{};
    usb::endpoint_address m_bulk_out{};
    uint16_t m_bulk_in_mps{0U};
    uint16_t m_bulk_out_mps{0U};
    bool m_bound{false};
    bool m_inflight{false};
    pal::hcd_transfer_handle m_pending{};
    usb::setup_packet m_setup{};
    std::array<uint8_t, 1U> m_lun_buffer{};

    command m_command{command::inquiry};
    direction m_direction{direction::none};
    std::span<uint8_t> m_data{};
    uint32_t m_data_actual{0U};
    uint32_t m_tag{0U};
    bool m_csw_retried{false};
    core::error m_command_result{core::error::ok};
    bool m_recovery_for_command{false};
    core::error m_recovery_error{core::error::ok};
    std::array<uint8_t, k_cbw_size> m_cbw{};
    std::array<uint8_t, k_csw_size> m_csw{};
    std::array<uint8_t, 36U> m_response{};

    uint8_t m_max_lun{0U};
    uint8_t m_ready_attempts{0U};
    uint64_t m_block_count{0U};
    uint32_t m_block_size{0U};
    std::array<char, k_vendor_length> m_vendor{};
    std::array<char, k_product_length> m_product{};
    std::array<char, k_revision_length> m_revision{};
    csw_status m_last_csw_status{csw_status::passed};
    uint32_t m_last_residue{0U};
    uint8_t m_sense_key{0U};
    uint8_t m_asc{0U};
    uint8_t m_ascq{0U};
    uint32_t m_recovery_count{0U};
    uint32_t m_clear_halt_count{0U};
    core::error m_transfer_error{core::error::ok};
    core::error m_operation_result{core::error::ok};
};

} // namespace iris::msc
