# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

cmake_minimum_required(VERSION 3.20)
project(iris_stm32f407_qual LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Import Iris libraries from repository root without building host tests/examples.
set(IRIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_FUZZ OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_BENCH OFF CACHE BOOL "" FORCE)
add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../.." "${CMAKE_CURRENT_BINARY_DIR}/iris")

add_executable(iris_stm32f407_qual.elf
    startup_stm32f407.cpp
    bsp.cpp
    profiles.cpp
    main.cpp
)

target_compile_options(iris_stm32f407_qual.elf PRIVATE
    -Os
    -Wall
    -Wextra
    -Werror
    -fno-exceptions
    -fno-rtti
    -fno-threadsafe-statics
    -fno-use-cxa-atexit
    -ffunction-sections
    -fdata-sections
)

target_link_libraries(iris_stm32f407_qual.elf PRIVATE
    iris_dwc2
    iris_device
    iris_usb
    iris_composite
    iris_cdc
    iris_msc
    iris_hid
    iris_rndis
    iris_uac
    iris_uvc
    iris_dfu
)

target_link_options(iris_stm32f407_qual.elf PRIVATE
    -T "${CMAKE_CURRENT_SOURCE_DIR}/stm32f407zg.ld"
    -nostartfiles
    -specs=nosys.specs
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/iris_stm32f407_qual.map
)

add_custom_command(TARGET iris_stm32f407_qual.elf POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:iris_stm32f407_qual.elf>
    COMMENT "STM32F407 qualification firmware footprint:"
)
