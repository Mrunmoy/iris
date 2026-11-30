# Iris Project Handover Document

This document captures the exact state of **Iris** (`/home/mrumoy/sandbox/cpp/usb-stack`) so another agent can seamlessly pick up as Lead Architect without losing context.

---

## 1. Non-Negotiable Project Rules

1. **Zero AI Attribution:** Never include `Co-authored-by`, tool names, or AI references anywhere in commits, PR descriptions, comments, or documentation.
2. **Specification-Driven (No Recollection):**
   - All protocol constants, bit layouts, state transitions, and test vectors must be verified directly against the local authoritative PDFs in `references/` using `pdftotext -layout <pdf> -`.
   - Cite the manifest specification ID, section, and page number in `.cpp` implementation comments and test comments (see [`docs/SPEC_MANIFEST.md`](SPEC_MANIFEST.md) and [`docs/SPEC_TRACEABILITY.md`](SPEC_TRACEABILITY.md)).
   - Never commit anything under `references/` (it is gitignored).
3. **Charon Engineering Discipline ([`docs/CODING_STANDARD.md`](CODING_STANDARD.md)):**
   - C++20, `-fno-exceptions`, `-fno-rtti`, `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow -Werror`.
   - **Zero dynamic allocation** in library targets (`src/`), enforced via `tools/check_no_alloc.py` (`iris_verify_no_alloc`).
   - Caller-owned static pools/containers (`0 B` static `.data + .bss` in libraries).
   - No relative `#include "../"` paths.
   - `clang-format --dry-run --Werror` must pass on all `.hpp`/`.cpp` files.
   - TDD: tests written first, passing under both `host-debug` and `host-sanitizers`, plus ARM cross-compilation (`arm-cortex-m4` and `arm-cortex-a9` via `nix develop .#arm`).
4. **Worker Orchestration & CLI Auth:**
   - Run parallel workers in isolated git worktrees under `/home/mrumoy/sandbox/cpp/iris-wt/<name>` (symlink `references -> /home/mrumoy/sandbox/cpp/usb-stack/references` in each worktree).
   - **Important for Claude Code CLI:** `ANTHROPIC_API_KEY` is set in the shell environment with an empty-credit key and overrides the active subscription login. **Always invoke `claude` with `env -u ANTHROPIC_API_KEY`:**
     ```bash
     env -u ANTHROPIC_API_KEY claude -p --dangerously-skip-permissions "<prompt>"
     ```
   - **Codex CLI:**
     ```bash
     codex exec --sandbox workspace-write --skip-git-repo-check "<prompt>"
     ```
   - Workers never commit or push. The Lead Architect reviews every diff, runs an independent read-only review pass on the PR diff, fixes all findings, and commits cleanly.

---

## 2. What Is Completed and Merged on `main`

- **PR #2 (Merged to `main` — Commit `4de149f`):**
  - Audited all 76 specification entries in [`tools/fetch_specs.py`](../tools/fetch_specs.py) against the actual downloaded documents in `references/`.
  - Removed 3 third-party mirror downloads (`OHCI 1.0a`, `UHCI 1.1`, `ULPI 1.1`) from the local corpus and recorded them under `unavailable_from_official_source` in [`docs/SPEC_MANIFEST.md`](SPEC_MANIFEST.md).
  - Verified [`docs/SPEC_TRACEABILITY.md`](SPEC_TRACEABILITY.md) against local PDFs with page numbers (73 verified packages, 335 local files).
- **PR #1 (Merged to `main` — Commit `ade213e`):**
  - Full **Milestone 1 (Core Infrastructure, USB Vocabulary, CRC5/CRC16, SETUP Codec & PAL Controller Contracts/Mocks)**.
  - 227/227 tests passing under `host-debug` and `host-sanitizers`; GitHub Actions CI green (including Cortex-M4F and Cortex-A9 cross builds; `libiris_usb.a` is 1,024 B on M4F, 1,296 B on A9, 0 B RAM).
  - Architectural decisions DD-001 through DD-010 recorded in [`docs/DESIGN_DECISIONS.md`](DESIGN_DECISIONS.md).

---

## 3. Current Branch & In-Flight Milestone 2 State (`feat/m2-device-framework`)

