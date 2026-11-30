# M3 — Host stack, OTG/EH, controller drivers

## Delivered

- Frozen M3 contracts: `host_stack`, `host_listener`, `class_driver`, `bandwidth_scheduler`,
  `hub`, `otg_descriptor`, `otg_fsm`; `device_controller::enter_test_mode` (DD-011).
- Host enumerator over `sim_bus` with debounce, reset recovery, partial device descriptor,
  SET_ADDRESS, configuration, and class-driver bind.
- Periodic bandwidth scheduler (USB-HOST-002) using §5.11.3 estimates and §5.10 caps.
- Hub descriptor / port-status codecs and TT route helper.
- OTG descriptor codec and A/B SRP/HNP state machine unit tests.
- ChipIdea EHCI QH/qTD/iTD/siTD overlays + MMIO doorbell facade; DWC2 host-channel programmer
  against fake register windows.

## Verification

- `host-debug`: 569/569 tests green; `iris_verify_no_alloc` clean across library archives.
- Traceability updated for USB-HOST-001/002, USB-HUB-001/003 (partial), USB-HC-001,
  USB-OTG-001, USB-CH9-006.

## Follow-ups

- Hub status-change interrupt pipe (USB-HUB-002) and full HC schedule walkers.
- Fold remaining hub class request engine when a hub device fixture lands.
