# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

cmake_minimum_required(VERSION 3.20)
project(iris_stm32f407_freertos_qual LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

get_filename_component(IRIS_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)
get_filename_component(F407_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/../.." ABSOLUTE)
get_filename_component(RTOS_COMMON "${CMAKE_CURRENT_SOURCE_DIR}/../common" ABSOLUTE)

set(FREERTOS_KERNEL_DIR
    "/home/mrumoy/sandbox/embedded/stm32f407-threadx/targets/freertos/Middlewares/Third_Party/FreeRTOS/Source"
    CACHE PATH "Path to FreeRTOS kernel Source directory"
)

if(NOT EXISTS "${FREERTOS_KERNEL_DIR}/tasks.c" OR
   NOT EXISTS "${FREERTOS_KERNEL_DIR}/portable/GCC/ARM_CM4F/port.c")
    message(FATAL_ERROR "FreeRTOS ARM_CM4F kernel sources not found at: ${FREERTOS_KERNEL_DIR}")
endif()

# Import Iris libraries without host tests/examples/fuzz/bench.
set(IRIS_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_FUZZ OFF CACHE BOOL "" FORCE)
set(IRIS_BUILD_BENCH OFF CACHE BOOL "" FORCE)
add_subdirectory("${IRIS_ROOT}" "${CMAKE_CURRENT_BINARY_DIR}/iris")

add_library(freertos_kernel STATIC
    "${FREERTOS_KERNEL_DIR}/list.c"
    "${FREERTOS_KERNEL_DIR}/queue.c"
    "${FREERTOS_KERNEL_DIR}/tasks.c"
    "${FREERTOS_KERNEL_DIR}/portable/GCC/ARM_CM4F/port.c"
)
target_include_directories(freertos_kernel PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${FREERTOS_KERNEL_DIR}/include"
    "${FREERTOS_KERNEL_DIR}/portable/GCC/ARM_CM4F"
)
target_compile_options(freertos_kernel PRIVATE
    -Os
    -Wall
    -Wextra
    -Wno-conversion
    -Wno-sign-conversion
    -Wno-shadow
    -Wno-unused-parameter
)

add_executable(iris_stm32f407_freertos_qual.elf
    "${RTOS_COMMON}/rtos_startup_stm32f407.cpp"
    "${RTOS_COMMON}/rtos_bsp.cpp"
    main.cpp
)
target_include_directories(iris_stm32f407_freertos_qual.elf PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}"
    "${RTOS_COMMON}"
)
target_include_directories(iris_stm32f407_freertos_qual.elf SYSTEM PRIVATE
    "${FREERTOS_KERNEL_DIR}/include"
    "${FREERTOS_KERNEL_DIR}/portable/GCC/ARM_CM4F"
)
target_compile_options(iris_stm32f407_freertos_qual.elf PRIVATE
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
target_link_libraries(iris_stm32f407_freertos_qual.elf PRIVATE
    freertos_kernel
    iris_dwc2
    iris_device
    iris_usb
    iris_cdc
)
target_link_options(iris_stm32f407_freertos_qual.elf PRIVATE
    -T "${F407_ROOT}/stm32f407zg.ld"
    -nostartfiles
    -specs=nosys.specs
    -Wl,--gc-sections
    -Wl,-Map=${CMAKE_CURRENT_BINARY_DIR}/iris_stm32f407_freertos_qual.map
)
set_target_properties(iris_stm32f407_freertos_qual.elf PROPERTIES
    LINK_DEPENDS "${F407_ROOT}/stm32f407zg.ld"
)

add_custom_command(TARGET iris_stm32f407_freertos_qual.elf POST_BUILD
    COMMAND ${CMAKE_SIZE} $<TARGET_FILE:iris_stm32f407_freertos_qual.elf>
    COMMENT "STM32F407 FreeRTOS qualification firmware footprint:"
)
