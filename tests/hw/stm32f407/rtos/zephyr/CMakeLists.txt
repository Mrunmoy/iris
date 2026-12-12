# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Physical STM32F407ZGT6 (FK407M2-ZGT6) Zephyr RTOS USB CDC ACM qualification application.
# Links Iris DWC2 DCD + Device Stack + CDC ACM against the Zephyr kernel with
# Zephyr's own USB stack disabled so Iris exclusively owns OTG_FS @ 0x50000000.

cmake_minimum_required(VERSION 3.20)
find_package(Zephyr REQUIRED HINTS $ENV{ZEPHYR_BASE})
project(iris_stm32f407_zephyr_qual LANGUAGES C CXX)

get_filename_component(IRIS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
get_filename_component(RTOS_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/../common" ABSOLUTE)

set(IRIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_FUZZ OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_BENCH OFF CACHE BOOL "" FORCE)
add_subdirectory("${IRIS_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/iris")

foreach(iris_tgt IN ITEMS iris_usb iris_device iris_dwc2 iris_cdc)
    target_link_libraries(${iris_tgt} PRIVATE zephyr_interface)
endforeach()

target_include_directories(app PRIVATE
    "${RTOS_COMMON}"
)

target_sources(app PRIVATE
    src/main.cpp
)

target_link_libraries(app PRIVATE
    iris_dwc2
    iris_device
    iris_usb
    iris_cdc
)
