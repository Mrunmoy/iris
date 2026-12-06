// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file 05_dfu_firmware_update.cpp
/// @brief Example 05: USB DFU 1.1 Bootloader (detach -> reset -> download -> manifest -> upload).
///
/// Implement `iris::dfu::firmware_store` for your MCU's internal flash or external QSPI flash,
/// wire `dfu_device` into `device_stack`, and call `dfu.tick(now_ms)` periodically.

#include "iris/class/dfu/dfu.hpp"
#include "iris/usb/setup_packet.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <span>

namespace
{

using iris::core::error;
using iris::core::result;

class flash_bank_store final : public iris::dfu::firmware_store
{
public:
    static constexpr size_t k_block_size = 64U;
    static constexpr size_t k_capacity = 1024U;

    [[nodiscard]] error write_block(uint16_t block_num,
                                    std::span<const uint8_t> data) noexcept override
    {
        const size_t offset = static_cast<size_t>(block_num) * k_block_size;
        if (offset > k_capacity || data.size() > k_capacity - offset)
        {
            return error::invalid_argument;
        }
        std::copy(data.begin(), data.end(), m_flash.begin() + static_cast<std::ptrdiff_t>(offset));
        m_size = std::max(m_size, offset + data.size());
        return error::ok;
    }

    [[nodiscard]] result<size_t> read_block(uint16_t block_num,
                                            std::span<uint8_t> out) noexcept override
    {
        const size_t offset = static_cast<size_t>(block_num) * out.size();
        if (offset >= m_size)
        {
            return size_t{0U};
        }
        const size_t n = std::min(out.size(), m_size - offset);
        std::copy_n(m_flash.begin() + static_cast<std::ptrdiff_t>(offset), n, out.begin());
        return n;
    }

    [[nodiscard]] size_t image_size() const noexcept override
    {
        return m_size;
    }

private:
    std::array<uint8_t, k_capacity> m_flash{};
    size_t m_size{0U};
};

} // namespace

int main()
{
    flash_bank_store flash{};
    iris::dfu::functional_descriptor desc{};
    desc.bm_attributes = iris::dfu::k_attr_can_dnload | iris::dfu::k_attr_can_upload |
                         iris::dfu::k_attr_manifestation_tolerant;
    desc.w_transfer_size = 64U;

    // Start in Runtime mode (appIDLE), then enter DFU mode via DFU_DETACH + USB reset.
    iris::dfu::dfu_device dfu{0U, desc, false, &flash};

    std::array<uint8_t, 64U> ep0{};
    const iris::usb::setup_packet detach{0x21U, iris::dfu::k_request_detach, 500U, 0U, 0U};
    if (!dfu.handle_request(detach, {}).has_value() || !dfu.wants_usb_reset_to_dfu())
    {
        return 1;
    }
    dfu.on_usb_reset();
    if (dfu.state() != iris::dfu::dfu_state::dfu_idle)
    {
        return 1;
    }

    // Download 2 blocks (128 bytes) of firmware image.
    std::array<uint8_t, 128U> fw_image{};
    for (size_t i = 0U; i < fw_image.size(); ++i)
    {
        fw_image[i] = static_cast<uint8_t>((i * 5U + 0x11U) & 0xFFU);
    }

    const iris::usb::setup_packet get_status{0xA1U, iris::dfu::k_request_get_status, 0U, 0U, 6U};
    for (uint16_t blk = 0U; blk < 2U; ++blk)
    {
        std::copy_n(fw_image.begin() + static_cast<std::ptrdiff_t>(blk * 64U), 64U, ep0.begin());
        const iris::usb::setup_packet dnload{0x21U, iris::dfu::k_request_dnload, blk, 0U, 64U};
        if (!dfu.handle_request(dnload, ep0).has_value() ||
            !dfu.handle_request(get_status, ep0).has_value())
        {
            return 1;
        }
    }

    // Zero-length DNLOAD triggers manifestation; tick advances bwPollTimeout back to dfuIDLE.
    const iris::usb::setup_packet zlp{0x21U, iris::dfu::k_request_dnload, 2U, 0U, 0U};
    if (!dfu.handle_request(zlp, {}).has_value() ||
        !dfu.handle_request(get_status, ep0).has_value())
    {
        return 1;
    }
    dfu.tick(10U);
    if (!dfu.handle_request(get_status, ep0).has_value() ||
        dfu.state() != iris::dfu::dfu_state::dfu_idle)
    {
        return 1;
    }

    // Upload back and verify byte-for-byte.
    std::array<uint8_t, 128U> readback{};
    for (uint16_t blk = 0U; blk < 2U; ++blk)
    {
        const iris::usb::setup_packet upload{0xA1U, iris::dfu::k_request_upload, blk, 0U, 64U};
        const result<size_t> n = dfu.handle_request(upload, ep0);
        if (!n.has_value() || n.value() != 64U)
        {
            return 1;
        }
        std::copy_n(ep0.begin(), 64U, readback.begin() + static_cast<std::ptrdiff_t>(blk * 64U));
    }

    if (readback != fw_image)
    {
        return 1;
    }
    std::printf("[05_dfu_firmware] 128 B downloaded, manifested, uploaded & verified!\n");
    return 0;
}
