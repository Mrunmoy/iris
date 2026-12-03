// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uasp.hpp
/// @brief Partial UASP surface from local Mass Storage / UASP documents (USB-UASP-001).
/// @note Local `UASP Rev 1.0.pdf` Table 1 names "Pipe Usage Class Specific Descriptor" but
///       does not assign a numeric `bDescriptorType`. `Mass_Storage_Specification_Overview`
///       Table 4 allocates `24h` for that descriptor. IU numeric layouts require T10 UAS
///       (INCITS 471), which is **not** in `references/` — do not invent IU field codecs.

#pragma once

#include "iris/core/error.hpp"

#include <cstddef>
#include <cstdint>
#include <span>

namespace iris::msc::uasp
{

/// @brief Descriptor name from UASP Rev 1.0 Table 1.
inline constexpr char k_pipe_usage_descriptor_name[] = "Pipe Usage Class Specific Descriptor";

/// @brief `bDescriptorType` for Pipe Usage (Mass Storage Overview v1.4 Table 4: `24h`).
/// @note Overview allocates the type for UAS; full field layout remains with T10 UAS.
inline constexpr uint8_t k_pipe_usage_descriptor_type = 0x24U;

/// @brief Pipe ID values exercised by UASP CTS DS_01..DS_04 (`B PIPE ID`).
/// @note CTS references these IDs; T10 UAS owns the normative pipe-usage table.
inline constexpr uint8_t k_pipe_id_command = 0x01U;
inline constexpr uint8_t k_pipe_id_status = 0x02U;
inline constexpr uint8_t k_pipe_id_data_in = 0x03U;
inline constexpr uint8_t k_pipe_id_data_out = 0x04U;

/// @brief Pipe Usage class-specific descriptor.
/// @note Wire layout `[bLength = 4, bDescriptorType = 24h, bPipeID, bReserved = 0]`, as
///       defined by T10 UAS (INCITS 471) §5.2.3.5 — the clause the UASP CTS v0.9b assertions
///       4.5–4.8 cite for `B PIPE ID`. INCITS 471 itself is a normative blocker (T10
///       membership/paywall, `docs/SPEC_MANIFEST.md`), so only this descriptor is encoded.
struct pipe_usage_descriptor
{
    static constexpr uint8_t k_size = 4U;           ///< bLength.
    static constexpr size_t k_offset_length = 0U;   ///< bLength offset.
    static constexpr size_t k_offset_type = 1U;     ///< bDescriptorType offset.
    static constexpr size_t k_offset_pipe_id = 2U;  ///< bPipeID offset.
    static constexpr size_t k_offset_reserved = 3U; ///< bReserved offset.

    uint8_t b_pipe_id{k_pipe_id_command}; ///< One of the `k_pipe_id_*` values.

    /// @brief Encode the 4-byte descriptor.
    /// @param out Destination; at least @ref k_size bytes.
    /// @return @ref core::error::ok or @ref core::error::invalid_length.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept
    {
        if (out.size() < k_size)
        {
            return core::error::invalid_length;
        }
        out[k_offset_length] = k_size;
        out[k_offset_type] = k_pipe_usage_descriptor_type;
        out[k_offset_pipe_id] = b_pipe_id;
        out[k_offset_reserved] = 0U;
        return core::error::ok;
    }
};

// ── blocked: requires INCITS 471 / T10 UAS ───────────────────
// Normative blocker: INCITS 471 (T10 UAS) is not in references/. IU IDs and big-endian layouts are
// not present in the local UASP PDF:
//   // COMMAND IU
//   // SENSE IU
//   // RESPONSE IU
//   // TASK MANAGEMENT IU
//   // READ READY IU
//   // WRITE READY IU
// Do not invent numeric IU IDs or field offsets here.

/// @brief Whether T10 UAS IU codecs are available in-tree.
/// @return Always false until INCITS 471 is available in `references/`.
[[nodiscard]] constexpr bool iu_codecs_available() noexcept
{
    return false;
}

} // namespace iris::msc::uasp
