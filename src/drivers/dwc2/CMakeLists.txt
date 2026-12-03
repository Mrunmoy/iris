# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_dwc2
    ALIAS iris::dwc2
    SOURCES
        dwc2_host_channel.cpp
        dwc2_hcd.cpp
        dwc2_dcd.cpp
    PUBLIC_DEPS iris::core iris::usb iris::pal
)

iris_add_tests(dwc2)
