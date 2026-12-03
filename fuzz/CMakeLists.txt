# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Parser fuzz harnesses. Host-debug always builds deterministic smoke runners that
# exercise LLVMFuzzerTestOneInput with fixed corpora. When IRIS_ENABLE_LIBFUZZER is
# ON and the compiler is Clang, also build standalone libFuzzer binaries.

set(_iris_fuzz_harnesses fuzz_setup_packet fuzz_descriptors fuzz_bot_cbw
    fuzz_ncm_ntb fuzz_rndis fuzz_hid_report fuzz_uac_uvc fuzz_usbip)

# harness -> public dependency
set(_fuzz_setup_packet_deps iris::usb)
set(_fuzz_descriptors_deps iris::usb)
set(_fuzz_bot_cbw_deps iris::msc)

set(_fuzz_ncm_ntb_deps iris::cdc)
set(_fuzz_rndis_deps iris::rndis)
set(_fuzz_hid_report_deps iris::hid)
set(_fuzz_uac_uvc_deps iris::uac iris::uvc)
set(_fuzz_usbip_deps iris::usbip)

# Instrument the parser libraries and their Iris dependencies, not only harnesses.
# Propagate the sanitizer runtime to every consumer of these shared build targets.
function(iris_instrument_fuzz_library target)
    if(NOT TARGET "${target}" OR NOT target MATCHES "^iris")
        return()
    endif()
    get_target_property(real "${target}" ALIASED_TARGET)
    if(real)
        set(target "${real}")
    endif()
    get_target_property(done "${target}" IRIS_FUZZ_INSTRUMENTED)
    if(done)
        return()
    endif()
    set_property(TARGET "${target}" PROPERTY IRIS_FUZZ_INSTRUMENTED TRUE)
    get_target_property(kind "${target}" TYPE)
    if(NOT kind STREQUAL "INTERFACE_LIBRARY")
        target_compile_options("${target}" PRIVATE
            -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize=vptr
            -fno-omit-frame-pointer)
        target_link_options("${target}" INTERFACE
            -fsanitize=fuzzer-no-link,address,undefined -fno-sanitize=vptr)
    endif()
    get_target_property(deps "${target}" INTERFACE_LINK_LIBRARIES)
    foreach(dep IN LISTS deps)
        iris_instrument_fuzz_library("${dep}")
    endforeach()
endfunction()

foreach(_harness IN LISTS _iris_fuzz_harnesses)
    set(_deps ${_${_harness}_deps})

    # Deterministic smoke runner for CI / host-debug (no libFuzzer required).
    add_executable(${_harness}_smoke
        ${_harness}.cpp
        fuzz_smoke_main.cpp
    )
    target_compile_features(${_harness}_smoke PRIVATE cxx_std_20)
    iris_apply_warnings(${_harness}_smoke)
    if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
        target_compile_options(${_harness}_smoke PRIVATE
            -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
        target_link_options(${_harness}_smoke PRIVATE
            -fsanitize=address,undefined -fno-sanitize=vptr)
    endif()
    target_compile_definitions(${_harness}_smoke PRIVATE
        IRIS_FUZZ_SMOKE=1
        IRIS_FUZZ_HARNESS_NAME="${_harness}"
    )
    target_link_libraries(${_harness}_smoke PRIVATE ${_deps})
    target_include_directories(${_harness}_smoke PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")

    add_test(NAME ${_harness}_smoke COMMAND ${_harness}_smoke)
    set_tests_properties(${_harness}_smoke PROPERTIES LABELS "fuzz")

    if(IRIS_ENABLE_LIBFUZZER AND CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        foreach(dep IN LISTS _deps)
            iris_instrument_fuzz_library("${dep}")
        endforeach()
        add_executable(${_harness} ${_harness}.cpp)
        target_compile_features(${_harness} PRIVATE cxx_std_20)
        iris_apply_warnings(${_harness})
        target_compile_options(${_harness} PRIVATE
            -fsanitize=fuzzer,address,undefined -fno-sanitize=vptr
            -fno-omit-frame-pointer
        )
        target_link_options(${_harness} PRIVATE -fsanitize=fuzzer,address,undefined -fno-sanitize=vptr)
        target_link_libraries(${_harness} PRIVATE ${_deps})
        target_include_directories(${_harness} PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}")
    endif()
endforeach()
