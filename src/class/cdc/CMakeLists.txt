# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_cdc
    ALIAS iris::cdc
    SOURCES
        host_transport.cpp
        acm_host.cpp
        ecm_host.cpp
        ncm_host.cpp
        descriptors.cpp
        acm.cpp
        ecm.cpp
        ncm.cpp
        eem.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::bridge iris::host
)

iris_add_tests(cdc)
