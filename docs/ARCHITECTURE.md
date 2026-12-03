# Iris architecture

Iris is a C++20 USB 2.0 host, device, and OTG stack for bare-metal, RTOS, and Linux host
targets. It follows the same rules as Charon: no heap, no exceptions, no RTTI, caller-owned
state, explicit `core::error` / `core::result<T>` propagation, and host-side TDD.

## Layers

```mermaid
flowchart TD
    classes["Class drivers (MSC BOT/UASP + SCSI, CDC ACM/ECM/NCM/EEM, RNDIS, HID, UVC, UAC, DFU)"]
    device["Device stack (Ch9 framework, control pipe, endpoint table, composite builder)"]
    host["Host stack (enumerator, hub driver + TT, scheduler, class binding)"]
    otg["OTG / Embedded Host (role switch, SRP, HNP, TPL)"]
    usb["usb (vocabulary types, SETUP codec, descriptor codecs, CRC5/CRC16)"]
    core["core (error, result, byte order, pools, ring buffer, timers, event bus)"]
    pal["pal (device_controller, host_controller, monotonic_clock, critical_section, logger)"]
    drivers["Controller drivers (ChipIdea CI13xxx/EHCI + ULPI, Synopsys DWC2, USB/IP, mocks)"]

    classes --> device
    classes --> host
    otg --> device
    otg --> host
    device --> usb
    host --> usb
    device --> pal
    host --> pal
    usb --> core
    pal --> core
    drivers --> pal
```

Dependencies point downwards only. Class drivers never touch registers; controller drivers never
parse descriptors.

## Modules and ownership

| Module | Path | Contents | Milestone |
|---|---|---|---|
| `iris::core` | `src/core/` | `error`, `result`, `time`, `byte_order`, `fixed_vector`, `ring_buffer`, `object_pool`, `timer_scheduler`, `event_bus` | M1 |
| `iris::usb` | `src/usb/` | `types` (speed, transfer type, endpoint address, setup packet), `crc` (CRC5/CRC16), SETUP and descriptor codecs | M1–M2 |
| `iris::pal` | `src/pal/` | Controller and platform contracts, mocks, transfer-level `sim_bus` | M1–M2 |
| `iris::device` | `src/device/` | Device state machine, Ch9 request dispatcher, control pipe, endpoint table | M2 |
| `iris::host` | `src/host/` | Enumerator, scheduler, hub driver, transaction translator routing | M3 |
| `iris::otg` | `src/otg/` | OTG and embedded host state machines | M3 |
| `iris::class_*` | `src/class/<name>/` | One module per class, device and host roles | M4–M7 |
| `iris::usbip` | `src/usbip/` | USB/IP codec, server, client | M8 |
| drivers | `src/drivers/<name>/` | ChipIdea, DWC2 register drivers (target builds only) | M3+ |

## Frozen M1 contracts

These headers are the integration points every parallel workstream builds against. Changes need
the lead's approval and a note in `docs/DESIGN_DECISIONS.md`.

| Header | Purpose |
|---|---|
| `iris/core/error.hpp` | USB-oriented error codes; append only |
| `iris/core/result.hpp` | Value-or-error return type |
| `iris/core/time.hpp` | Microsecond timestamps (USB timing goes down to the 125 us microframe) |
| `iris/usb/types.hpp` | `speed`, `transfer_type`, `direction`, `endpoint_address`, `setup_packet` |
| `iris/pal/device_controller.hpp` | DCD contract: endpoints, transfers, address, stall, events |
| `iris/pal/host_controller.hpp` | HCD contract: root ports, transfer submission, events |
| `iris/pal/monotonic_clock.hpp` | `now_us()` |
| `iris/pal/critical_section.hpp`, `logger.hpp` | As in Charon |
| `iris/device/descriptor_provider.hpp` (M2) | Encoded descriptors and endpoint layout for the device stack |
| `iris/device/control_handler.hpp` (M2) | Class/vendor control request hook, routed by recipient |

`device_listener` in `iris/device/device_stack.hpp` is intentionally **not** frozen (DD-011,
DD-012). `iris/usb/ch9.hpp` and `iris/usb/descriptors.hpp` are public vocabulary, not frozen
contracts: additive constants and codecs are allowed without a design-decision entry.

## Frozen M3 contracts

| Header | Purpose |
|---|---|
| `iris/host/host_stack.hpp` | Enumerator capacities, class-driver registration, poll-driven enumeration |
| `iris/host/host_listener.hpp` | Application attach/fail notifications |
| `iris/host/class_driver.hpp` | Host class-driver bind/unbind hook |
| `iris/host/bandwidth_scheduler.hpp` | Periodic FS/HS bandwidth budget (USB-HOST-002) |
| `iris/host/hub.hpp` | Hub descriptor/port status decode + TT route helper |
| `iris/otg/otg_descriptor.hpp` | OTG descriptor + HNP feature selectors |
| `iris/otg/otg_fsm.hpp` | Dual-role SRP/HNP state machine surface |
| `iris/pal/device_controller.hpp` `enter_test_mode` | Default `unsupported` (DD-011) |

Drivers implement existing `pal::host_controller` / `pal::device_controller` only; no new PAL
freeze unless a real gap appears.

### Controller model

Both controller contracts are completion based, and they are designed to fit both register
families Elysium already drives:

- **Submission.** The stack submits one transfer per endpoint (device) or a request per slot
  (host). Buffers are caller-owned until completion. This maps onto ChipIdea dTD/qTD chains and
  onto DWC2 endpoint and host-channel programming.
- **Events.** Drivers latch interrupt status internally and hand events out through
  `poll_event()`. The stack runs in one context, so it needs no locks. ISR-driven ports call
  the same `poll_event()` from a thread or the main loop.
- **SET_ADDRESS.** `device_controller::set_address()` is called before the status stage is
  submitted. The driver makes the address take effect after that stage completes (USB-2.0
  §9.4.6). ChipIdea does this in hardware with `DEVICEADDR.USBADRA`; other controllers apply it
  on completion.
- **EP0.** EP0 is open after `init()`. The device stack submits the Data stage and the Status
  stage explicitly, so a driver can prime the status OUT early. Elysium's ZedBoard bring-up hit
  the race this avoids.

## Memory and concurrency

- Every object has a fixed size chosen at compile time through template capacities.
- The composition root owns every object and wires dependencies by reference.
- No global or static mutable state in library code.
- Single-context execution; drivers and adapters bridge interrupts and threads.

## Verification gates per milestone

1. Unit and conformance tests green under `host-debug` and `host-sanitizers`.
2. `iris_verify_no_alloc` clean on host and on the ARM cross builds.
3. `clang-format` clean, no relative includes.
4. Traceability rows updated for every requirement touched.
