#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Convenience build, test, format, and verification runner for Iris.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

usage() {
    cat <<'EOF'
Usage: ./tools/build.sh [command]

Commands:
  all (default)   Run static checks, host-debug, host-sanitizers, MinSizeRel no-alloc, and ARM builds
  debug           Configure, build, and test host-debug preset
  sanitizers      Configure, build, and test host-sanitizers preset (ASan + UBSan)
  release         Build MinSizeRel (-DIRIS_BUILD_TESTS=OFF), verify no-alloc, report footprint
  arm             Cross-compile arm-cortex-m4 & arm-cortex-a9, verify no-alloc, report footprint
  examples        Build and run all 10 runnable examples under examples/
  fuzz            Build all 8 Clang libFuzzer targets (build/clang-fuzz)
  qemu-arm        Run bare-metal ARMv7-A QEMU silicon tests (raspi2b DWC2 + Zynq ChipIdea)
  qemu-linux      Run unprivileged Linux 6.6.68 USB/IP tests in QEMU/KVM
  format          Verify clang-format and static hygiene (no relative includes or (void) casts)
  format-fix      Format all project C++ sources in place with clang-format
  clean           Remove build/ and dist/ directories
  -h, --help      Show this help message
EOF
}

run_in_arm_env() {
    if command -v arm-none-eabi-g++ >/dev/null 2>&1; then
        bash -euo pipefail -c "$1"
    elif command -v nix >/dev/null 2>&1; then
        nix develop .#arm --command bash -euo pipefail -c "$1"
    else
        echo "Error: arm-none-eabi-g++ not found and nix is unavailable." >&2
        exit 1
    fi
}

run_with_clang() {
    if command -v clang++ >/dev/null 2>&1 && clang++ --version | grep -q clang; then
        bash -euo pipefail -c "$1"
    elif command -v nix >/dev/null 2>&1; then
        nix develop --command bash -euo pipefail -c "$1"
    else
        echo "Error: clang++ not found and nix is unavailable." >&2
        exit 1
    fi
}

collect_cpp_files() {
    local dirs=("src")
    for d in examples fuzz bench benchmarks usblab tests; do
        [[ -d "$d" ]] && dirs+=("$d")
    done
    find "${dirs[@]}" -type f \( -name "*.hpp" -o -name "*.cpp" \) | sort
}

cmd_format() {
    echo "=== [build] Checking clang-format and static hygiene ==="
    local fmt_cmd="clang-format"
    if command -v nix >/dev/null 2>&1; then
        nix develop --command bash -euo pipefail -c '
            DIRS="src"
            for d in examples fuzz bench benchmarks usblab tests; do [ -d "$d" ] && DIRS="$DIRS $d"; done
            find $DIRS -type f \( -name "*.hpp" -o -name "*.cpp" \) -exec clang-format --dry-run --Werror {} +
        '
    else
        collect_cpp_files | xargs "${fmt_cmd}" --dry-run --Werror
    fi
    ! grep -rn '#include.*\.\.' src/ examples/ fuzz/ bench/ usblab/ tests/
    ! grep -rn '(void)' src/ examples/ fuzz/ bench/ usblab/ tests/
    echo "[build] Static hygiene passed."
}

cmd_format_fix() {
    echo "=== [build] Formatting C++ sources in place ==="
    if command -v nix >/dev/null 2>&1; then
        nix develop --command bash -euo pipefail -c '
            DIRS="src"
            for d in examples fuzz bench benchmarks usblab tests; do [ -d "$d" ] && DIRS="$DIRS $d"; done
            find $DIRS -type f \( -name "*.hpp" -o -name "*.cpp" \) -exec clang-format -i {} +
        '
    else
        collect_cpp_files | xargs clang-format -i
    fi
    echo "[build] Formatting complete."
}

cmd_debug() {
    echo "=== [build] host-debug ==="
    cmake --preset host-debug
    cmake --build --preset host-debug -j
    ctest --preset host-debug --output-on-failure
}

cmd_sanitizers() {
    echo "=== [build] host-sanitizers (ASan + UBSan) ==="
    cmake --preset host-sanitizers
    cmake --build --preset host-sanitizers -j
    ctest --preset host-sanitizers --output-on-failure
}

cmd_release() {
    echo "=== [build] MinSizeRel (no tests) + no-alloc + footprint ==="
    cmake -S . -B build/no-tests -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DIRIS_BUILD_TESTS=OFF
    cmake --build build/no-tests -j
    cmake --build build/no-tests --target iris_verify_no_alloc iris_report_footprint
}

cmd_arm() {
    echo "=== [build] ARM Cortex-M4F & Cortex-A9 + no-alloc + footprint ==="
    run_in_arm_env '
        for preset in arm-cortex-m4 arm-cortex-a9; do
            echo "--- preset: ${preset} ---"
            cmake --preset "${preset}"
            cmake --build --preset "${preset}" -j
            cmake --build --preset "${preset}" --target iris_verify_no_alloc iris_report_footprint
        done
    '
}

cmd_examples() {
    echo "=== [build] Building and running all examples ==="
    cmake --preset host-debug
    cmake --build --preset host-debug -j
    ctest --preset host-debug -L examples --output-on-failure -V
}

cmd_fuzz() {
    echo "=== [build] Clang libFuzzer targets ==="
    run_with_clang '
        cmake -S . -B build/clang-fuzz -G Ninja -DCMAKE_CXX_COMPILER=clang++ \
            -DCMAKE_BUILD_TYPE=Debug -DIRIS_BUILD_TESTS=ON -DIRIS_ENABLE_LIBFUZZER=ON
        cmake --build build/clang-fuzz -j \
            --target fuzz_setup_packet fuzz_descriptors fuzz_bot_cbw fuzz_ncm_ntb \
                     fuzz_rndis fuzz_hid_report fuzz_uac_uvc fuzz_usbip
    '
}

cmd_qemu_arm() {
    ./tools/run_qemu_arm_hw_tests.sh
}

cmd_qemu_linux() {
    if [[ ! -x build/host-debug/usblab/iris_usblab_server ]]; then
        cmake --preset host-debug
        cmake --build build/host-debug --target iris_usblab_server -j
    fi
    ./tools/run_linux_usbip_qemu.sh
}

cmd_clean() {
    echo "=== [build] Cleaning build/ and dist/ ==="
    rm -rf build dist
}

CMD="${1:-all}"
case "${CMD}" in
    all|ci)
        cmd_debug
        cmd_sanitizers
        cmd_release
        cmd_arm
        ;;
    debug)      cmd_debug ;;
    sanitizers) cmd_sanitizers ;;
    release)    cmd_release ;;
    arm)        cmd_arm ;;
    examples)   cmd_examples ;;
    fuzz)       cmd_fuzz ;;
    qemu-arm)   cmd_qemu_arm ;;
    qemu-linux) cmd_qemu_linux ;;
    format)     cmd_format ;;
    format-fix) cmd_format_fix ;;
    clean)      cmd_clean ;;
    -h|--help)  usage ;;
    *)
        echo "Unknown command: ${CMD}" >&2
        usage >&2
        exit 1
        ;;
esac
