# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

cmake_minimum_required(VERSION 3.20)
project(iris_stm32f407_threadx_qual LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(IRIS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
get_filename_component(F407_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
get_filename_component(RTOS_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/../common" ABSOLUTE)

set(THREADX_ROOT "/home/mrumoy/sandbox/embedded/rtos/threadx" CACHE PATH
    "Path to Eclipse ThreadX source tree")

if(NOT EXISTS "${THREADX_ROOT}/common/inc/tx_api.h")
    message(FATAL_ERROR "Eclipse ThreadX not found at THREADX_ROOT=${THREADX_ROOT}")
endif()

# Import Iris libraries without host tests/examples/fuzz/bench.
set(IRIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_FUZZ OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_BENCH OFF CACHE BOOL "" FORCE)
add_subdirectory("${IRIS_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/iris")

file(GLOB THREADX_COMMON_SRCS "${THREADX_ROOT}/common/src/*.c")
file(GLOB THREADX_PORT_ASM_SRCS "${THREADX_ROOT}/ports/cortex_m4/gnu/src/*.S")

add_library(threadx_cortex_m4 STATIC
    ${THREADX_COMMON_SRCS}
    ${THREADX_PORT_ASM_SRCS}
)
target_include_directories(threadx_cortex_m4 PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${THREADX_ROOT}/common/inc"
    "${THREADX_ROOT}/ports/cortex_m4/gnu/inc"
)
target_compile_definitions(threadx_cortex_m4 PUBLIC
    TX_INCLUDE_USER_DEFINE_FILE
    TX_SINGLE_MODE_NON_SECURE=1
)
target_compile_options(threadx_cortex_m4 PRIVATE
    -Os
    $<$<COMPILE_LANGUAGE:ASM>:-mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard>
    $<$<COMPILE_LANGUAGE:C>:-Wno-conversion -Wno-sign-conversion -Wno-unused-parameter -Wno-shadow>
)

add_executable(iris_stm32f407_threadx_qual.elf
    "${RTOS_COMMON}/rtos_startup_stm32f407.cpp"
    "${RTOS_COMMON}/rtos_bsp.cpp"
    tx_initialize_low_level.S
    main.cpp
)
target_include_directories(iris_stm32f407_threadx_qual.elf PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${RTOS_COMMON}"
)
target_include_directories(iris_stm32f407_threadx_qual.elf SYSTEM PRIVATE
    "${THREADX_ROOT}/common/inc"
    "${THREADX_ROOT}/ports/cortex_m4/gnu/inc"
)
target_compile_definitions(iris_stm32f407_threadx_qual.elf PRIVATE
    TX_INCLUDE_USER_DEFINE_FILE
    TX_SINGLE_MODE_NON_SECURE=1
)
target_compile_options(iris_stm32f407_threadx_qual.elf PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:-Os -Wall -Wextra -Werror -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-use-cxa-atexit -ffunction-sections -fdata-sections>
    $<$<COMPILE_LANGUAGE:C>:-Os -Wall -Wextra -Werror -ffunction-sections -fdata-sections>
    $<$<COMPILE_LANGUAGE:ASM>:-Os -mcpu=cortex-m4 -mthumb -mfpu=fpv4-sp-d16 -mfloat-abi=hard>
)
target_link_libraries(iris_stm32f407_threadx_qual.elf PRIVATE
    threadx_cortex_m4
    iris_dwc2
    iris_device
    iris_usb
    iris_cdc
)
target_link_options(iris_stm32f407_threadx_qual.elf PRIVATE
    -T "${F407_ROOT}/stm32f407zg.ld"
    -nostartfiles
    -specs=nosys.specs
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/iris_stm32f407_threadx_qual.map
)
set_target_properties(iris_stm32f407_threadx_qual.elf PROPERTIES
    LINK_DEPENDS "${F407_ROOT}/stm32f407zg.ld"
)

add_custom_command(TARGET iris_stm32f407_threadx_qual.elf POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:iris_stm32f407_threadx_qual.elf>
    COMMENT "STM32F407 ThreadX qualification firmware footprint:"
)
