# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_otg
    ALIAS iris::otg
    SOURCES
        otg_descriptor.cpp
        otg_fsm.cpp
    PUBLIC_DEPS iris::core iris::usb
)

iris_add_tests(otg)
