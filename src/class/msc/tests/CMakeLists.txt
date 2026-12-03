# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_msc
    SOURCES
        test_bot_cbw.cpp
        test_bot_device.cpp
        test_scsi_block.cpp
        test_uasp_blocked.cpp
    DEPS
        iris::msc
)
