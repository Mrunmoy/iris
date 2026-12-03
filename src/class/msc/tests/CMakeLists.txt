# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_msc
    SOURCES
        test_bot_cbw.cpp
        test_bot_device.cpp
        test_scsi_block.cpp
        test_uasp.cpp
    DEPS
        iris::msc
)

iris_add_test_executable(test_msc_host_integration
    SOURCES test_msc_host_integration.cpp
    DEPS iris::msc iris::host iris::device
)
