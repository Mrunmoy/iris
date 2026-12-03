<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# ChipIdea / EHCI controllers

`chipidea_hcd` and `chipidea_dcd` implement the PAL controller interfaces with
caller-owned, inline DMA storage. Existing `ehci_structures.hpp` and
`ehci_mmio.hpp` APIs remain unchanged. Link `iris::chipidea`.

## Specification provenance

- Manifest `USB-HC-EHCI-1.0`: local
  `references/specs/host_controller/ehci-specification-for-usb.pdf`, §§2.3,
  3.5–3.6 and 4.8.2 (register semantics, qTD/QH layout, async retirement).
- CI13xxx device extensions use the secondary references permitted by DD-016:
  [Linux ChipIdea register definitions](https://github.com/torvalds/linux/blob/master/drivers/usb/chipidea/bits.h)
  and [device DMA layouts](https://github.com/torvalds/linux/blob/master/drivers/usb/chipidea/udc.h),
  with Xilinx Zynq-7000 UG585 chapter 15 as the vendor reference. UG585 is not
  present in this worktree's reference directory. DEVICEADDR.USBADRA implements
  hardware address deferral (DD-003; USB 2.0 §9.4.6).
- USB-HC-001 and DD-009/010 guide the register tests and completion reservations.

`chipidea_regs.hpp` uses **controller-base** offsets (USBCMD at `0x140`). The
older `ehci_regs.hpp` and `ehci_mmio` retain **operational-base** offsets.

## Platform integration

Construct a `volatile_mmio_bus` with a volatile register base and mandatory
DMA-translation, cache-clean, and cache-invalidate callbacks. Callbacks must
include ARM DMA ordering barriers (including the required DSB) and perform
cache maintenance for the target memory attributes. DMA mappings must be
32-bit, contiguous, and preserve the alignment/page offsets of CPU storage.
Use little-endian descriptor memory. Prefer noncacheable descriptor storage;
cache hooks must otherwise handle CPU/device ownership carefully.

Keep the controller and bus alive and stationary while hardware is running.
The controller objects contain their own descriptor pools; there is no heap
allocation. The device QH table is 2048-byte aligned; its 16 entries are
64-byte aligned. Host QHs and transfer descriptors are 32-byte aligned.

Serialize **all** API calls, `handle_irq()`, and `poll_event()` in one context.
A platform ISR can signal a worker that invokes `handle_irq()`; the ring buffers
are not concurrent ISR/thread queues. Poll frequently enough to service port
reset timing: the host uses FRINDEX to release PR after 400 microframes (50 ms),
including counter wraparound. Reset completion is observed by IRQ service or
polling. Board clock, PHY, pinmux, VBUS switching, and controller-base selection
remain platform responsibilities.

## Transfer and ownership rules

The host supports 16 outstanding requests, with one request per device/endpoint;
a second request on the same pipe returns `busy`. Control requests encode SETUP
bytes explicitly and use two or three qTDs, with DATA1 status and an alternate
link from short IN data to status. Bulk data toggles persist between requests.
The device supports EP0 through EP7 in both directions, one dTD per endpoint.
A single payload must fit in five DMA pages; oversized requests are rejected.

Submission reserves a completion entry in a 64-entry event ring. Admission stops
at 60 queued-plus-pending entries to leave room for bus events. IRQ processing
pauses when that combined capacity is exhausted. Every accepted transfer returns
ownership exactly once, including disconnect, close, reset, and SETUP aborts.
Flush timeout retains ownership; a subsequent successful flush/reset can retire
it. Reset and SETUP processing retry after failed hardware handshakes.

Host schedule edits stop ASE and wait for ASS to clear before touching live QH
cache lines. Explicit cancellation unlinks the QH and rings IAAD with ASE enabled;
IAA retires that batch. A later successful schedule stop also proves that an
unlinked descriptor can be reclaimed. This favors bounded, safe reclamation over
maximum scheduling throughput. Root-port detach cancels pending requests.

**Periodic limitation:** the requested Interrupt/Isochronous compatibility path
constructs a qTD/QH and uses the asynchronous schedule, as exercised by the
register tests. It does not implement periodic bandwidth, interrupt intervals,
or actual isochronous bus semantics. EHCI §§3.3–3.4 require iTD/siTD descriptors
for isochronous service. Do not use this path for production periodic traffic;
passing those emulation tests does not establish periodic hardware conformance.

Remote wakeup is explicitly unsupported. Test selectors 1–4 program PORTSC.PTC.
Controller reset and flush polling have fixed iteration bounds; board-specific
clock/PHY bring-up must finish before initialization.

## Tests

`tests/test_chipidea_hcd_dcd.cpp` emulates W1C registers, reset self-clear,
endpoint prime/flush, async advance, and 32-bit DMA translation on a 64-bit host.
It follows the DMA pointers installed in MMIO, modifies descriptor completion
state, and raises hardware IRQ status. It does not access driver-private fields.

Coverage includes host descriptor chains, payload lengths, split routes,
STALL/babble/transaction errors, cancellation, disconnect, queue capacity,
reset timing, and toggle persistence. Device integration runs the real
`device_stack` through reset, GET_DESCRIPTOR, SET_ADDRESS, SET_CONFIGURATION,
bulk endpoint opening, and IN/OUT payload transfers. Additional cases cover
SETUP tripwire retry, cancellation ordering, endpoint halt/toggle reset,
Test_Packet, suspend/resume, backpressure, and reset/flush failure recovery.
