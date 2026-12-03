# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_usb
    SOURCES
        test_packet.cpp
        test_crc.cpp
        test_descriptors.cpp
        test_setup_packet.cpp
        test_types.cpp
        test_isoc.cpp
        test_usb3_seams.cpp
    DEPS
        iris::usb
)
