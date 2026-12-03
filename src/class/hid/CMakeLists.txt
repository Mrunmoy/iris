# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_module(iris_hid
    ALIAS iris::hid
    SOURCES
        hid.cpp
        report_parser.cpp
        boot_protocol.cpp
        hid_host.cpp
    PUBLIC_DEPS iris::core iris::usb iris::device iris::host
)

iris_add_tests(hid)
