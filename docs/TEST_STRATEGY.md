# Iris test strategy

All protocol logic is tested on the host without hardware. Tests are written first.

1. **Unit tests (GoogleTest).** One `tests/` directory per module, consuming the module's
   `iris::<module>` target. Deterministic: no sleeps, no real clocks; inject `mock_clock` and
   advance time explicitly.
2. **Controller mocks.** `iris::pal` ships scripted `mock_device_controller` and
   `mock_host_controller` that record calls and replay injected events, so the device and host
   stacks are tested against the frozen DCD/HCD contracts.
3. **Virtual bus integration (M2+).** A host stack and a device stack wired back to back over an
   in-memory bus with fault injection: NAK storms, STALL, timeouts, CRC errors, babble, short
   packets, toggle errors, disconnect mid-transfer, bus reset mid-control-transfer.
4. **Conformance suites (`tests/conformance/`).** One test per requirement ID in
   `docs/SPEC_TRACEABILITY.md`, modelled on the USB-IF Chapter 9 (USBCV), MSC, and UASP compliance
   test specifications in `references/specs/compliance/`.
5. **Fuzzing.** libFuzzer targets for every parser of untrusted bytes: SETUP data, descriptors,
   CBW/CSW, UAS IUs, NTBs, RNDIS messages, HID report descriptors, UVC/UAC descriptors, USB/IP.
6. **UsbLab Linux interop (M8).** Iris virtual devices exported over USB/IP and attached with
   `vhci_hcd`, so the real Linux drivers (`usb-storage`, `uas`, `cdc_acm`, `cdc_ncm`, `usbhid`,
   `uvcvideo`, `snd-usb-audio`, `dfu-util`) enumerate and exercise them.
7. **Target builds.** ARM Cortex-M4F and Cortex-A9 cross builds in CI with the zero-allocation
   symbol check and a footprint report.

Every test suite runs under Debug and under ASan + UBSan.

## Coverage expectations

- Valid paths and every documented edge case for each requirement.
- Truncated, oversized, and malformed wire data; reserved bits set; out-of-range fields.
- State-machine transitions that the specification prohibits.
