# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_uvc
    ALIAS iris::uvc
    SOURCES
        descriptors.cpp
        uvc_stream.cpp
        payload.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device
)

iris_add_tests(uvc)
