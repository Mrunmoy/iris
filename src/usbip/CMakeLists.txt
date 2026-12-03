# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_usbip
    ALIAS iris::usbip
    SOURCES
        usbip_codec.cpp
        usbip_server.cpp
    PUBLIC_DEPS iris::core
)

iris_add_tests(usbip)
