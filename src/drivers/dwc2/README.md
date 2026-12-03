<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# DWC2 host and device controllers

`dwc2_hcd` implements `pal::host_controller`; `dwc2_dcd` implements
`pal::device_controller`. The original `program_host_channel`, `register_window`,
PID encodings and register-offset APIs remain available.

## Sources and traceability

USB semantics follow manifest **USB-2.0** (`docs/SPEC_MANIFEST.md`), especially
§5.5.5 (new SETUP abort), §7.1.7 (reset/suspend/resume), §9.4.5 (halt/toggle),
§9.4.6 (deferred address) and §9.4.9 (test mode).

The Synopsys DWC_otg databook is NDA restricted. Under **DD-016**, register
layouts and programming sequences use these explicit secondary references:

- STMicroelectronics [STM32F4 RM0090](https://www.st.com/resource/en/reference_manual/dm00031020-stm32f405-415-stm32f407-417-stm32f427-437-and-stm32f429-439-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf),
  OTG_FS/OTG_HS register and programming chapters.
- STMicroelectronics [STM32H7 RM0433](https://www.st.com/resource/en/reference_manual/dm00314099-stm32h742-stm32h743-753-and-stm32h750-value-line-advanced-arm-based-32-bit-mcus-stmicroelectronics.pdf),
  USB OTG_HS register and programming chapters.
- Upstream Linux [`hw.h`](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc2/hw.h),
  [`hcd.c`](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc2/hcd.c),
  and [`gadget.c`](https://github.com/torvalds/linux/blob/master/drivers/usb/dwc2/gadget.c).

These are secondary sources, not a claim of access to the restricted Synopsys
specification. No vendor PDFs or upstream implementation files are bundled.

## Integration

Supply a `dwc2_mmio` implementation providing ordered register accesses, DMA
address translation and a microsecond delay. `volatile_dwc2_mmio` provides
identity-mapped access and ARM barriers; its constructor takes the core base
and a board timer callback. The emulator advances virtual time instead of
sleeping.

```cpp
std::array<iris::drivers::dwc2::dwc2_channel, 16U> channels{};
iris::drivers::dwc2::dwc2_hcd host{mmio, channels, iris::usb::speed::high};
iris::drivers::dwc2::dwc2_dcd peripheral{mmio, iris::usb::speed::high};
```

Use one role per physical core. The board owns clocks, PHY selection, pinmux,
VBUS supply and interrupt routing. Select a buffer-DMA-capable core with the
required channels/endpoints and at least 1024 FIFO words. STM32 variants differ:
the register family alone does not imply DMA support or sixteen physical
channels. This driver does not implement a slave-mode FIFO fallback.

All driver calls, including `handle_irq()`, must be serialized with stack calls.
A bare-metal loop can service pending interrupts and then poll the stack; an ISR
integration must provide equivalent exclusion. Neither event ring is a
concurrent queue. MMIO, channel storage and controller objects must outlive all
pending work. Their internal bounce arrays must reside in coherent,
DMA-accessible memory (non-cacheable RAM on cached parts). Caller payload
buffers may be unaligned: packets pass through aligned internal DMA storage.
The volatile adapter does not perform cache maintenance or translate an IOMMU.

The host has sixteen caller-owned channel entries and one 64-event ring. It
serializes requests on the same device/endpoint with `busy`, encodes SETUP into
wire bytes, and automatically sequences data and status. DMA enable is written
last. HPRT updates exclude all write-clear bits, including write-one-to-disable
PENA. Reset uses a 50 ms pulse. Cancellation retains the channel until CHH;
completion causes arriving before CHH are retained. Handshake retries are
bounded to 32 attempts. Frame parity is programmed for periodic transactions;
the upper host scheduler owns periodic admission and submission cadence.

Host FIFOs occupy RX 512, non-periodic TX 256 and periodic TX 256 words.
High-bandwidth packet groups use the correct packet count and isochronous PID
encodings; outgoing periodic groups larger than the TX FIFO return
`bandwidth_exceeded`. Split routes support SSPLIT/CSPLIT handshake progression
for packets up to 188 bytes. Larger split payloads, which require segmented
isochronous split scheduling, are rejected before channel allocation.

The device has sixteen directional slots (EP0..EP7), a 64-event ring and
packet-group DMA storage. RX consumes 512 FIFO words and EP0 TX consumes 64;
nonzero IN endpoints allocate non-overlapping FIFOs from the remaining 448.
Opening a configuration that exhausts FIFO space returns `table_full`.
EP0 uses 64-byte packets. Transfer descriptors are programmed size → DMA →
endpoint enable, including zero-length packets. OUT DMA capacity is rounded to
whole packets while copy-back is bounded by caller capacity.

SET_ADDRESS is applied only after successful zero-length EP0 IN completion.
A new SETUP cancels old EP0 work before reporting `setup_received` and discards
a stale deferred address. Reset clears address/halts and cancels transfers;
ENUMDNE reports the negotiated speed. Nonzero endpoints stay open until the
stack closes them (DD-004). Soft disconnect and endpoint close quiesce DMA
before returning ownership. Test selectors 1..4 program DCTL.TCTL.

Both drivers reserve a completion slot on submission (DD-009/DD-010).
Non-completion interrupts never consume reserved slots; when the ring is full,
latched bus/port indications remain pending for a later `handle_irq()` call.
Poll events regularly even after disconnect or cancellation.

## Register emulator tests

`tests/test_dwc2_hcd_dcd.cpp` emulates read-only summaries, HPRT write-clear
semantics, interrupt W1C acknowledgement, self-clearing reset, halt/disable
acknowledgements, and 32-bit DMA tokens mapped to host pointers. It checks
register publication order and actual DMA bytes without physical hardware.

Coverage includes control SETUP/data/status, all four host transfer types,
split handshakes, errors, cancellation, channel exhaustion, event pressure,
short packets, high-bandwidth groups, FIFO allocation, suspend/resume and reset.
A real `iris::device::device_stack` is wired to the DCD and enumerated through
GET_DESCRIPTOR, SET_ADDRESS and SET_CONFIGURATION, followed by bulk IN/OUT,
halt/toggle clearing and post-status Test_J entry. These tests exercise
USB-CH9-001..004, USB-HOST-001 and USB-XFER-002 behavior.

```sh
cmake --preset host-debug
cmake --build --preset host-debug
ctest --preset host-debug --output-on-failure
cmake --preset host-sanitizers
cmake --build --preset host-sanitizers
ctest --preset host-sanitizers --output-on-failure
cmake -S . -B build/no-tests -G Ninja -DCMAKE_BUILD_TYPE=MinSizeRel -DIRIS_BUILD_TESTS=OFF
cmake --build build/no-tests
cmake --build build/no-tests --target iris_verify_no_alloc
```

Register emulation validates software sequencing and buffer ownership. Physical
PHY timing, board cache attributes, silicon errata and bus-analyzer conformance
still require validation on the selected board.
