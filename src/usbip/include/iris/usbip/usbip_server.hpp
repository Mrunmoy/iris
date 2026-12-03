// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file usbip_server.hpp
/// @brief Buffer-oriented USB/IP export server (TCP 3240 networking stubbed).
#pragma once

#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usbip/usbip_codec.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::usbip
{

/// @brief One exported device slot with a bounded interface table.
struct exported_device
{
    usb_device device{};
    std::array<usb_interface, 16U> interfaces{};
};

/// @brief Transport-owned executor; may drive device_stack through a controller adapter.
/// @note Caller retains executor lifetime; synchronous, single-context dispatch.
class urb_executor
{
public:
    /// @brief Execute a decoded submit request.
    /// @param cmd Request including EP0 SETUP. @param data OUT data or IN response buffer.
    /// @return Actual byte count or execution error.
    [[nodiscard]] virtual core::result<size_t> execute(const submit_header& cmd,
                                                       std::span<uint8_t> data) noexcept = 0;

protected:
    ~urb_executor() = default;
};

/// @brief In-memory USB/IP server that encodes management and URB replies.
/// @note No sockets: callers feed request buffers and receive reply buffers. Single-context use.
class server
{
public:
    static constexpr size_t k_max_pending_urbs = 16U;  ///< Bounded in-flight URBs.
    static constexpr size_t k_max_devices = 4U;        ///< Exported device table capacity.
    static constexpr size_t k_max_reply_bytes = 2048U; ///< Scratch reply capacity.

    // ── construction ─────────────────────────────────────────

    /// @brief Construct an empty export table.
    server() noexcept = default;

    /// @brief Disabled to preserve table identity.
    server(const server&) = delete;
    /// @brief Disabled to preserve table identity.
    server& operator=(const server&) = delete;
    /// @brief Disabled to preserve table identity.
    server(server&&) = delete;
    /// @brief Disabled to preserve table identity.
    server& operator=(server&&) = delete;

    // ── export table ─────────────────────────────────────────

    /// @brief Register or replace an exported device identified by busid.
    /// @param device Device identity and interface summaries.
    /// @return ok, invalid_argument for an empty busid, or table_full.
    [[nodiscard]] core::error export_device(const exported_device& device) noexcept;

    /// @brief Number of exported devices.
    [[nodiscard]] size_t exported_count() const noexcept
    {
        return m_count;
    }

    /// @brief Documented TCP port for UsbLab / vhci_hcd attachment.
    [[nodiscard]] static constexpr uint16_t listen_port() noexcept
    {
        return k_tcp_port;
    }

    // ── management ───────────────────────────────────────────

    /// @brief Handle OP_REQ_DEVLIST and write OP_REP_DEVLIST into @p reply.
    /// @return Encoded reply length, or a codec / length error.
    [[nodiscard]] core::result<size_t> handle_devlist(std::span<uint8_t> reply) const noexcept;

    /// @brief Handle OP_REQ_IMPORT (full 40-byte request) and write OP_REP_IMPORT.
    /// @return Encoded reply length, or a codec / length error.
    [[nodiscard]] core::result<size_t> handle_import(std::span<const uint8_t> request,
                                                     std::span<uint8_t> reply) noexcept;

    /// @brief Whether a successful import currently holds the session open.
    [[nodiscard]] bool import_active() const noexcept
    {
        return m_import_active;
    }

    /// @brief Busid of the imported device when @ref import_active is true.
    [[nodiscard]] std::span<const char> imported_busid() const noexcept;

    // ── URB traffic ──────────────────────────────────────────

    /// @brief Build a RET_SUBMIT header echoing seqnum with the given status/actual length.
    [[nodiscard]] core::result<size_t> handle_cmd_submit(const submit_header& cmd, int32_t status,
                                                         uint32_t actual_length,
                                                         std::span<uint8_t> reply) const noexcept;

    /// @brief Build a RET_UNLINK header for a CMD_UNLINK.
    /// @param unlinked_pending When true, status is -ECONNRESET (104); otherwise 0.
    [[nodiscard]] core::result<size_t> handle_cmd_unlink(const unlink_header& cmd,
                                                         bool unlinked_pending,
                                                         std::span<uint8_t> reply) const noexcept;

    // ── session and execution ─────────────────────────────────
    /// @brief Query session ownership. @return Whether a device is imported.
    [[nodiscard]] bool is_imported() const noexcept
    {
        return m_import_active;
    }
    /// @brief Release the session and discard pending URBs.
    void disconnect() noexcept;
    /// @brief Reset session state while retaining exports and executor.
    void reset() noexcept
    {
        disconnect();
    }
    /// @brief Bind a transport-owned executor. @param executor Callback target.
    void set_executor(urb_executor& executor) noexcept
    {
        m_executor = &executor;
    }
    /// @brief Register an in-flight URB. @param seqnum Unique sequence number.
    /// @return ok, invalid_state, already_exists, or table_full.
    [[nodiscard]] core::error register_pending_urb(uint32_t seqnum) noexcept;
    /// @brief Complete a pending URB, suppressing replies after unlink.
    /// @param cmd Original command. @param status Completion status.
    /// @param actual_length Completed bytes. @param reply Header destination.
    /// @return Header length, zero if removed, or encoding error.
    [[nodiscard]] core::result<size_t> complete_urb(const submit_header& cmd, int32_t status,
                                                    uint32_t actual_length,
                                                    std::span<uint8_t> reply) noexcept;
    /// @brief Complete by sequence number.
    /// @param seqnum Registered sequence. @param status Completion status.
    /// @param actual_length Completed bytes. @param reply Header destination.
    /// @return Header length, zero if removed, or error.
    [[nodiscard]] core::result<size_t> complete_urb(uint32_t seqnum, int32_t status,
                                                    uint32_t actual_length,
                                                    std::span<uint8_t> reply) noexcept;
    /// @brief Cancel the actual pending target.
    /// @param cmd Unlink request. @param reply Header destination.
    /// @return Reply size or validation error.
    [[nodiscard]] core::result<size_t> handle_cmd_unlink(const unlink_header& cmd,
                                                         std::span<uint8_t> reply) noexcept;
    /// @brief Dispatch through the executor and return header plus IN payload.
    /// @param cmd Submit request. @param data Transfer storage. @param reply Wire response storage.
    /// @return Wire response length or error.
    [[nodiscard]] core::result<size_t> handle_cmd_submit(const submit_header& cmd,
                                                         std::span<uint8_t> data,
                                                         std::span<uint8_t> reply) noexcept;

private:
    [[nodiscard]] const exported_device* find_by_busid(std::span<const char> busid) const noexcept;

    urb_executor* m_executor{nullptr};
    std::array<uint32_t, k_max_pending_urbs> m_pending{};
    std::array<bool, k_max_pending_urbs> m_pending_used{};
    std::array<exported_device, k_max_devices> m_devices{};
    size_t m_count{0U};
    bool m_import_active{false};
    std::array<char, k_busid_size> m_imported_busid{};
};

/// @brief Client-side helpers for building management requests (host tooling / tests).
namespace client
{

/// @brief Encode OP_REQ_DEVLIST into @p bytes.
[[nodiscard]] inline core::error encode_devlist_request(std::span<uint8_t> bytes) noexcept
{
    return encode_op_req_devlist(bytes);
}

/// @brief Encode OP_REQ_IMPORT for @p busid into @p bytes.
[[nodiscard]] inline core::error encode_import_request(std::span<uint8_t> bytes,
                                                       std::span<const char> busid) noexcept
{
    return encode_op_req_import(bytes, busid);
}

} // namespace client

} // namespace iris::usbip
