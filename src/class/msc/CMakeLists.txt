# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_msc
    ALIAS iris::msc
    SOURCES
        bot.cpp
        scsi_block.cpp
        uasp.cpp
        msc_host.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::host
)

iris_add_tests(msc)
