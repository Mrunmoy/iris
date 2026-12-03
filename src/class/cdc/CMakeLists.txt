# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_cdc
    ALIAS iris::cdc
    SOURCES
        descriptors.cpp
        acm.cpp
        ecm.cpp
        ncm.cpp
        eem.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::bridge
)

iris_add_tests(cdc)
