// SPDX-License-Identifier: MIT
// Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

/// @file isoc.cpp
/// @brief Isochronous PID helpers (USB-XFER-006).

#include "iris/usb/isoc.hpp"

namespace iris::usb
{

core::result<isoc_data_pid> isoc_hs_in_data_pid(const uint8_t transactions_per_microframe,
                                                const uint8_t transaction_index) noexcept
{
    if (transactions_per_microframe < 1U || transactions_per_microframe > 3U ||
        transaction_index >= transactions_per_microframe)
    {
        return core::error::invalid_argument;
    }
    // USB-2.0 §8.5.5: IN high-bandwidth — 1: DATA0; 2: DATA1, DATA0; 3: DATA2, DATA1, DATA0.
    if (transactions_per_microframe == 1U)
    {
        return isoc_data_pid::data0;
    }
    if (transactions_per_microframe == 2U)
    {
        return transaction_index == 0U ? isoc_data_pid::data1 : isoc_data_pid::data0;
    }
    if (transaction_index == 0U)
    {
        return isoc_data_pid::data2;
    }
    if (transaction_index == 1U)
    {
        return isoc_data_pid::data1;
    }
    return isoc_data_pid::data0;
}

core::result<isoc_data_pid> isoc_hs_out_data_pid(const uint8_t transactions_per_microframe,
                                                 const uint8_t transaction_index) noexcept
{
    if (transactions_per_microframe < 1U || transactions_per_microframe > 3U ||
        transaction_index >= transactions_per_microframe)
    {
        return core::error::invalid_argument;
    }
    // USB-2.0 §8.5.5: OUT high-bandwidth — 1: DATA0; 2: MDATA, DATA1; 3: MDATA, MDATA, DATA2.
    if (transactions_per_microframe == 1U)
    {
        return isoc_data_pid::data0;
    }
    if (transactions_per_microframe == 2U)
    {
        return transaction_index == 0U ? isoc_data_pid::mdata : isoc_data_pid::data1;
    }
    if (transaction_index < 2U)
    {
        return isoc_data_pid::mdata;
    }
    return isoc_data_pid::data2;
}

} // namespace iris::usb
