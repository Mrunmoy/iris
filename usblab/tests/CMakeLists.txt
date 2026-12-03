# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

find_package(Threads REQUIRED)

iris_add_test_executable(test_usblab
    SOURCES test_usblab_vhci.cpp test_usblab_tcp_loopback.cpp
    DEPS iris::usblab iris::device iris::composite Threads::Threads
)
