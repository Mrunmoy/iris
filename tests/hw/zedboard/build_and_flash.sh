#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# Build, verify zero dynamic allocation, and safely load the Iris ZedBoard
# (XC7Z020) ChipIdea USB0 qualification & safety-audit firmware over JTAG.
#
# SAFETY:
#   - Pinned to Digilent FT232H serial 210248452198 (ZedBoard ONLY).
#   - Uses ps7_init_openocd.tcl (NEVER runs zynq_fsbl.elf over JTAG).
#   - Leaves zynq.cpu1 halted and zynq.cpu0 resumed before OpenOCD shutdown.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/../../.." && pwd)"
HW_DIR="${ROOT_DIR}/tests/hw/zedboard"
ARM_BUILD="${ROOT_DIR}/build/arm-a9"
OUT_DIR="${ROOT_DIR}/build/zedboard-qual"

ARM_TOOLCHAIN_BIN="/opt/st/stm32cubeide_2.2.0/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.14.3.rel1.linux64_1.0.100.202602081740/tools/bin"
if [[ -d "${ARM_TOOLCHAIN_BIN}" ]]; then
    export PATH="${ARM_TOOLCHAIN_BIN}:${PATH}"
fi

OPENOCD_BIN="${OPENOCD_BIN:-/nix/store/5s4vkiz7h58s25k2q89cp4hx067063yi-openocd-0.12.0/bin/openocd}"
PS7_INIT_TCL="${PS7_INIT_TCL:-/home/mrumoy/sandbox/embedded/rtos/ms-os/boards/zedboard/bsp/ps7_init_openocd.tcl}"
ZEDBOARD_JTAG_SERIAL="210248452198"

mkdir -p "${OUT_DIR}"

echo "[zedboard] Configuring & building Iris ARM Cortex-A9 static libraries..."
cmake --preset arm-cortex-a9
cmake --build --preset arm-cortex-a9 -j

COMMON_FLAGS=(
    -mcpu=cortex-a9 -marm -mfpu=vfpv3 -mfloat-abi=hard
    -ffunction-sections -fdata-sections
)

CXX_FLAGS=(
    "${COMMON_FLAGS[@]}"
    -std=c++20 -Os -ffreestanding -fno-exceptions -fno-rtti -fno-threadsafe-statics
    -fno-use-cxa-atexit
    -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror
    -I"${ROOT_DIR}/src/core/include"
    -I"${ROOT_DIR}/src/usb/include"
    -I"${ROOT_DIR}/src/pal/include"
    -I"${ROOT_DIR}/src/device/include"
    -I"${ROOT_DIR}/src/host/include"
    -I"${ROOT_DIR}/src/bridge/include"
    -I"${ROOT_DIR}/src/drivers/chipidea/include"
    -I"${ROOT_DIR}/src/class/cdc/include"
    -I"${ROOT_DIR}/src/class/msc/include"
    -I"${ROOT_DIR}/src/class/hid/include"
)

echo "[zedboard] Compiling startup.s, system_init.cpp, main.cpp..."
arm-none-eabi-gcc "${COMMON_FLAGS[@]}" -c "${HW_DIR}/startup.s" -o "${OUT_DIR}/startup.o"
arm-none-eabi-g++ "${CXX_FLAGS[@]}" -c "${HW_DIR}/system_init.cpp" -o "${OUT_DIR}/system_init.o"
arm-none-eabi-g++ "${CXX_FLAGS[@]}" -c "${HW_DIR}/main.cpp" -o "${OUT_DIR}/main.o"

IRIS_LIBS=(
    "${ARM_BUILD}/src/drivers/chipidea/libiris_chipidea.a"
    "${ARM_BUILD}/src/device/libiris_device.a"
    "${ARM_BUILD}/src/host/libiris_host.a"
    "${ARM_BUILD}/src/class/cdc/libiris_cdc.a"
    "${ARM_BUILD}/src/class/msc/libiris_msc.a"
    "${ARM_BUILD}/src/class/hid/libiris_hid.a"
    "${ARM_BUILD}/src/usb/libiris_usb.a"
)

echo "[zedboard] Linking zedboard_qual.elf..."
arm-none-eabi-g++ "${COMMON_FLAGS[@]}" \
    -nostdlib -fno-exceptions -fno-rtti \
    -T "${HW_DIR}/linker.ld" \
    -Wl,--gc-sections \
    -Wl,-Map="${OUT_DIR}/zedboard_qual.map" \
    "${OUT_DIR}/startup.o" "${OUT_DIR}/system_init.o" "${OUT_DIR}/main.o" \
    -Wl,--start-group "${IRIS_LIBS[@]}" -Wl,--end-group \
    -lc_nano -lgcc \
    -o "${OUT_DIR}/zedboard_qual.elf"