The main repo (`/home/mrumoy/sandbox/cpp/usb-stack`) is currently on branch `feat/m2-device-framework` at commit `0049b64`:
- Commit `c32be4a`: Froze the M2 device stack interfaces:
  - [`src/device/include/iris/device/descriptor_provider.hpp`](../src/device/include/iris/device/descriptor_provider.hpp)
  - [`src/device/include/iris/device/control_handler.hpp`](../src/device/include/iris/device/control_handler.hpp)
- Commit `0049b64`: Marked `USB-CRC-001` and `USB-CRC-002` as `Implemented & Tested` in [`docs/SPEC_TRACEABILITY.md`](SPEC_TRACEABILITY.md).

### All Three Parallel M2 Worker Worktrees Have Finished Execution (`exit 0`)

Their uncommitted outputs and `REPORT.md` files are ready for Lead review and integration:

#### Worktree 1: `/home/mrumoy/sandbox/cpp/iris-wt/m2-desc` (branch `wt/m2-desc`)
- **Report:** `/home/mrumoy/sandbox/cpp/iris-wt/m2-desc/REPORT.md`
- **Deliverables:**
  - `src/usb/include/iris/usb/ch9.hpp` — Chapter 9 standard request codes (Table 9-4), descriptor types (Table 9-5 + IAD + BOS + Device Capability), feature selectors (Table 9-6), test mode selectors (Table 9-7 + ECN), status bits (§9.4.5).
  - `src/usb/include/iris/usb/descriptors.hpp` & `src/usb/descriptors.cpp` — Explicit byte-order codecs for `device`, `device_qualifier`, `configuration`, `other_speed_configuration`, `interface`, `endpoint`, `string_zero`, `unicode_string` (ASCII + UTF-16LE), `interface_association` (IAD ECN), `bos`, and `usb20_extension` (LPM ECN + errata); bounded configuration descriptor walker; `validate_endpoint(endpoint, speed)` enforcing USB 2.0 §§5.5.3, 5.6.3, 5.7.3, 5.8.3, Table 9-13, and Table 9-14.
  - `src/usb/tests/test_descriptors.cpp` — 33 new tests (261/261 total passing in that worktree).

#### Worktree 2: `/home/mrumoy/sandbox/cpp/iris-wt/m2-device` (branch `wt/m2-device`)
- **Report:** `/home/mrumoy/sandbox/cpp/iris-wt/m2-device/REPORT.md`
- **Deliverables:**
  - `src/device/include/iris/device/device_state.hpp` — USB 2.0 §9.1.1 / Figure 9-1 state enum (`detached`, `attached`, `powered`, `default_state`, `address`, `configured`, `suspended`).
  - `src/device/include/iris/device/control_pipe.hpp` & `src/device/control_pipe.cpp` — EP0 control transfer engine (SETUP → Data → Status, `wLength` truncation, ZLP when `len < wLength` and `len % bMaxPacketSize0 == 0` per §5.5.3, premature SETUP abort per §5.5.5, protocol STALL on error per §8.5.3.4).
  - `src/device/include/iris/device/device_stack.hpp`, `src/device/device_stack.cpp`, `src/device/ch9_handler.cpp`, `src/device/private/ch9_constants.hpp` — Full Chapter 9 standard request dispatcher (`GET_STATUS`, `CLEAR_FEATURE`, `SET_FEATURE` including `DEVICE_REMOTE_WAKEUP`, `ENDPOINT_HALT`, and post-status `TEST_MODE`, `SET_ADDRESS` before status stage per DD-003, `GET_DESCRIPTOR`, `GET/SET_CONFIGURATION`, `GET/SET_INTERFACE`, `SYNCH_FRAME`) and recipient-based routing to registered `control_handler` instances.
  - `src/device/README.md` and 5 test files (`test_device_state.cpp`, `test_control_pipe.cpp`, `test_control_transfers.cpp`, `test_standard_requests.cpp`, `test_request_routing.cpp`) — **256 new tests** (484/484 total passing in that worktree; `libiris_device.a` is 9.9 KB code, 0 B static RAM).

#### Worktree 3: `/home/mrumoy/sandbox/cpp/iris-wt/m2-sim` (branch `wt/m2-sim`)
- **Report:** `/home/mrumoy/sandbox/cpp/iris-wt/m2-sim/REPORT.md`
- **Deliverables:**
  - `src/pal/include/iris/pal/sim/sim_bus.hpp` — Header-only deterministic transfer-level virtual USB 2.0 bus pairing a `sim_device_controller` (`pal::device_controller`) with port 1 of a `sim_host_controller` (`pal::host_controller`), supporting attach/detach, speed negotiation, control/bulk/interrupt packetization, deferred `SET_ADDRESS`, data-toggle tracking, and fault injection (NAK count, CRC error, timeout/drop, babble, mid-transfer disconnect, mid-control bus reset).
  - `src/pal/tests/test_sim_bus.cpp` — 25 new tests (253/253 total passing in that worktree).

