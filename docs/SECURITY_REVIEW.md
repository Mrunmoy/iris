# Iris Security Review

## 1. Threat Model & Hardening Invariants

- All bytes arriving from any USB host, USB device, controller register window, or USB/IP TCP socket are treated as **untrusted, adversarial input**.
- Every wire parser validates buffer bounds using subtraction-safe arithmetic (preventing 32-bit `size_t` wraparound on embedded ARM targets), forbids raw pointer-to-packed-struct casts (`reinterpret_cast`), forbids unchecked signed-to-unsigned conversions (`-Wconversion -Wsign-conversion -Werror`), and bounds every loop and recursion/stack depth statically.
- Dynamic heap allocation, C++ exceptions, and RTTI are prohibited across all 15 static library targets and enforced automatically via `tools/check_no_alloc.py` on x86_64, ARM Cortex-M4F, and ARM Cortex-A9.
- Every `[[nodiscard]]` error return is checked or propagated — zero `(void)` casts silencing errors exist anywhere in `src/`, `fuzz/`, `bench/`, `usblab/`, or `tests/` (enforced in CI).

## 2. Per-Module Security Audit Matrix

| Module | Review Status | Key Security Mitigations | Open Findings |
| :--- | :--- | :--- | :--- |
| **Core (`src/core/`)** | Audited (M1, M9) | Fixed-capacity `fixed_vector`/`ring_buffer`/`object_pool` with generational handles, overflow-checked `byte_order` span accessors, non-recursive bounded `event_bus`, wrap-safe `timer_scheduler`, zero heap allocation | None |
| **USB Core (`src/usb/`)** | Audited (M1, M2, M9) | PID check-nibble verification, CRC5/CRC16 bit-level checks, bounded descriptor walker rejecting `bLength < 2` and truncated trees, speed-specific endpoint MPS/`bInterval` validation, atomic composite IAD builder with descriptor-body walking and `bmAttributes` bit-7 enforcement | None |
| **Device Stack (`src/device/`)** | Audited (M2, M9) | EP0 SETUP abort & ZLP framing, mutually exclusive endpoint completion ownership (no double-free / double-resubmit of DMA buffers), `TEST_MODE` error propagation before listener notification, bounded 16-EP table | None |
| **Host Stack, Hub & OTG (`src/host/`, `src/otg/`)** | Audited (M3, M9) | Bus-wide address-0 enumeration lock, cancellation draining before buffer reuse, bounded 512 B config descriptor check (no silent truncation), reset timeout & overcurrent power-off, checked 64-bit bandwidth math, normative OTG SRP/HNP timers & `ClearFeature(b_hnp_enable)` prohibition | None |
| **Controller Seams (`src/drivers/`)** | Audited (M3, M9) | EHCI 32/64-bit layout static assertions + `USBCMD.ASE` doorbell precondition; DWC2 strict write ordering (`HCTSIZ`/`HCDMA` before `HCCHAR.CHENA`), ZLP `PKTCNT=1`, checked 64-bit packet-count math; xHCI port-0 underflow guard | DWC2 vendor TRM not bundled (`KNOWN_LIMITATIONS.md`) |
| **MSC BOT + SCSI (`src/class/msc/`)** | Audited (M4, M9) | Side-effect-free `plan()` resolves all 13 BOT cases BEFORE any storage mutation (eliminates Case 8 / Case 13 data corruption), 64-bit `count * block_size` overflow guard, `medium_present()` & `read_only()` enforcement, full invalid-CBW reset + both-halt-clear recovery | None |
| **CDC & RNDIS (`src/class/cdc/`, `src/class/rndis/`)** | Audited (M5, M9) | NCM NDP cycle/depth (16) and header/NDP overlap guards, `NCM1` CRC-32 verification, EEM reserved-bit rejection & CRC/sentinel check, RNDIS subtraction-only 32-bit-safe `PACKET_MSG` bounds validation & state gating, bounded notification & response queues | None |
| **HID & DFU (`src/class/hid/`, `src/class/dfu/`)** | Audited (M6, M9) | Bounded HID Push/Pop stack (depth 8), 32-bit Report Size/Count without truncation, Report ID 0 rejection, DFU firmware-validity invalidation on first `DNLOAD` preventing corrupt-firmware boot after mid-download abort/reset, wrap-safe 32-bit ms timers | None |
| **UAC / MIDI / UVC (`src/class/uac/`, `src/class/uvc/`)** | Audited (M7, M9) | Strict `bmRequestType` direction, interface/entity/channel, and `wLength` validation; volume/frequency range clamping; MIDI CIN padding; UVC 1.1/1.5 Probe/Commit capability clamping & unsupported extension-header rejection | None |
| **USB/IP & UsbLab (`src/usbip/`, `usblab/`)** | Audited (M8, M9) | Protocol version & status validation on `OP_REQ_IMPORT`, strict NUL-terminated busid length checks, zeroed `RET_SUBMIT` padding, bounded 16-entry pending-URB table with unlink suppression, shell-quoted UsbLab CLI commands | None |

## 3. Fuzzing & Sanitizer Coverage

All 8 untrusted wire-parser groups are covered by dedicated `LLVMFuzzerTestOneInput` harnesses in [`fuzz/`](../fuzz/README.md):

| Harness | Exercised Parsers & Invariants |
| :--- | :--- |
| `fuzz_setup_packet` | 8-byte SETUP codec + round-trip check, USB PID check-nibble, Token & SOF CRC5 decode/re-encode |
| `fuzz_descriptors` | Bounded descriptor walker + Device, Configuration, Interface, Endpoint, IAD, BOS, USB 2.0 Ext codecs |
| `fuzz_bot_cbw` | 31-byte CBW & 13-byte CSW codecs + SCSI `plan()`/`execute()` against bounded in-memory block store |
| `fuzz_ncm_ntb` | NCM NTB16 & NTB32 multi-datagram + chained NDP walks, EEM transfer loop, CDC functional descriptors |
| `fuzz_rndis` | RNDIS `PACKET_MSG`, `INITIALIZE`, `KEEPALIVE`, `QUERY`/`SET`, and `rndis_device::process_command` |
| `fuzz_hid_report` | HID descriptor decode + Report Descriptor parser (short/long items, Main/Global/Local, Push/Pop) |
| `fuzz_uac_uvc` | UAC 1.0/2.0 descriptors + feedback + MIDI, UVC 1.1/1.5 Probe/Commit + payload header + descriptors |
| `fuzz_usbip` | `op_common`, `OP_REQ_IMPORT`, `usb_device`, `usb_interface`, `CMD_SUBMIT`, `CMD_UNLINK`, `iso_packet_descriptor` |

- **CI Deterministic Mutation Smoke (`host-debug` & `host-sanitizers`):** Every CI run executes **17,668** deterministic seed, mutated-seed, and pseudo-random inputs across all 8 harnesses under ASan + UBSan.
- **Coverage-Guided Clang libFuzzer (`-DIRIS_ENABLE_LIBFUZZER=ON`):** All parser libraries are compiled with `-fsanitize=fuzzer-no-link,address,undefined` so coverage feedback drives deep parser branches. Verified locally with Clang 17 across 40,000+ runs (0 crashes, 0 UB, 0 leaks) and build-checked in CI on every push/PR.
