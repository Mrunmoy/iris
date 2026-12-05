#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com>
#
# End-to-end unprivileged Linux 6.6.68 kernel USB/IP validation inside QEMU/KVM.
# Zero sudo, zero host kernel changes: boots a disposable Linux guest with vhci-hcd
# and exercises real Linux USB class drivers against iris_usblab_server.

set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
WORK_DIR="${ROOT_DIR}/build/qemu-linux-usbip"
SERVER_BIN="${1:-${ROOT_DIR}/build/host-debug/usblab/iris_usblab_server}"
PROFILES="${2:-msc acm ecm ncm rndis hid composite dfu}"

if [[ ! -x "$SERVER_BIN" ]]; then
    echo "Missing server binary: $SERVER_BIN" >&2
    exit 1
fi

# Resolve pinned Nix packages (uses local Nix store when already cached).
echo "[qemu-linux] Resolving Nix packages..."
QEMU_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#qemu)"
LINUX_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#linux)"
USBIP_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#linuxPackages.usbip)"
BUSYBOX_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#pkgsStatic.busybox)"
USBUTILS_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#usbutils.out)"
DOSFS_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#dosfstools)"
DFU_PKG="$(nix build --no-link --print-out-paths github:NixOS/nixpkgs/nixos-24.05#dfu-util)"

KVER="$(ls "${LINUX_PKG}/lib/modules" | head -n 1)"
KMOD_DIR="${LINUX_PKG}/lib/modules/${KVER}"
QEMU_X86="${QEMU_PKG}/bin/qemu-system-x86_64"
USBIP_BIN="${USBIP_PKG}/bin/usbip"
LSUSB_BIN="${USBUTILS_PKG}/bin/lsusb"
MKFS_BIN="${DOSFS_PKG}/bin/mkfs.fat"
DFU_BIN="${DFU_PKG}/bin/dfu-util"

mkdir -p "${WORK_DIR}"

