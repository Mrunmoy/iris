<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# UsbLab

Host-side USB/IP interop helpers generate shell-quoted commands with the global `--tcp-port` option. The TCP integration test binds `127.0.0.1:0`, exchanges DEVLIST and IMPORT, then executes GET_DESCRIPTOR(Device) through a real device stack and composite provider using a simulated controller. No root privileges or vhci module are required for this test. It requires an execution environment that permits local TCP sockets.

Authoritative manifest IDs: `LINUX-USBIP`, `USB-2.0`, `USB-IAD-CLASS-1.0`.

Tests: `test_usblab`; run `ctest --preset host-debug -R UsbLabTcp --output-on-failure`. Host tooling may allocate; the library USB/IP implementation does not.
