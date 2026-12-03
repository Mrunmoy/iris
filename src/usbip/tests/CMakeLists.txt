# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_usbip
    SOURCES test_usbip.cpp
    DEPS iris::usbip
)