build_initramfs() {
    local stage="${WORK_DIR}/initramfs_root"
    rm -rf "${stage}"
    mkdir -p "${stage}"/{bin,sbin,usr/bin,lib,lib64,proc,sys,dev,mnt,tmp,etc,modules,var/run/vhci_hcd}

    # Static BusyBox + core applets
    cp "${BUSYBOX_PKG}/bin/busybox" "${stage}/bin/busybox"
    chmod +x "${stage}/bin/busybox"
    for app in sh ash mount umount mkdir sleep cat echo grep head tail ls dmesg ip ifconfig route stty dd sync poweroff insmod lsmod uname mknod wc tr cut sed awk hexdump md5sum ping basename cmp; do
        ln -sf /bin/busybox "${stage}/bin/${app}"
    done

    # Copy real usbip, lsusb, mkfs.fat, dfu-util + their exact Nix ELF interpreter & shared libs
    copy_with_libs() {
        local bin="$1"
        local dest="$2"
        cp -fL "${bin}" "${stage}${dest}"
        chmod 0755 "${stage}${dest}"
        # Copy ELF interpreter path intact
        local interp
        interp="$(readelf -l "${bin}" | awk '/program interpreter/ {gsub(/[\[\]]/, "", $NF); print $NF}')"
        if [[ -n "${interp}" && -f "${interp}" && ! -f "${stage}${interp}" ]]; then
            mkdir -p "${stage}$(dirname "${interp}")"
            cp -fL "${interp}" "${stage}${interp}"
            chmod 0755 "${stage}${interp}"
        fi
        # Copy all linked shared objects at their exact paths so Nix RPATH resolves cleanly
        ldd "${bin}" | awk '/=> \// {print $3}' | while read -r lib; do
            if [[ ! -f "${stage}${lib}" ]]; then
                mkdir -p "${stage}$(dirname "${lib}")"
                cp -fL "${lib}" "${stage}${lib}"
                chmod 0755 "${stage}${lib}"
            fi
        done
    }

    copy_with_libs "${USBIP_BIN}" /usr/bin/usbip
    copy_with_libs "${LSUSB_BIN}" /usr/bin/lsusb
    copy_with_libs "${MKFS_BIN}" /usr/bin/mkfs.vfat
    copy_with_libs "${DFU_BIN}" /usr/bin/dfu-util

    # Copy required kernel modules (decompressed to .ko for BusyBox insmod) in dependency order
    local wanted_mods=(
        # Networking (QEMU virtio-net)
        kernel/drivers/virtio/virtio.ko.xz
        kernel/drivers/virtio/virtio_ring.ko.xz
        kernel/drivers/virtio/virtio_pci_modern_dev.ko.xz
        kernel/drivers/virtio/virtio_pci_legacy_dev.ko.xz
        kernel/drivers/virtio/virtio_pci.ko.xz
        kernel/net/core/failover.ko.xz
        kernel/drivers/net/net_failover.ko.xz
        kernel/drivers/net/virtio_net.ko.xz
        # USB core + USB/IP vhci-hcd
        kernel/drivers/usb/common/usb-common.ko.xz
        kernel/drivers/usb/core/usbcore.ko.xz
        kernel/drivers/usb/usbip/usbip-core.ko.xz
        kernel/drivers/usb/usbip/vhci-hcd.ko.xz
        # SCSI + T10-PI + USB Mass Storage + VFAT
        kernel/crypto/crct10dif_common.ko.xz
        kernel/lib/crc-t10dif.ko.xz
        kernel/lib/crc64.ko.xz
        kernel/lib/crc64-rocksoft.ko.xz
        kernel/block/t10-pi.ko.xz
        kernel/drivers/scsi/scsi_common.ko.xz
        kernel/drivers/scsi/scsi_mod.ko.xz
        kernel/drivers/scsi/sd_mod.ko.xz
        kernel/drivers/usb/storage/usb-storage.ko.xz
        kernel/fs/nls/nls_cp437.ko.xz
        kernel/fs/nls/nls_iso8859-1.ko.xz
        kernel/fs/fat/fat.ko.xz
        kernel/fs/fat/vfat.ko.xz
        # CDC ACM
        kernel/drivers/usb/class/cdc-acm.ko.xz
        # USB Ethernet (ECM, NCM, RNDIS)
        kernel/drivers/net/mii.ko.xz
        kernel/drivers/net/usb/usbnet.ko.xz
        kernel/drivers/net/usb/cdc_ether.ko.xz
        kernel/drivers/net/usb/cdc_ncm.ko.xz
        kernel/drivers/net/usb/rndis_host.ko.xz
        # HID
        kernel/drivers/hid/hid.ko.xz
        kernel/drivers/hid/hid-generic.ko.xz
        kernel/drivers/hid/usbhid/usbhid.ko.xz
        kernel/drivers/input/evdev.ko.xz
    )

    : > "${stage}/modules/load_order.txt"
    for rel in "${wanted_mods[@]}"; do
        if [[ -f "${KMOD_DIR}/${rel}" ]]; then
            local base
            base="$(basename "${rel}" .xz)"
            xz -dc "${KMOD_DIR}/${rel}" > "${stage}/modules/${base}"
            echo "${base}" >> "${stage}/modules/load_order.txt"
        fi
    done

    cat > "${stage}/init" <<'EOF'
#!/bin/sh
export PATH=/bin:/sbin:/usr/bin
mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev

PROFILE=""
PORT="3240"
for arg in $(cat /proc/cmdline); do
    case "$arg" in
        iris_profile=*) PROFILE="${arg#iris_profile=}" ;;
        iris_port=*)    PORT="${arg#iris_port=}" ;;
    esac
done

echo "=== Linux $(uname -r) Guest: testing Iris profile=${PROFILE} port=${PORT} ==="

while read -r mod; do
    insmod "/modules/${mod}" 2>/dev/null || true
done < /modules/load_order.txt

ip link set lo up
ip link set eth0 up
ip addr add 10.0.2.15/24 dev eth0
ip route add default via 10.0.2.2

echo "[GUEST] usbip list -r 10.0.2.2 --tcp-port ${PORT}:"
if ! /usr/bin/usbip --tcp-port "${PORT}" list -r 10.0.2.2; then
    echo "[GUEST FAIL] usbip list failed"
    poweroff -f
fi

echo "[GUEST] usbip attach -r 10.0.2.2 -b 1-1:"
if ! /usr/bin/usbip --tcp-port "${PORT}" attach -r 10.0.2.2 -b 1-1; then
    echo "[GUEST FAIL] usbip attach failed"
    dmesg | tail -n 30
    poweroff -f
fi

sleep 2
echo "[GUEST] lsusb:"
/usr/bin/lsusb
if ! /usr/bin/lsusb | grep -q "1209:"; then
    echo "[GUEST FAIL] Iris VID 1209 not enumerated by Linux usbcore!"
    dmesg | tail -n 40
    poweroff -f
fi

