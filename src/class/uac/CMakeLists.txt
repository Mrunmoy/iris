# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_uac
    ALIAS iris::uac
    SOURCES
        descriptors.cpp
        uac.cpp
        uac_device.cpp
        uac_host.cpp
        midi.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::host
)

iris_add_tests(uac)