echo "[zedboard] Verifying zero dynamic allocation on objects, Iris archives, and ELF..."
python3 "${ROOT_DIR}/tools/check_no_alloc.py" --nm arm-none-eabi-nm \
    "${OUT_DIR}/system_init.o" "${OUT_DIR}/main.o" \
    "${IRIS_LIBS[@]}" \
    "${OUT_DIR}/zedboard_qual.elf"

# Also check that no heap allocator symbol was linked into the final ELF at all.
if arm-none-eabi-nm "${OUT_DIR}/zedboard_qual.elf" | grep -E ' [TtWw] (malloc|calloc|realloc|free|_Znwj|_Znaj|_ZdlPv|_ZdaPv)$'; then
    echo "[zedboard] ERROR: Heap allocation symbol found in linked ELF!" >&2
    exit 1
fi
echo "[zedboard] Verified zero heap allocator symbols defined in zedboard_qual.elf."

echo "[zedboard] ELF footprint (arm-none-eabi-size):"
arm-none-eabi-size -A "${OUT_DIR}/zedboard_qual.elf"
arm-none-eabi-size "${OUT_DIR}/zedboard_qual.elf"

if [[ "${1:-}" == "--build-only" ]]; then
    exit 0
fi

BOOT_ADDR="0x$(arm-none-eabi-nm "${OUT_DIR}/zedboard_qual.elf" | awk '$3 == "_boot" {print $1; exit}')"
echo "[zedboard] Loading zedboard_qual.elf over JTAG (serial=${ZEDBOARD_JTAG_SERIAL}, _boot=${BOOT_ADDR})..."

SCTLR_OFF="0x00C50878"
GIC_NEUTER='mww 0xF8F01000 0; mww 0xF8F00100 0; mww 0xF8F01180 0xFFFFFFFF; mww 0xF8F01184 0xFFFFFFFF; mww 0xF8F01188 0xFFFFFFFF; mww 0xF8F01280 0xFFFFFFFF; mww 0xF8F01284 0xFFFFFFFF; mww 0xF8F01288 0xFFFFFFFF; mww 0xF8F00104 0xFF; mww 0xF8F00100 1; for {set _w 0} {$_w < 3} {incr _w} { set _abr [lindex [read_memory [expr {0xF8F01300 + $_w * 4}] 32 1] 0]; for {set _b 0} {$_b < 32} {incr _b} { if {($_abr & (1 << $_b)) != 0} { mww 0xF8F00110 [expr {$_w * 32 + $_b}] } } }; mww 0xF8F00100 0; mww 0xF8F00608 0; mww 0xF8F0060C 1'

"${OPENOCD_BIN}" \
    -f interface/ftdi/digilent_jtag_hs3.cfg \
    -c "adapter serial ${ZEDBOARD_JTAG_SERIAL}" \
    -c "adapter speed 1000" \
    -c "transport select jtag" \
    -c "reset_config srst_only srst_nogate srst_push_pull" \
    -c "adapter srst delay 200" \
    -f target/zynq_7000.cfg \
    -c "init" \
    -c "adapter assert srst; sleep 200; adapter deassert srst; sleep 300" \
    -c "targets zynq.cpu1; halt; arm mcr 15 0 1 0 0 ${SCTLR_OFF}; zynq.cpu1 cortex_a smp off" \
    -c "targets zynq.cpu0; halt; arm mcr 15 0 1 0 0 ${SCTLR_OFF}; arm mcr 15 0 8 7 0 0; arm mcr 15 0 7 5 0 0; zynq.cpu0 cortex_a smp off" \
    -c "source ${PS7_INIT_TCL}" \
    -c "ps7_init" \
    -c "targets zynq.cpu0; ${GIC_NEUTER}" \
    -c "arm mcr 15 0 12 0 0 0x00100000" \
    -c "load_image ${OUT_DIR}/zedboard_qual.elf" \
    -c "arm mcr 15 0 7 5 0 0; arm mcr 15 0 8 7 0 0" \
    -c "reg cpsr 0x000000D3" \
    -c "resume ${BOOT_ADDR}" \
    -c "shutdown"