---

## 4. Immediate Next Steps to Complete Milestone 2

1. **Inspect & Merge the 3 M2 Worktrees into `/home/mrumoy/sandbox/cpp/usb-stack` (`feat/m2-device-framework`):**
   - Read `REPORT.md` in each of `/home/mrumoy/sandbox/cpp/iris-wt/{m2-desc,m2-device,m2-sim}`.
   - Copy/merge:
     - `m2-desc`: `src/usb/` into `src/usb/`.
     - `m2-device`: `src/device/` into `src/device/`.
     - `m2-sim`: `src/pal/include/iris/pal/sim/` and `src/pal/tests/` into `src/pal/`.
2. **Unify Chapter 9 Constants & Add End-to-End Integration Test:**
   - Replace `src/device/private/ch9_constants.hpp` (or point it at `iris/usb/ch9.hpp`) so `iris::device` uses the canonical constants from `iris/usb/ch9.hpp`.
   - Review the three design notes in `/home/mrumoy/sandbox/cpp/iris-wt/m2-device/REPORT.md` (`device_listener` hook for `TEST_MODE`, non-EP0 transfer completions, and `CLEAR_FEATURE(ENDPOINT_HALT)` notifications; record any newly frozen hooks in `docs/ARCHITECTURE.md` and `docs/DESIGN_DECISIONS.md`).
   - Add an integration test in `src/device/tests/` that runs `iris::device::device_stack` + real `iris::usb` encoded descriptors over `iris::pal::sim::sim_bus` (host controller driving full enumeration + bulk transfer through the virtual bus).
3. **Update Docs & Traceability:**
   - Update [`docs/SPEC_TRACEABILITY.md`](SPEC_TRACEABILITY.md) rows for `USB-PKT-003`, `USB-PKT-004`, `USB-XFER-001`..`005`, `USB-CH9-001`..`006`, `USB-IAD-001`, `USB-LPM-001`.
   - Write `docs/journal/m2-device-framework.md`.
4. **Verify, Independent Review & Merge PR #3:**
   - Run `host-debug`, `host-sanitizers`, `iris_verify_no_alloc`, `iris_report_footprint`, and ARM cross builds (`arm-cortex-m4`, `arm-cortex-a9` via `nix develop .#arm`).
   - Push `feat/m2-device-framework`, open PR #3, run an independent read-only review pass (`codex exec --sandbox read-only ...`), address any findings, and merge PR #3 once GitHub CI is green.
   - Clean up the three M2 worktrees (`git worktree remove ../iris-wt/m2-*`).

---

## 5. Subsequent Milestones (M3–M9)

See [`docs/IMPLEMENTATION_PLAN.md`](IMPLEMENTATION_PLAN.md) for the full roadmap:
- **M3:** Host stack (enumerator, periodic/async bandwidth scheduler, Chapter 11 Hub driver + TT split routing), OTG/EH state machines (`USB_OTG_and_EH_2-0-version 1_1a.pdf`), and target HAL drivers (ChipIdea CI13xxx/EHCI + DWC2).
- **M4:** Mass Storage Class (BOT 1.0 + SCSI block engine; note UASP 1.0 IU formats depend on restricted `INCITS 471` T10 UAS).
- **M5:** CDC (ACM, ECM, NCM 1.0/1.1, EEM 1.0) & RNDIS + Charon `network_interface` bridge.
- **M6:** HID 1.11 + streaming Report Descriptor parser + HUT 1.7 + DFU 1.1 (11-state machine).
- **M7:** UAC 1.0/2.0 + USB-MIDI 1.0/2.0 + UVC 1.1/1.5.
- **M8:** Composite device builder + Linux USB/IP (`usbip_protocol.rst`) + `usblab` (`vhci_hcd` Linux kernel interop suite).
- **M9:** libFuzzer harnesses, Google Benchmark suite vs. TinyUSB, and Tier-2 forward-compatibility seams (`USB 3.2`, `xHCI`).
