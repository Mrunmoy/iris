#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# End-to-end bare-metal ARMv7-A silicon validation in qemu-system-arm:
#   1. QEMU raspi2b (Synopsys DWC2 OTG @ 0x3F980000) with usb-hub + usb-storage /
#      usb-kbd / usb-mouse / usb-net (RNDIS).
#   2. QEMU xilinx-zynq-a9 (ChipIdea EHCI @ 0xE0002000) with High-Speed usb-storage.
#
# Zero sudo, zero host kernel changes. Produces bootable kernel7.img for physical Pi 2B too.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
ARM_BUILD="${ROOT_DIR}/build/arm-a9"
RASPI_OUT="${ROOT_DIR}/build/qemu-raspi2b"
ZYNQ_OUT="${ROOT_DIR}/build/qemu-zynq"

echo "[qemu-arm] Resolving QEMU 8.2.7 from Nix..."
QEMU_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#qemu)"
QEMU_ARM="${QEMU_PKG}/bin/qemu-system-arm"

mkdir -p "${RASPI_OUT}" "${ZYNQ_OUT}"

echo "[qemu-arm] Building Iris ARMv7-A static libraries + bare-metal harnesses..."
nix develop .#arm --command bash -euo pipefail -c "
    cmake --preset arm-cortex-a9
    cmake --build --preset arm-cortex-a9 -j

    COMMON_CFLAGS=(
        -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard
        -std=c++20 -Os -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics
        -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror
        -I${ROOT_DIR}/src/core/include
        -I${ROOT_DIR}/src/usb/include
        -I${ROOT_DIR}/src/pal/include
        -I${ROOT_DIR}/src/device/include
        -I${ROOT_DIR}/src/host/include
        -I${ROOT_DIR}/src/bridge/include
        -I${ROOT_DIR}/src/drivers/dwc2/include
        -I${ROOT_DIR}/src/drivers/chipidea/include
        -I${ROOT_DIR}/src/drivers/xhci/include
        -I${ROOT_DIR}/src/class/msc/include
        -I${ROOT_DIR}/src/class/hid/include
        -I${ROOT_DIR}/src/class/cdc/include
        -I${ROOT_DIR}/src/class/rndis/include
    )

    COMMON_LIBS=(
        ${ARM_BUILD}/src/host/libiris_host.a
        ${ARM_BUILD}/src/class/msc/libiris_msc.a
        ${ARM_BUILD}/src/class/hid/libiris_hid.a
        ${ARM_BUILD}/src/class/cdc/libiris_cdc.a
        ${ARM_BUILD}/src/class/rndis/libiris_rndis.a
        ${ARM_BUILD}/src/usb/libiris_usb.a
    )

    # 1. raspi2b (Synopsys DWC2) bare-metal image
    arm-none-eabi-gcc -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard -c \
        ${ROOT_DIR}/tests/qemu/raspi2b_dwc2/start.S -o ${RASPI_OUT}/start.o
    arm-none-eabi-g++ \"\${COMMON_CFLAGS[@]}\" -c \
        ${ROOT_DIR}/tests/qemu/raspi2b_dwc2/main.cpp -o ${RASPI_OUT}/main.o
    arm-none-eabi-g++ -mcpu=cortex-a7 -mfpu=vfpv3 -mfloat-abi=hard \
        -nostdlib -fno-exceptions -fno-rtti \
        -T ${ROOT_DIR}/tests/qemu/raspi2b_dwc2/linker.ld \
        -Wl,--gc-sections \
        ${RASPI_OUT}/start.o ${RASPI_OUT}/main.o \
        -Wl,--start-group \
        ${ARM_BUILD}/src/drivers/dwc2/libiris_dwc2.a \
        \"\${COMMON_LIBS[@]}\" \
        -Wl,--end-group -lc_nano -lgcc \
        -o ${RASPI_OUT}/iris_raspi2b.elf
    arm-none-eabi-objcopy -O binary ${RASPI_OUT}/iris_raspi2b.elf ${RASPI_OUT}/kernel7.img

    # 2. xilinx-zynq-a9 (ChipIdea EHCI) bare-metal image
    arm-none-eabi-gcc -mcpu=cortex-a9 -mfpu=vfpv3 -mfloat-abi=hard -c \
        ${ROOT_DIR}/tests/qemu/zynq_chipidea/start.S -o ${ZYNQ_OUT}/start.o
    arm-none-eabi-g++ \"\${COMMON_CFLAGS[@]}\" -mcpu=cortex-a9 -c \
        ${ROOT_DIR}/tests/qemu/zynq_chipidea/main.cpp -o ${ZYNQ_OUT}/main.o
    arm-none-eabi-g++ -mcpu=cortex-a9 -mfpu=vfpv3 -mfloat-abi=hard \
        -nostdlib -fno-exceptions -fno-rtti \
        -T ${ROOT_DIR}/tests/qemu/zynq_chipidea/linker.ld \
        -Wl,--gc-sections \
        ${ZYNQ_OUT}/start.o ${ZYNQ_OUT}/main.o \
        -Wl,--start-group \
        ${ARM_BUILD}/src/drivers/chipidea/libiris_chipidea.a \
        \"\${COMMON_LIBS[@]}\" \
        -Wl,--end-group -lc_nano -lgcc \
        -o ${ZYNQ_OUT}/iris_zynq.elf
