# Iris design decisions

## DD-001: Microsecond time base

`core::timestamp_us` replaces Charon's millisecond timestamps. USB timing is specified down to the
125 us microframe (USB-2.0 §8.4.3.1), and host scheduling needs that resolution.

## DD-002: Completion-based controller contracts

`device_controller` and `host_controller` take caller-owned buffers and report completion through
`poll_event()`. This fits the ChipIdea dQH/dTD and EHCI QH/qTD models and DWC2 endpoint and
host-channel programming without forcing either model onto the other.

## DD-003: SET_ADDRESS deferral belongs to the driver

The stack calls `set_address()` before submitting the status stage. The driver makes the address
effective only after that stage completes (USB-2.0 §9.4.6). ChipIdea does this in hardware
(`DEVICEADDR.USBADRA`).

## DD-004: Bus reset leaves endpoint configuration to the stack

On bus reset a device controller cancels pending transfers, clears the address and halts, then
reports `bus_reset`. It does not close non-zero endpoints. The device stack closes them when it
enters the Default state (USB-2.0 §9.1.1). This keeps one owner for endpoint configuration.

## DD-005: Only EP0 is a control endpoint on the device side

`open_endpoint()` accepts non-control types only. Non-zero control endpoints are legal USB but
rare, and DWC2 does not support them well. Revisit if a class needs one.

## DD-006: Host transfers may queue per endpoint

The host contract allows several pending transfers per endpoint, completed in order, so bulk
queues can map onto qTD chains. A driver that cannot queue returns `busy`. The M1 host mock
models a non-queuing driver.

## DD-007: Request-type enum naming

`setup_packet.hpp` uses `request_type` (the spec's "Type" field: standard, class, vendor,
reserved) and `recipient` as enum names. The accessor functions are `request_direction()`,
`request_kind()`, and `request_recipient()`, so no function hides an enum type.

## DD-008: Host requests carry the high-bandwidth transaction count and root port

`hcd_transfer_request` gained `transactions_per_microframe` (1..3, USB-2.0 Table 9-14), because
`max_packet_size` alone cannot tell one 1024-byte transaction from three. It also gained
`root_port`, so a driver can cancel every transfer behind a port when that port detaches.

## DD-009: Completions are never dropped

Every submitted transfer, on either controller, ends in exactly one `transfer_complete` event,
including cancellation, disconnect, and a new SETUP aborting EP0 stages. That event returns
buffer ownership, so a driver must reserve room for it when it accepts the transfer.

## DD-010: Refusing a transfer when no completion can be reserved

To honour DD-009, a controller reserves an event slot when it accepts a transfer. When none is
left, the device contract has no dedicated code, so `submit_transfer` returns `busy` (the caller
retries after polling events). The host contract returns `no_buffer`. Revisit if a real driver
needs to tell the two cases apart.

## DD-011: TEST_MODE policy on listener, entry on `device_controller`

`SET_FEATURE(TEST_MODE)` takes effect after Status (USB-2.0 §9.4.9). M2 routed both the policy
veto and the hardware entry through `device_listener`. M3 adds
`device_controller::enter_test_mode(uint8_t)` (default `unsupported`). The stack still asks
`device_listener::test_mode_supported` before accepting the request; after Status it calls
`device_controller::enter_test_mode` and may still notify the listener for application hooks.

## DD-012: Class endpoint completions folded into `control_handler` (M4)

The device stack is the sole consumer of `poll_event()`. Non-EP0 completions and
`CLEAR_FEATURE(ENDPOINT_HALT)` notifications are delivered first to the
`control_handler` that owns the endpoint's interface (via the endpoint table's
`interface_number`), then to `device_listener` as a compatibility fallback. Folded
in M4 for MSC BOT reset recovery; additive defaults on `control_handler` keep
existing listeners working.

## DD-013: The device stack owns Halt feature state

`device_controller` has no halt-query API. The stack tracks Halt for `GET_STATUS(endpoint)`,
marks an endpoint halted when a completion reports `stalled`, and exposes
`halt_endpoint` / `clear_endpoint_halt` / `endpoint_halted`. Class drivers must use those
entry points rather than calling the controller directly, or `GET_STATUS` will disagree with
the wire.

## DD-014: Host class-driver transfer dispatch, descriptor context, and hub attachment

`host_stack_core` is the sole consumer of `host_controller::poll_event()`. To allow concrete
host class drivers (Hub, HID, MSC, CDC, RNDIS, UAC, UVC) to submit and receive completions
without owning the HCD directly:

- `interface_binding` carries backwards-compatible defaulted fields `root_port`, `ep0_mps`,
  `split`, and `config_descriptor` (the validated configuration subtree, valid during
  `on_bound()` so drivers can discover endpoints, alternate settings, and class descriptors).
- `class_driver` gains an optional `on_transfer_complete(handle, status, actual_length)`
  callback (default no-op).
- `host_stack_core` exposes `submit_class_transfer(owner, request)` and
  `cancel_class_transfer(handle)` backed by a bounded in-flight ownership table, routing every
  completion back to its owning `class_driver` and cancelling orphaned transfers on disconnect.
- `host_stack_core` exposes `attach_hub_device(root_port, hub_address, hub_port, speed)` and
  `detach_hub_device(hub_address, hub_port)` so a bound Hub class driver feeds downstream
  devices into the same serialized address-0 enumeration pipeline.

## DD-015: Isochronous transfer support in `sim_bus`

`pal::sim::sim_bus` extends endpoint and transfer handling to `usb::transfer_type::isochronous`
(including high-speed `transactions_per_microframe` `1..3`) using USB 2.0 §5.6.4 semantics: no
handshake, no STALL, no retry. When both host and device have primed an isochronous pipe on a
step, payload bytes move immediately up to `min(host_len, device_len)`; if only one side is
primed on a frame, the transaction completes cleanly without stalling or retrying.

## DD-016: Explicit secondary-reference attribution for paywalled/NDA specs

Where normative PDFs are paywalled (ANSI/INCITS 471 UAS, ANSI/INCITS SPC/SBC) or NDA-restricted
(Synopsys DWC_otg 2.0 databook), Iris permits implementing those wire formats and register maps
against authoritative open-source / vendor-maintained references (upstream Linux kernel headers
and drivers `include/linux/usb/uas.h`, `include/scsi/scsi_proto.h`, `drivers/usb/storage/uas.c`,
`drivers/usb/gadget/function/f_tcm.c`, `drivers/target/target_core_spc.c`,
`drivers/target/target_core_sbc.c`, `drivers/usb/dwc2/`, `drivers/usb/chipidea/`, and freely
published STMicroelectronics STM32F4/H7 RM0090/RM0433 and Xilinx Zynq-7000 UG585 Reference
Manuals). Every file and traceability entry relying on these sources MUST cite their secondary
provenance explicitly.

