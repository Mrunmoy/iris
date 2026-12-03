# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

iris_add_test_executable(test_hid
    SOURCES test_hid.cpp
    DEPS iris::hid
)

iris_add_test_executable(test_hid_report_parser
    SOURCES test_hid_report_parser.cpp
    DEPS iris::hid
)

iris_add_test_executable(test_hid_usage_tables
    SOURCES test_hid_usage_tables.cpp
    DEPS iris::hid
)

iris_add_test_executable(test_hid_host_integration
    SOURCES test_hid_host_integration.cpp
    DEPS iris::hid iris::host iris::device
)
