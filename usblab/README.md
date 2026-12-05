<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# UsbLab

Host-side USB/IP interop helpers and the standalone `iris_usblab_server` daemon.

## Standalone USB/IP Server (`iris_usblab_server`)

Exposes real Iris `device_stack` profiles over TCP port `3240` (or `--port <N>`) to Linux `vhci-hcd`:

```bash
./build/host-debug/usblab/iris_usblab_server --profile msc --port 3240
```

Supported profiles:
- `msc`: 2 MiB RAM flash drive (`bot_device` + `scsi_block_device`, VID/PID `1209:4901`)
- `acm`: CDC ACM virtual serial loopback (`acm_device`, VID/PID `1209:4902`)
- `ecm`: CDC ECM USB Ethernet adapter (`ecm_device`, VID/PID `1209:4903`)
- `ncm`: CDC NCM USB Ethernet adapter (`ncm_device`, VID/PID `1209:4904`)
- `rndis`: RNDIS USB Ethernet adapter (`rndis_device`, VID/PID `1209:4905`)
- `hid`: HID Boot Keyboard (`hid_device`, VID/PID `1209:4906`)
- `composite`: IAD Composite CDC ACM + HID Boot Keyboard (VID/PID `1209:4907`)
- `dfu`: DFU 1.1 Bootloader (`dfu_device` with 64 KiB RAM store, VID/PID `1209:4908`)

## Unprivileged Linux Kernel Interop (QEMU/KVM)

To validate all 8 profiles against a real Linux 6.6.68 kernel (`vhci-hcd`, `usb-storage`, `cdc_acm`, `cdc_ether`, `cdc_ncm`, `rndis_host`, `usbhid`, `dfu-util`) without modifying the host kernel or requiring `sudo`:

```bash
./tools/run_linux_usbip_qemu.sh
```

## Unit / Loopback Tests

The TCP integration test binds `127.0.0.1:0`, exchanges DEVLIST and IMPORT, then executes GET_DESCRIPTOR(Device) through a real device stack and composite provider using a simulated controller. No root privileges or `vhci_hcd` module are required for this test.

Authoritative manifest IDs: `LINUX-USBIP`, `USB-2.0`, `USB-IAD-CLASS-1.0`.

Tests: `test_usblab`; run `ctest --preset host-debug -R UsbLabTcp --output-on-failure`. Host tooling may allocate; the library USB/IP implementation does not.
