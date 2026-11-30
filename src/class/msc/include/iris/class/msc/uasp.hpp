// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file uasp.hpp
/// @brief Partial UASP surface from local `UASP Rev 1.0.pdf` (USB-UASP-001).
/// @note Spec: USB-MSC-UASP-1.0 Table 1 lists Pipe Usage Class Specific Descriptor but
///       delegates numeric IU layouts to T10 UAS (INCITS 471), which is **not** in
///       `references/`. IU field codecs are intentionally blocked — do not invent them.

#pragma once

#include <cstdint>

namespace iris::msc::uasp
{

/// @brief Descriptor name from UASP Rev 1.0 Table 1 (printed p.4).
/// @note The local UASP PDF does not assign a numeric `bDescriptorType`. Common USB-IF
///       Mass Storage practice uses 0x24 for Pipe Usage; that wire value is **not** verified
///       against T10 UAS in this corpus, so encode helpers are withheld.
inline constexpr char k_pipe_usage_descriptor_name[] = "Pipe Usage Class Specific Descriptor";

// Blocked pending INCITS 471 / T10 UAS in references/:
//   COMMAND IU, SENSE IU, RESPONSE IU, TASK MANAGEMENT IU, READ READY IU, WRITE READY IU
//   and their big-endian field layouts / IU ID bytes.
// Revisit when `references/` gains T10 UAS.

[[nodiscard]] constexpr bool iu_codecs_available() noexcept
{
    return false;
}

} // namespace iris::msc::uasp
