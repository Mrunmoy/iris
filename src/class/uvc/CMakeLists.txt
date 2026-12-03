# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_uvc
    ALIAS iris::uvc
    SOURCES
        descriptors.cpp
        uvc_stream.cpp
        payload.cpp
        uvc_device.cpp
        uvc_host.cpp
    PUBLIC_DEPS iris::core iris::usb iris::pal iris::device iris::host
)

iris_add_tests(uvc)
