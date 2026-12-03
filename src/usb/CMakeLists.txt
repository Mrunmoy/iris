# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_usb
    ALIAS iris::usb
    SOURCES
        packet.cpp
        crc.cpp
        descriptors.cpp
        setup_packet.cpp
        isoc.cpp
    PUBLIC_DEPS iris::core
)

iris_add_tests(usb)
