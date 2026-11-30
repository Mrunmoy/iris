# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Offline Iris codec benches (always available when this directory is added).
# Optional Google Benchmark + TinyUSB comparison when IRIS_ENABLE_BENCHMARK=ON
# and network/FetchContent succeeds. See bench/README.md.

# ── Iris-only offline smoke benches (no external deps) ────────
add_executable(bench_iris_codecs_smoke bench_iris_codecs_smoke.cpp)
target_compile_features(bench_iris_codecs_smoke PRIVATE cxx_std_20)
iris_apply_warnings(bench_iris_codecs_smoke)
if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    target_compile_options(bench_iris_codecs_smoke PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
    target_link_options(bench_iris_codecs_smoke PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr)
endif()
target_link_libraries(bench_iris_codecs_smoke PRIVATE iris::usb iris::msc)
add_test(NAME bench_iris_codecs_smoke COMMAND bench_iris_codecs_smoke)
set_tests_properties(bench_iris_codecs_smoke PROPERTIES LABELS "bench")

if(NOT IRIS_ENABLE_BENCHMARK)
    return()
endif()

include(FetchContent)

set(BENCHMARK_ENABLE_TESTING OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_GTEST_TESTS OFF CACHE BOOL "" FORCE)
set(BENCHMARK_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

FetchContent_Declare(
    googlebenchmark
    GIT_REPOSITORY https://github.com/google/benchmark.git
    GIT_TAG v1.8.3
    GIT_SHALLOW TRUE
)

# MakeAvailable fails the configure if git is unreachable; callers who set
# IRIS_ENABLE_BENCHMARK are expected to have network (or a warm FetchContent cache).
FetchContent_MakeAvailable(googlebenchmark)

add_executable(bench_iris_codecs bench_iris_codecs.cpp)
target_compile_features(bench_iris_codecs PRIVATE cxx_std_20)
iris_apply_warnings(bench_iris_codecs)
if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    target_compile_options(bench_iris_codecs PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
    target_link_options(bench_iris_codecs PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr)
endif()
target_link_libraries(bench_iris_codecs PRIVATE iris::usb iris::msc benchmark::benchmark)
add_test(NAME bench_iris_codecs COMMAND bench_iris_codecs --benchmark_min_time=0.01s)
set_tests_properties(bench_iris_codecs PROPERTIES LABELS "bench")

option(IRIS_BENCHMARK_TINYUSB "Fetch TinyUSB for descriptor/setup comparison benches" OFF)
if(IRIS_BENCHMARK_TINYUSB)
    FetchContent_Declare(
        tinyusb
        GIT_REPOSITORY https://github.com/hathach/tinyusb.git
        GIT_TAG 0.17.0
        GIT_SHALLOW TRUE
    )
    FetchContent_GetProperties(tinyusb)
    if(NOT tinyusb_POPULATED)
        FetchContent_Populate(tinyusb)
    endif()
endif()

# Comparison target always uses the offline stub helpers; when TinyUSB headers are
# present they can be swapped in behind IRIS_HAS_TINYUSB later.
add_executable(bench_tinyusb_compare bench_tinyusb_compare.cpp)
target_compile_features(bench_tinyusb_compare PRIVATE cxx_std_20)
iris_apply_warnings(bench_tinyusb_compare)
if(IRIS_ENABLE_SANITIZERS AND NOT CMAKE_CROSSCOMPILING)
    target_compile_options(bench_tinyusb_compare PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr -fno-omit-frame-pointer)
    target_link_options(bench_tinyusb_compare PRIVATE
        -fsanitize=address,undefined -fno-sanitize=vptr)
endif()
target_include_directories(bench_tinyusb_compare PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/tinyusb_stub"
)
if(DEFINED tinyusb_SOURCE_DIR AND EXISTS "${tinyusb_SOURCE_DIR}/src")
    target_include_directories(bench_tinyusb_compare PRIVATE "${tinyusb_SOURCE_DIR}/src")
    target_compile_definitions(bench_tinyusb_compare PRIVATE IRIS_HAS_TINYUSB=1)
endif()
target_link_libraries(bench_tinyusb_compare PRIVATE iris::usb benchmark::benchmark)
add_test(NAME bench_tinyusb_compare COMMAND bench_tinyusb_compare --benchmark_min_time=0.01s)
set_tests_properties(bench_tinyusb_compare PROPERTIES LABELS "bench")