"

make_test_disk() {
    local img="$1"
    dd if=/dev/zero of="${img}" bs=512 count=64 status=none
    printf 'IRIS_QEMU_DISK0' | dd of="${img}" bs=1 conv=notrunc status=none
}

verify_disk_lba1() {
    local img="$1"
    local expected="$2"
    local got
    got="$(od -An -tx1 -j 512 -N 8 "${img}" | tr -d ' \n')"
    if [[ "${got}" != "${expected}" ]]; then
        echo "[qemu-arm] FAIL: LBA 1 write mismatch in ${img}: got=${got} expected=${expected}" >&2
        return 1
    fi
    echo "[qemu-arm] Verified host disk image LBA 1 bytes: ${got} (matches Iris WRITE(10))"
}

run_raspi_case() {
    local name="$1"
    shift
    local log="${RASPI_OUT}/${name}.log"
    echo ""
    echo "================================================================"
    echo "[qemu-arm] raspi2b (DWC2 @ 0x3F980000): ${name}"
    echo "================================================================"
    rm -f "${log}"
    timeout 30 "${QEMU_ARM}" -M raspi2b -nographic \
        -kernel "${RASPI_OUT}/iris_raspi2b.elf" \
        -semihosting-config enable=on,target=native \
        -serial file:"${log}" -monitor none \
        "$@"
    cat "${log}"
}

# Test 1: raspi2b DWC2 + usb-hub + usb-storage
make_test_disk "${RASPI_OUT}/disk.img"
run_raspi_case "dwc2_hub_msc" \
    -drive if=none,id=d0,file="${RASPI_OUT}/disk.img",format=raw \
    -device usb-hub,bus=usb-bus.0,port=1 \
    -device usb-storage,bus=usb-bus.0,port=1.1,drive=d0
verify_disk_lba1 "${RASPI_OUT}/disk.img" "3d444b525960676e"

# Test 2: raspi2b DWC2 + usb-hub + usb-kbd
run_raspi_case "dwc2_hub_kbd" \
    -device usb-hub,bus=usb-bus.0,port=1 \
    -device usb-kbd,bus=usb-bus.0,port=1.1

# Test 3: raspi2b DWC2 + usb-hub + usb-mouse
run_raspi_case "dwc2_hub_mouse" \
    -device usb-hub,bus=usb-bus.0,port=1 \
    -device usb-mouse,bus=usb-bus.0,port=1.1

# Test 4: raspi2b DWC2 + usb-hub + usb-net (RNDIS)
run_raspi_case "dwc2_hub_rndis" \
    -netdev user,id=n0 \
    -device usb-hub,bus=usb-bus.0,port=1 \
    -device usb-net,bus=usb-bus.0,port=1.1,netdev=n0

# Test 5: xilinx-zynq-a9 ChipIdea EHCI + High-Speed usb-storage
echo ""
echo "================================================================"
echo "[qemu-arm] xilinx-zynq-a9 (ChipIdea EHCI @ 0xE0002000): msc"
echo "================================================================"
make_test_disk "${ZYNQ_OUT}/disk.img"
rm -f "${ZYNQ_OUT}/chipidea_msc.log"
timeout 30 "${QEMU_ARM}" -M xilinx-zynq-a9 -nographic \
    -kernel "${ZYNQ_OUT}/iris_zynq.elf" \
    -semihosting-config enable=on,target=native \
    -serial file:"${ZYNQ_OUT}/chipidea_msc.log" -monitor none \
    -drive if=none,id=d0,file="${ZYNQ_OUT}/disk.img",format=raw \
    -device usb-storage,bus=usb-bus.0,drive=d0
cat "${ZYNQ_OUT}/chipidea_msc.log"
verify_disk_lba1 "${ZYNQ_OUT}/disk.img" "5a65707b86919ca7"

echo ""
echo "=== ALL 5 BARE-METAL QEMU ARM SILICON TESTS PASSED ==="
