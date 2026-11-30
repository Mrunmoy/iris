# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>

cmake_minimum_required(VERSION 3.20)

project(iris
    VERSION 0.1.0
    DESCRIPTION "Native modern C++20 embedded USB host, device and OTG stack"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(IRIS_BUILD_TESTS "Build host GoogleTest unit and integration tests" ON)
option(IRIS_BUILD_EXAMPLES "Build example applications" ON)
option(IRIS_ENABLE_SANITIZERS "Enable ASan and UBSan on host builds" OFF)
option(IRIS_ENABLE_LINUX_ADAPTER "Build Linux host platform adapters" ON)
option(IRIS_ENABLE_LIBFUZZER "Build standalone libFuzzer parser target (requires Clang)" OFF)
option(IRIS_ENABLE_BENCHMARK "Fetch Google Benchmark (optional TinyUSB compare) under bench/" OFF)
option(IRIS_BUILD_USBLAB "Build UsbLab virtual devices and Linux USB/IP interop harness" ON)

set(IRIS_ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}")
list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")

include(iris)

# Tests are needed when the global switch or any per-module IRIS_BUILD_TESTS_<MODULE> is on.
set(_iris_any_tests ${IRIS_BUILD_TESTS})
get_cmake_property(_iris_vars VARIABLES)
foreach(_var IN LISTS _iris_vars)
    if(_var MATCHES "^IRIS_BUILD_TESTS_" AND ${_var})
        set(_iris_any_tests ON)
    endif()
endforeach()

if(_iris_any_tests AND NOT CMAKE_CROSSCOMPILING)
    enable_testing()
    include(GoogleTest)

    find_package(GTest QUIET)
    if(NOT GTest_FOUND)
        include(FetchContent)
        FetchContent_Declare(
            googletest
            GIT_REPOSITORY https://github.com/google/googletest.git
            GIT_TAG v1.14.0
            GIT_SHALLOW TRUE
        )
        set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
        set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
        FetchContent_MakeAvailable(googletest)
    endif()
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/CMakeLists.txt")
    add_subdirectory(src)
endif()

if(IRIS_BUILD_EXAMPLES AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/examples/CMakeLists.txt")
    add_subdirectory(examples)
endif()

if(IRIS_BUILD_USBLAB AND IRIS_ENABLE_LINUX_ADAPTER AND CMAKE_SYSTEM_NAME STREQUAL "Linux"
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/usblab/CMakeLists.txt")
    add_subdirectory(usblab)
endif()

iris_tests_enabled(conformance _conformance_tests_on)
if(_conformance_tests_on AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/conformance/CMakeLists.txt")
    add_subdirectory(tests/conformance)
endif()

iris_tests_enabled(fuzz _fuzz_tests_on)
if((_fuzz_tests_on OR (IRIS_ENABLE_LIBFUZZER AND NOT CMAKE_CROSSCOMPILING))
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/CMakeLists.txt")
    add_subdirectory(fuzz)
endif()

iris_tests_enabled(bench _bench_tests_on)
if((_bench_tests_on OR (IRIS_ENABLE_BENCHMARK AND NOT CMAKE_CROSSCOMPILING))
   AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/bench/CMakeLists.txt")
    add_subdirectory(bench)
endif()

# Static allocation verification and footprint targets for all compiled iris libraries.
get_property(_iris_libs GLOBAL PROPERTY IRIS_LIBRARY_TARGETS)
if(_iris_libs)
    set(_lib_files "")
    foreach(_lib IN LISTS _iris_libs)
        list(APPEND _lib_files "$<TARGET_FILE:${_lib}>")
    endforeach()

    set(_nm_args "")
    if(CMAKE_NM)
        list(APPEND _nm_args --nm "${CMAKE_NM}")
    endif()

    set(_size_args "")
    if(CMAKE_SIZE)
        list(APPEND _size_args --size "${CMAKE_SIZE}")
    endif()
    if(CMAKE_SYSTEM_PROCESSOR)
        list(APPEND _size_args --arch "${CMAKE_SYSTEM_PROCESSOR}")
    endif()

    if(CMAKE_CROSSCOMPILING)
        add_custom_target(iris_verify_no_alloc ALL
            COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_alloc.py" ${_nm_args} ${_lib_files}
            DEPENDS ${_iris_libs}
            COMMENT "Verifying zero dynamic allocation symbols in iris static libraries"
        )
    else()
        add_custom_target(iris_verify_no_alloc
            COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_alloc.py" ${_nm_args} ${_lib_files}
            DEPENDS ${_iris_libs}
            COMMENT "Verifying zero dynamic allocation symbols in iris static libraries"
        )
    endif()

    add_custom_target(iris_report_footprint
        COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/report_footprint.py" ${_size_args} ${_lib_files}
        DEPENDS ${_iris_libs}
        COMMENT "Reporting static code and RAM footprint for iris libraries"
    )

    if(IRIS_BUILD_TESTS AND NOT CMAKE_CROSSCOMPILING)
        add_test(
            NAME iris_no_dynamic_allocation
            COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/check_no_alloc.py" ${_nm_args} ${_lib_files}
        )
        add_test(
            NAME iris_check_no_alloc_self_test
            COMMAND python3 "${CMAKE_CURRENT_SOURCE_DIR}/tools/test_check_no_alloc.py"
        )
    endif()
endif()
