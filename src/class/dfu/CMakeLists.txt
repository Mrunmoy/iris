# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_dfu
    ALIAS iris::dfu
    SOURCES
        dfu.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device
)

iris_add_tests(dfu)
