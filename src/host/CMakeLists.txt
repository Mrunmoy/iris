# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_host
    ALIAS iris::host
    SOURCES
        bandwidth_scheduler.cpp
        hub.cpp
        hub_host.cpp
        host_stack.cpp
    PUBLIC_DEPS iris::core iris::usb iris::pal iris::xhci
)

iris_add_tests(host)
