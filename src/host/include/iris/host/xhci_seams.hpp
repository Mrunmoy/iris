// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file xhci_seams.hpp
/// @brief Host-facing include for xHCI forward-compat seams (re-exports drivers/xhci).
/// @note Forward-compat only — see iris/drivers/xhci/xhci_seams.hpp.

#pragma once

#include "iris/drivers/xhci/xhci_seams.hpp"

namespace iris::host::xhci
{

using iris::drivers::xhci::k_cap_caplength;
using iris::drivers::xhci::k_cap_dboff;
using iris::drivers::xhci::k_cap_hciversion;
using iris::drivers::xhci::k_cap_rtsoff;
using iris::drivers::xhci::k_op_usbcmd;
using iris::drivers::xhci::k_op_usbsts;
using iris::drivers::xhci::k_trb_size;
using iris::drivers::xhci::k_usbcmd_hcrst;
using iris::drivers::xhci::k_usbcmd_run_stop;
using iris::drivers::xhci::pack_trb_type;
using iris::drivers::xhci::portsc_offset;
using iris::drivers::xhci::trb_type;
using iris::drivers::xhci::unpack_trb_type;

} // namespace iris::host::xhci
