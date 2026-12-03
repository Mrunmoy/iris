# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_composite
    ALIAS iris::composite
    SOURCES
        builder.cpp
        provider.cpp
    PUBLIC_DEPS iris::core iris::usb iris::pal iris::device
)

iris_add_tests(composite)
