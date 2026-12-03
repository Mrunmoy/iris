# Iris workstreams and file ownership

The lead owns the frozen contracts (`docs/ARCHITECTURE.md`) and merges every workstream after
review. Workers run in separate git worktrees, touch only the paths they own, and never commit,
push, or add attribution of any kind; the lead reviews the diff and commits.

| Workstream | Owned paths | Depends on | Milestone |
|---|---|---|---|
| Governance | `docs/`, `CMakeLists.txt`, `cmake/`, `tools/`, `.github/`, frozen headers | — | all |
| Spec audit | `tools/fetch_specs.py`, `docs/SPEC_MANIFEST.md`, `docs/SPEC_TRACEABILITY.md` | corpus | M0 |
| Core | `src/core/` (except frozen headers) | — | M1 |
| USB vocabulary | `src/usb/` (except `types.hpp`) | core | M1 |
| PAL mocks | `src/pal/` (except frozen headers) | core, usb | M1 |
| Descriptor codecs | `src/usb/` (descriptor files only) | core, usb | M2 |
| Device stack | `src/device/` (except frozen headers) | core, usb, pal | M2 |
| Virtual bus | `src/pal/include/iris/pal/sim/`, `src/pal/tests/` (sim tests only) | core, usb, pal | M2 |
| Host stack | `src/host/` (except frozen headers) | core, usb, pal | M3 |
| OTG / EH | `src/otg/` (except frozen headers) | core, usb, host, device | M3 |
| ChipIdea / EHCI | `src/drivers/chipidea/` | pal | M3 |
| DWC2 | `src/drivers/dwc2/` | pal | M3 |
| MSC BOT / SCSI / UASP | `src/class/msc/` | device, host, usb | M4 |
| CDC / RNDIS | `src/class/cdc/`, `src/bridge/` | device, host, usb | M5 |
| HID / DFU | `src/class/hid/`, `src/class/dfu/` | device, host, usb | M6 |
| UAC / MIDI / UVC | `src/class/uac/`, `src/class/midi/`, `src/class/uvc/` | device, host, usb | M7 |
| Composite / USB/IP / UsbLab | `src/usb/composite/`, `src/usbip/`, `usblab/` | device, host, usb | M8 |
| Hardening | `fuzz/`, `bench/`, Tier-2 seams under `src/` | all | M9 |
