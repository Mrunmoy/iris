#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Convenience release script for Iris:
#   - Trigger a GitHub Release via GitHub Actions (workflow_dispatch)
#   - Build & package all release archives locally into dist/
#   - Inspect releases and preview the next auto-incremented SemVer tag

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

usage() {
    cat <<'EOF'
Usage: ./tools/release.sh <command> [options]

Commands:
  trigger [VERSION] [--prerelease] [--no-watch]
      Trigger the GitHub Actions Release workflow on main (auto-bumps patch if VERSION omitted).

  package [VERSION]
      Build and package all release tarballs + SHA256SUMS.txt locally into dist/
      (Linux x86_64, ARM Cortex-M4F, ARM Cortex-A9, and bare-metal ARMv7-A images).

  next-version
      Print the next auto-bumped SemVer tag based on existing git tags.

  list
      List published GitHub Releases.

  -h, --help
      Show this help message.

Examples:
  ./tools/release.sh trigger                  # Auto-bump patch version on GitHub Actions
  ./tools/release.sh trigger v0.2.0           # Publish explicit version v0.2.0
  ./tools/release.sh trigger v0.2.0-rc.1 --prerelease
  ./tools/release.sh package                  # Build release tarballs locally into dist/
EOF
}

resolve_next_version() {
    local cmake_ver
    cmake_ver="$(sed -nE 's/^[[:space:]]*VERSION[[:space:]]+([0-9]+\.[0-9]+\.[0-9]+).*/\1/p' CMakeLists.txt | head -n 1 || true)"
    if [[ -n "${cmake_ver}" ]] && ! git rev-parse -q --verify "refs/tags/v${cmake_ver}" >/dev/null; then
        echo "v${cmake_ver}"
        return
    fi
    local latest
    latest="$(git tag --list 'v[0-9]*.[0-9]*.[0-9]*' --sort=-v:refname | head -n 1 || true)"
    if [[ -z "${latest}" ]]; then
        echo "v0.1.0"
        return
    fi
    local base="${latest#v}"
    local major minor patch
    IFS='.' read -r major minor patch <<< "${base%%[-+]*}"
    echo "v${major}.${minor}.$((patch + 1))"
}

normalize_tag() {
    local raw="$1"
    [[ "${raw}" == v* ]] || raw="v${raw}"
    if ! [[ "${raw}" =~ ^v[0-9]+\.[0-9]+\.[0-9]+([-.][0-9A-Za-z.]+)?$ ]]; then
        echo "Error: invalid SemVer tag '${raw}' (expected e.g. v0.2.0 or v1.0.0-rc.1)" >&2
        exit 1
    fi
    echo "${raw}"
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

cmd_trigger() {
    if ! command -v gh >/dev/null 2>&1; then
        echo "Error: GitHub CLI (gh) is required to trigger releases." >&2
        exit 1
    fi

    local version=""
    local prerelease="false"
    local watch="true"

    while [[ $# -gt 0 ]]; do
        case "$1" in
            --prerelease) prerelease="true" ;;
            --no-watch)   watch="false" ;;
            -h|--help)    usage; exit 0 ;;
            -*)
                echo "Unknown option: $1" >&2
                exit 1
                ;;
            *)
                if [[ -n "${version}" ]]; then
                    echo "Unexpected extra argument: $1" >&2
                    exit 1
                fi
                version="$(normalize_tag "$1")"
                ;;
        esac
        shift
    done

    local gh_args=(workflow run release.yml --ref main -f "prerelease=${prerelease}")
    if [[ -n "${version}" ]]; then
        gh_args+=(-f "version=${version}")
        echo "[release] Triggering GitHub Release workflow for ${version} (prerelease=${prerelease})..."
    else
        echo "[release] Triggering GitHub Release workflow with auto-bumped version (prerelease=${prerelease})..."
    fi

    gh "${gh_args[@]}"

    if [[ "${watch}" == "true" ]]; then
        sleep 4
        local run_id
        run_id="$(gh run list --workflow release.yml --event workflow_dispatch --limit 1 --json databaseId -q '.[0].databaseId')"
        echo "[release] Watching workflow run ${run_id}..."
        gh run watch "${run_id}" --exit-status
        echo "[release] Latest releases:"
        gh release list --limit 3
    fi
}

