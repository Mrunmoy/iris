# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_rndis
    ALIAS iris::rndis
    SOURCES
        rndis.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::bridge
)

iris_add_tests(rndis)
