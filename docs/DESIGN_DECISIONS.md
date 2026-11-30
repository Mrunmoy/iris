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

## DD-012: Class endpoint completions stay on `device_listener` until M4

The device stack is the sole consumer of `poll_event()`. Non-EP0 completions and
`CLEAR_FEATURE(ENDPOINT_HALT)` notifications are delivered through `device_listener` for M2.
M4 class drivers (starting with MSC BOT reset recovery) need per-owner hooks; fold
`on_transfer_complete` and `on_endpoint_halt_cleared` into `control_handler` (or a sibling)
then, with the listener as fallback. Additive defaults keep this reversible.

## DD-013: The device stack owns Halt feature state

`device_controller` has no halt-query API. The stack tracks Halt for `GET_STATUS(endpoint)`,
marks an endpoint halted when a completion reports `stalled`, and exposes
`halt_endpoint` / `clear_endpoint_halt` / `endpoint_halted`. Class drivers must use those
entry points rather than calling the controller directly, or `GET_STATUS` will disagree with
the wire.
