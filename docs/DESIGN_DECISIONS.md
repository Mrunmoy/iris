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
