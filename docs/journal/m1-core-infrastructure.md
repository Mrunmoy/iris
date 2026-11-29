# Journal: M1 core infrastructure

## Scope

Build scaffolding from Charon, frozen contracts, `iris::core` primitives, `iris::usb` vocabulary,
CRC5/CRC16 and SETUP codec, `iris::pal` mocks.

## How the work was split

The lead wrote the scaffolding and the frozen headers. Two workers ran in parallel worktrees:
one on `src/core/`, one on `src/usb/` and `src/pal/`. The lead reviewed and merged both.

## Review notes

- CRC test vectors were checked against `crcdes.pdf` (USB-CRC-WP): every token and data example
  in the paper is a test. That includes the SOF 710h, SETUP addr 15 endp e, and data0
  00 01 02 03 vectors.
- `setup_packet.cpp` had its own little-endian helpers. It now uses `core::byte_order`.
- Contract gaps found while writing the mocks became DD-004 to DD-007.
- `timer_scheduler` service orders due timers by deadline. That costs O(N^2) per call instead
  of Charon's O(N). It is acceptable at the small timer counts used here; revisit if timer
  tables grow.