RC=0
case "${PROFILE}" in
    msc)
        echo "[GUEST] Waiting for /dev/sda..."
        i=0
        while [ ! -b /dev/sda ] && [ "$i" -lt 30 ]; do
            sleep 1
            i=$((i + 1))
        done
        if [ ! -b /dev/sda ]; then
            echo "[GUEST FAIL] /dev/sda did not appear"
            dmesg | tail -n 40
            RC=1
        else
            echo "[GUEST] Formatting /dev/sda with real Linux mkfs.vfat..."
            /usr/bin/mkfs.vfat /dev/sda && \
            mount -t vfat /dev/sda /mnt && \
            echo "IRIS_REAL_LINUX_VFAT_VERIFIED_2026" > /mnt/iris_test.txt && \
            sync && \
            umount /mnt && \
            echo 3 > /proc/sys/vm/drop_caches && \
            mount -t vfat /dev/sda /mnt && \
            READBACK="$(cat /mnt/iris_test.txt)" && \
            umount /mnt && \
            echo "[GUEST] Readback from remounted VFAT disk: ${READBACK}" && \
            [ "${READBACK}" = "IRIS_REAL_LINUX_VFAT_VERIFIED_2026" ] || RC=1
        fi
        ;;
    acm)
        echo "[GUEST] Waiting for /dev/ttyACM0..."
        i=0
        while [ ! -c /dev/ttyACM0 ] && [ "$i" -lt 20 ]; do
            sleep 1
            i=$((i + 1))
        done
        if [ ! -c /dev/ttyACM0 ]; then
            echo "[GUEST FAIL] /dev/ttyACM0 did not appear"
            dmesg | tail -n 40
            RC=1
        else
            stty -F /dev/ttyACM0 115200 cs8 -cstopb -parenb raw -echo
            ( sleep 1; printf "IRIS_ACM_ECHO_OK\n" > /dev/ttyACM0 ) &
            LINE="$(head -n 1 < /dev/ttyACM0)"
            echo "[GUEST] Read back from /dev/ttyACM0: ${LINE}"
            [ "${LINE}" = "IRIS_ACM_ECHO_OK" ] || RC=1
        fi
        ;;
    ecm|ncm|rndis)
        echo "[GUEST] Waiting for USB network interface..."
        IFACE=""
        i=0
        while [ -z "${IFACE}" ] && [ "$i" -lt 20 ]; do
            for d in /sys/class/net/*; do
                name="$(basename "$d")"
                if [ "$name" != "lo" ] && [ "$name" != "eth0" ]; then
                    IFACE="$name"
                    break
                fi
            done
            [ -n "${IFACE}" ] || sleep 1
            i=$((i + 1))
        done
        if [ -z "${IFACE}" ]; then
            echo "[GUEST FAIL] No USB netdev appeared for ${PROFILE}"
            dmesg | tail -n 40
            RC=1
        else
            MAC="$(cat "/sys/class/net/${IFACE}/address")"
            echo "[GUEST] Found USB netdev ${IFACE} mac=${MAC}"
            ip link set "${IFACE}" up
            ip addr add 10.99.0.1/24 dev "${IFACE}"
            sleep 1
            # Trigger real TX frames (ARP/ICMP) over Bulk OUT to Iris!
            ping -c 2 -W 1 -I "${IFACE}" 10.99.0.2 >/dev/null 2>&1 || true
            TXP="$(cat "/sys/class/net/${IFACE}/statistics/tx_packets")"
            RXP="$(cat "/sys/class/net/${IFACE}/statistics/rx_packets")"
            echo "[GUEST] ${IFACE} tx_packets=${TXP} rx_packets=${RXP}"
            [ "${TXP}" -ge 1 ] || RC=1
        fi
        ;;
    hid)
        echo "[GUEST] Waiting for usbhid input device..."
        sleep 1
        ls -la /dev/input/ 2>&1 || true
        if ! dmesg | grep -qiE 'Iris Boot Keyboard|input.*Iris'; then
            echo "[GUEST FAIL] usbhid did not bind Iris Boot Keyboard"
            dmesg | tail -n 40
            RC=1
        else
            echo "[GUEST] usbhid bound Iris Boot Keyboard cleanly:"
            dmesg | grep -iE 'hid|Iris|input' | tail -n 10
        fi
        ;;
    composite)
        echo "[GUEST] Waiting for BOTH /dev/ttyACM0 AND usbhid on composite IAD device..."
        i=0
        while [ ! -c /dev/ttyACM0 ] && [ "$i" -lt 20 ]; do
            sleep 1
            i=$((i + 1))
        done
        if [ ! -c /dev/ttyACM0 ]; then
            echo "[GUEST FAIL] /dev/ttyACM0 missing on composite device"
            dmesg | tail -n 40
            RC=1
        elif ! dmesg | grep -qiE 'Iris Composite ACM\+HID.*input|hid-generic.*1209:4907|input.*Iris Composite'; then
            echo "[GUEST FAIL] usbhid did not bind IF2 on composite device"
            dmesg | tail -n 40
            RC=1
        else
            stty -F /dev/ttyACM0 115200 cs8 -cstopb -parenb raw -echo
            ( sleep 1; printf "IRIS_COMPOSITE_IAD_OK\n" > /dev/ttyACM0 ) &
            LINE="$(head -n 1 < /dev/ttyACM0)"
            echo "[GUEST] Composite ACM echo: ${LINE}"
            echo "[GUEST] Composite HID dmesg:"
            dmesg | grep -iE 'hid|Composite|ttyACM' | tail -n 10
            [ "${LINE}" = "IRIS_COMPOSITE_IAD_OK" ] || RC=1
        fi
        ;;
    dfu)
        echo "[GUEST] Running real dfu-util -l, download (-D), and upload (-U)..."
        /usr/bin/dfu-util -l || RC=1
        dd if=/dev/urandom of=/tmp/fw_in.bin bs=256 count=16 2>/dev/null || \
            printf 'IRIS_DFU_FIRMWARE_IMAGE_V1_2026_VERIFIED_END' > /tmp/fw_in.bin
        if ! /usr/bin/dfu-util -d 1209:4908 -a 0 -D /tmp/fw_in.bin; then
            echo "[GUEST FAIL] dfu-util download failed"
            RC=1
        elif ! /usr/bin/dfu-util -d 1209:4908 -a 0 -U /tmp/fw_out.bin; then
            echo "[GUEST FAIL] dfu-util upload failed"
            RC=1
        else
            echo "[GUEST] Comparing downloaded vs uploaded firmware image:"
            md5sum /tmp/fw_in.bin /tmp/fw_out.bin
            cmp /tmp/fw_in.bin /tmp/fw_out.bin || RC=1
        fi
        ;;
esac

/usr/bin/usbip detach -p 0 2>/dev/null || true
if [ "${RC}" -eq 0 ]; then
    echo "=== LINUX 6.6.68 USB/IP PROFILE=${PROFILE} PASSED ==="
else
    echo "=== LINUX 6.6.68 USB/IP PROFILE=${PROFILE} FAILED ==="
    dmesg | tail -n 40
fi
poweroff -f
EOF
    chmod +x "${stage}/init"
    (cd "${stage}" && find . | cpio -H newc -o --quiet | gzip -1 > "${WORK_DIR}/initramfs.cpio.gz")
}

build_initramfs

KVM_ARGS=""
if [[ -r /dev/kvm && -w /dev/kvm ]]; then
    KVM_ARGS="-enable-kvm -cpu host"
fi

OVERALL=0
PORT=13240
for prof in ${PROFILES}; do
    PORT=$((PORT + 1))
    echo ""
    echo "================================================================"
    echo "[qemu-linux] Running REAL Linux 6.6.68 USB/IP test: profile=${prof} port=${PORT}"
    echo "================================================================"
    "${SERVER_BIN}" --profile "${prof}" --port "${PORT}" > "${WORK_DIR}/server_${prof}.log" 2>&1 &
    SRV_PID=$!
    sleep 0.3

    LOG="${WORK_DIR}/guest_${prof}.log"
    timeout 45 "${QEMU_X86}" ${KVM_ARGS} -m 256M -nographic -no-reboot \
        -kernel "${LINUX_PKG}/bzImage" \
        -initrd "${WORK_DIR}/initramfs.cpio.gz" \
        -append "console=ttyS0 quiet loglevel=4 rdinit=/init iris_profile=${prof} iris_port=${PORT}" \
        -netdev user,id=n0 -device virtio-net-pci,netdev=n0 \
        -serial file:"${LOG}" -monitor none || true

    kill "${SRV_PID}" 2>/dev/null || true
    wait "${SRV_PID}" 2>/dev/null || true

    cat "${LOG}"
    echo "--- server log (${prof}) ---"
    cat "${WORK_DIR}/server_${prof}.log"
    if ! grep -q "=== LINUX 6.6.68 USB/IP PROFILE=${prof} PASSED ===" "${LOG}"; then
        echo "[qemu-linux] FAILED profile=${prof}"
        OVERALL=1
    fi
done

exit "${OVERALL}"
