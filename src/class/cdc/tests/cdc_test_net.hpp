// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file cdc_test_net.hpp
/// @brief Recording network_interface double shared by the CDC networking tests.

#pragma once

#include "iris/bridge/network_interface.hpp"
#include "iris/core/error.hpp"
#include "iris/core/result.hpp"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::cdc::test
{

/// @brief Records transmitted frames and serves one queued receive frame.
class recording_net final : public bridge::network_interface
{
public:
    static constexpr size_t k_max_frames = 16U;

    [[nodiscard]] core::error link_up() noexcept override
    {
        ++link_up_calls;
        if (link_up_error != core::error::ok)
        {
            return link_up_error;
        }
        up = true;
        return core::error::ok;
    }

    [[nodiscard]] core::error link_down() noexcept override
    {
        ++link_down_calls;
        if (link_down_error != core::error::ok)
        {
            return link_down_error;
        }
        up = false;
        return core::error::ok;
    }

    [[nodiscard]] core::error send_frame(const std::span<const uint8_t> frame) noexcept override
    {
        if (send_error != core::error::ok)
        {
            return send_error;
        }
        if (tx_count < k_max_frames)
        {
            tx_len[tx_count] = frame.size();
            tx_first[tx_count] = frame.empty() ? 0U : frame[0];
            tx_last[tx_count] = frame.empty() ? 0U : frame[frame.size() - 1U];
        }
        ++tx_count;
        return core::error::ok;
    }

    [[nodiscard]] core::result<size_t> poll_rx(const std::span<uint8_t> buffer) noexcept override
    {
        if (rx_len == 0U)
        {
            return core::error::would_block;
        }
        if (buffer.size() < rx_len)
        {
            return core::error::no_buffer;
        }
        std::copy_n(rx.begin(), rx_len, buffer.begin());
        const size_t n = rx_len;
        rx_len = 0U;
        return n;
    }

    [[nodiscard]] size_t max_frame_bytes() const noexcept override
    {
        return max_frame;
    }

    [[nodiscard]] const std::array<uint8_t, 6U>& mac_address() const noexcept override
    {
        return mac;
    }

    void queue_rx(const std::span<const uint8_t> frame) noexcept
    {
        rx_len = std::min(frame.size(), rx.size());
        std::copy_n(frame.begin(), rx_len, rx.begin());
    }

    bool up{false};
    size_t link_up_calls{0U};
    size_t link_down_calls{0U};
    core::error link_up_error{core::error::ok};
    core::error link_down_error{core::error::ok};
    core::error send_error{core::error::ok};
    size_t max_frame{1514U};
    size_t tx_count{0U};
    std::array<size_t, k_max_frames> tx_len{};
    std::array<uint8_t, k_max_frames> tx_first{};
    std::array<uint8_t, k_max_frames> tx_last{};
    std::array<uint8_t, 2048U> rx{};
    size_t rx_len{0U};
    std::array<uint8_t, 6U> mac{{0x02U, 0x00U, 0x00U, 0x00U, 0x00U, 0x01U}};
};

/// @brief Fill @p frame with a recognisable pattern (byte i = seed + i).
inline void fill_frame(const std::span<uint8_t> frame, const uint8_t seed) noexcept
{
    for (size_t i = 0U; i < frame.size(); ++i)
    {
        frame[i] = static_cast<uint8_t>(seed + i);
    }
}

} // namespace iris::cdc::test
