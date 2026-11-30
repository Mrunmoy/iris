# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_usblab
    SOURCES test_usblab_vhci.cpp
    DEPS iris::usblab
)
