// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

#include "iris/usb/setup_packet.hpp"

#include "iris/core/byte_order.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"
#include "iris/usb/types.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

// USB-2.0 Table 9-2 (usb_20.pdf p.248) fixes the SETUP data layout: bmRequestType at offset 0,
// bRequest at 1, wValue at 2, wIndex at 4, wLength at 6. §8.1 (p.195) moves multi-byte fields
// LSB first. Bytes are decoded explicitly; the struct is never overlaid on wire memory.

namespace iris::usb
{

namespace
{

// ── file-local ───────────────────────────────────────────────

constexpr size_t k_offset_bm_request_type = 0U;
constexpr size_t k_offset_b_request = 1U;
constexpr size_t k_offset_w_value = 2U;
constexpr size_t k_offset_w_index = 4U;
constexpr size_t k_offset_w_length = 6U;

} // namespace

// ── codec ────────────────────────────────────────────────────

core::result<setup_packet> decode_setup(const std::span<const uint8_t> wire) noexcept
{
    // §9.3: every Setup packet has eight bytes; anything else is a framing error.
    if (wire.size() != k_setup_packet_size)
    {
        return core::error::invalid_length;
    }
    setup_packet setup{};
    setup.bm_request_type = wire[k_offset_bm_request_type];
    setup.b_request = wire[k_offset_b_request];
    setup.w_value = core::load_le16(wire, k_offset_w_value).value();
    setup.w_index = core::load_le16(wire, k_offset_w_index).value();
    setup.w_length = core::load_le16(wire, k_offset_w_length).value();
    return setup;
}

core::error encode_setup(const setup_packet& setup, const std::span<uint8_t> out) noexcept
{
    // Larger buffers are accepted so a caller can encode straight into an EP0 packet buffer.
    if (out.size() < k_setup_packet_size)
    {
        return core::error::invalid_length;
    }
    out[k_offset_bm_request_type] = setup.bm_request_type;
    out[k_offset_b_request] = setup.b_request;
    if (const core::error err = core::store_le16(out, k_offset_w_value, setup.w_value);
        err != core::error::ok)
    {
        return err;
    }
    if (const core::error err = core::store_le16(out, k_offset_w_index, setup.w_index);
        err != core::error::ok)
    {
        return err;
    }
    return core::store_le16(out, k_offset_w_length, setup.w_length);
}

} // namespace iris::usb