cmd_package() {
    local tag=""
    if [[ $# -ge 1 ]]; then
        tag="$(normalize_tag "$1")"
    else
        tag="$(resolve_next_version)"
    fi

    echo "=== [release] Packaging local release artifacts for ${tag} ==="
    rm -rf dist build/release-pkg
    mkdir -p dist build/release-pkg/baremetal

    # 1. Host Linux x86_64 (MinSizeRel, no tests, no-alloc verified)
    cmake -S . -B build/release-pkg/x86_64 -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DIRIS_BUILD_TESTS=OFF
    cmake --build build/release-pkg/x86_64 -j
    cmake --build build/release-pkg/x86_64 --target iris_verify_no_alloc
    cmake --build build/release-pkg/x86_64 --target iris_report_footprint | tee build/release-pkg/footprint-x86_64.md

    # 2. ARM Cortex-M4F, ARM Cortex-A9, and bare-metal ARMv7-A images
    run_in_arm_env '
        for preset in arm-cortex-m4 arm-cortex-a9; do
            cmake --preset "${preset}"
            cmake --build --preset "${preset}" -j
            cmake --build --preset "${preset}" --target iris_verify_no_alloc
            cmake --build --preset "${preset}" --target iris_report_footprint | tee "build/release-pkg/footprint-${preset}.md"
        done

        COMMON_CFLAGS=(
            -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard
            -std=c++20 -Os -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics
            -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror
            -Isrc/core/include -Isrc/usb/include -Isrc/pal/include -Isrc/device/include
            -Isrc/host/include -Isrc/bridge/include -Isrc/drivers/dwc2/include
            -Isrc/drivers/chipidea/include -Isrc/drivers/xhci/include
            -Isrc/class/msc/include -Isrc/class/hid/include
            -Isrc/class/cdc/include -Isrc/class/rndis/include
        )
        COMMON_LIBS=(
            build/arm-a9/src/host/libiris_host.a
            build/arm-a9/src/class/msc/libiris_msc.a
            build/arm-a9/src/class/hid/libiris_hid.a
            build/arm-a9/src/class/cdc/libiris_cdc.a
            build/arm-a9/src/class/rndis/libiris_rndis.a
            build/arm-a9/src/usb/libiris_usb.a
        )

        arm-none-eabi-gcc -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard -c \
            tests/qemu/raspi2b_dwc2/start.S -o build/release-pkg/baremetal/raspi_start.o
        arm-none-eabi-g++ "${COMMON_CFLAGS[@]}" -c \
            tests/qemu/raspi2b_dwc2/main.cpp -o build/release-pkg/baremetal/raspi_main.o
        arm-none-eabi-g++ -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard \
            -nostdlib -fno-exceptions -fno-rtti -T tests/qemu/raspi2b_dwc2/linker.ld -Wl,--gc-sections \
            build/release-pkg/baremetal/raspi_start.o build/release-pkg/baremetal/raspi_main.o \
            -Wl,--start-group build/arm-a9/src/drivers/dwc2/libiris_dwc2.a "${COMMON_LIBS[@]}" -Wl,--end-group \
            -lc_nano -lgcc -o build/release-pkg/baremetal/iris_raspi2b.elf
        arm-none-eabi-objcopy -O binary build/release-pkg/baremetal/iris_raspi2b.elf build/release-pkg/baremetal/kernel7.img

        arm-none-eabi-gcc -mcpu=cortex-a9 -mfpu=vfpv3 -mfloat-abi=hard -c \
            tests/qemu/zynq_chipidea/start.S -o build/release-pkg/baremetal/zynq_start.o
        arm-none-eabi-g++ "${COMMON_CFLAGS[@]}" -mcpu=cortex-a9 -c \
            tests/qemu/zynq_chipidea/main.cpp -o build/release-pkg/baremetal/zynq_main.o
        arm-none-eabi-g++ -mcpu=cortex-a9 -mfpu=vfpv3 -mfloat-abi=hard \
            -nostdlib -fno-exceptions -fno-rtti -T tests/qemu/zynq_chipidea/linker.ld -Wl,--gc-sections \
            build/release-pkg/baremetal/zynq_start.o build/release-pkg/baremetal/zynq_main.o \
            -Wl,--start-group build/arm-a9/src/drivers/chipidea/libiris_chipidea.a "${COMMON_LIBS[@]}" -Wl,--end-group \
            -lc_nano -lgcc -o build/release-pkg/baremetal/iris_zynq.elf
    '

    stage_headers() {
        local dest="$1"
        mkdir -p "${dest}/include"
        while IFS= read -r inc; do
            cp -a "${inc}/." "${dest}/include/"
        done < <(find src -type d -name include | sort)
    }

    local pkg_x86="iris-${tag}-linux-x86_64"
    mkdir -p "dist/${pkg_x86}/lib" "dist/${pkg_x86}/bin"
    find build/release-pkg/x86_64/src -name 'libiris_*.a' -exec cp {} "dist/${pkg_x86}/lib/" \;
    cp build/release-pkg/x86_64/usblab/iris_usblab_server "dist/${pkg_x86}/bin/"
    stage_headers "dist/${pkg_x86}"
    cp LICENSE README.md build/release-pkg/footprint-x86_64.md "dist/${pkg_x86}/"
    tar -C dist -czf "dist/${pkg_x86}.tar.gz" "${pkg_x86}"
    rm -rf "dist/${pkg_x86}"

    local pkg_m4="iris-${tag}-arm-cortex-m4"
    mkdir -p "dist/${pkg_m4}/lib"
    find build/arm-m4/src -name 'libiris_*.a' -exec cp {} "dist/${pkg_m4}/lib/" \;
    stage_headers "dist/${pkg_m4}"
    cp LICENSE README.md build/release-pkg/footprint-arm-cortex-m4.md "dist/${pkg_m4}/"
    tar -C dist -czf "dist/${pkg_m4}.tar.gz" "${pkg_m4}"
    rm -rf "dist/${pkg_m4}"

    local pkg_a9="iris-${tag}-arm-cortex-a9"
    mkdir -p "dist/${pkg_a9}/lib"
    find build/arm-a9/src -name 'libiris_*.a' -exec cp {} "dist/${pkg_a9}/lib/" \;
    stage_headers "dist/${pkg_a9}"
    cp LICENSE README.md build/release-pkg/footprint-arm-cortex-a9.md "dist/${pkg_a9}/"
    tar -C dist -czf "dist/${pkg_a9}.tar.gz" "${pkg_a9}"
    rm -rf "dist/${pkg_a9}"

    local pkg_bm="iris-${tag}-arm-baremetal-images"
    mkdir -p "dist/${pkg_bm}"
    cp build/release-pkg/baremetal/kernel7.img build/release-pkg/baremetal/iris_raspi2b.elf \
       build/release-pkg/baremetal/iris_zynq.elf LICENSE README.md "dist/${pkg_bm}/"
    tar -C dist -czf "dist/${pkg_bm}.tar.gz" "${pkg_bm}"
    rm -rf "dist/${pkg_bm}"

    (cd dist && sha256sum *.tar.gz > SHA256SUMS.txt)
    echo ""
    echo "=== [release] Packaged artifacts in dist/ ==="
    ls -lh dist/
    cat dist/SHA256SUMS.txt
}

CMD="${1:-}"
if [[ -z "${CMD}" ]]; then
    usage
    exit 0
fi
shift

case "${CMD}" in
    trigger)      cmd_trigger "$@" ;;
    package)      cmd_package "$@" ;;
    next-version) resolve_next_version ;;
    list)         gh release list ;;
    -h|--help)    usage ;;
    *)
        echo "Unknown command: ${CMD}" >&2
        usage >&2
        exit 1
        ;;
esac
