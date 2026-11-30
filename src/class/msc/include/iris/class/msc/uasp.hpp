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

/// @brief Minimal Pipe Usage descriptor fields known from local Overview + CTS.
/// @note `bLength` / reserved bytes are **not** asserted by local Overview text; encode is
///       limited to writing the verified type and a CTS pipe ID into a 4-byte placeholder
///       commonly used on the wire. Revisit when INCITS 471 is in `references/`.
struct pipe_usage_descriptor
{
    static constexpr uint8_t k_size = 4U; ///< Common on-wire size; not confirmed by UASP PDF.
    uint8_t b_pipe_id{k_pipe_id_command};

    /// @brief Encode type `0x24` and @ref b_pipe_id into a 4-byte buffer.
    /// @param out Destination; at least @ref k_size bytes.
    [[nodiscard]] core::error encode(std::span<uint8_t> out) const noexcept
    {
        if (out.size() < k_size)
        {
            return core::error::invalid_length;
        }
        out[0] = k_size;
        out[1] = k_pipe_usage_descriptor_type;
        out[2] = 0U; // reserved / unspecified in local corpus
        out[3] = b_pipe_id;
        return core::error::ok;
    }
};

// ── blocked: requires INCITS 471 / T10 UAS ───────────────────
// IU IDs and big-endian layouts are not present in the local UASP PDF:
//   // COMMAND IU
//   // SENSE IU
//   // RESPONSE IU
//   // TASK MANAGEMENT IU
//   // READ READY IU
//   // WRITE READY IU
// Do not invent numeric IU IDs or field offsets here.

/// @brief true only when T10 UAS IU codecs are available in-tree.
[[nodiscard]] constexpr bool iu_codecs_available() noexcept
{
    return false;
}

} // namespace iris::msc::uasp
