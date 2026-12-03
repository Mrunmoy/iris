// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file fuzz_network.hpp
/// @brief Bounded network sink for parser harnesses.
#pragma once
#include "fuzz_common.hpp"
#include "iris/bridge/network_interface.hpp"
namespace iris::fuzz
{
/// @brief Accept validated Ethernet frames without external I/O.
class network final : public bridge::network_interface
{
public:
    [[nodiscard]] core::error link_up() noexcept override
    {
        return core::error::ok;
    }
    [[nodiscard]] core::error link_down() noexcept override
    {
        return core::error::ok;
    }
    [[nodiscard]] core::error send_frame(std::span<const uint8_t> frame) noexcept override
    {
        require(frame.size() >= 14 && frame.size() <= max_frame_bytes());
        return core::error::ok;
    }
    [[nodiscard]] core::result<size_t> poll_rx(std::span<uint8_t>) noexcept override
    {
        return core::error::would_block;
    }
    [[nodiscard]] const std::array<uint8_t, 6>& mac_address() const noexcept override
    {
        return m_mac;
    }

private:
    std::array<uint8_t, 6> m_mac{2, 0, 0, 0, 0, 1};
};
} // namespace iris::fuzz
