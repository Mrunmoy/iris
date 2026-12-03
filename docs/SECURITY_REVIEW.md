# Iris Security Review

## 1. Threat Model & Hardening Invariants

- All bytes arriving from any USB host, USB device, controller register window, or USB/IP TCP socket are treated as **untrusted, adversarial input**.
- Every wire parser validates buffer bounds using subtraction-safe arithmetic (preventing 32-bit `size_t` wraparound on embedded ARM targets), forbids raw pointer-to-packed-struct casts (`reinterpret_cast`), forbids unchecked signed-to-unsigned conversions (`-Wconversion -Wsign-conversion -Werror`), and bounds every loop and recursion/stack depth statically.
- Dynamic heap allocation, C++ exceptions, and RTTI are prohibited across all 15 static library targets and enforced automatically via `tools/check_no_alloc.py` on x86_64, ARM Cortex-M4F, and ARM Cortex-A9.
- Every `[[nodiscard]]` error return is checked or propagated — zero `(void)` casts silencing errors exist anywhere in `src/`, `fuzz/`, `bench/`, `usblab/`, or `tests/` (enforced in CI).

## 2. Per-Module Security Audit Matrix

| Module | Review Status | Key Security Mitigations | Open Findings |
| :--- | :--- | :--- | :--- |
| **Core (`src/core/`)** | Audited | Fixed-capacity `fixed_vector`/`ring_buffer`/`object_pool` with generational handles, overflow-checked `byte_order` span accessors, non-recursive bounded `event_bus`, wrap-safe `timer_scheduler`, zero heap allocation | None |
| **USB Core (`src/usb/`)** | Audited | PID check-nibble verification, CRC5/CRC16 bit-level checks, bounded descriptor walker rejecting `bLength < 2` and truncated trees, speed-specific endpoint MPS/`bInterval` validation, atomic composite IAD builder with descriptor-body walking and `bmAttributes` bit-7 enforcement | None |
| **Device Stack (`src/device/`)** | Audited | EP0 SETUP abort & ZLP framing, mutually exclusive endpoint completion ownership (no double-free / double-resubmit of DMA buffers), `TEST_MODE` error propagation before listener notification, bounded 16-EP table | None |
| **Host Stack, Hub & OTG (`src/host/`, `src/otg/`)** | Audited | Bus-wide address-0 enumeration lock, DD-014 bounded class-transfer ownership table cancelling orphaned transfers on disconnect, bounded 512 B config descriptor check, `hub_host` disconnect teardown, checked 64-bit bandwidth math, normative OTG SRP/HNP timers & `ClearFeature(b_hnp_enable)` prohibition | None |
| **Hardware Drivers (`src/drivers/`)** | Audited | ChipIdea `chipidea_hcd`/`chipidea_dcd` (SUTW tripwire loop, bounded reset/flush timeouts, completion reservation before DMA submit, cache maintenance hooks, static_assert on aligned DMA layouts); DWC2 `dwc2_hcd`/`dwc2_dcd` (strict `HCTSIZ`/`HCDMA`-before-`HCCHAR.CHENA` ordering, `DEACH`/`EPDIS` quiescence, deferred `SET_ADDRESS` until EP0 Status IN); xHCI port-0 guard | Secondary provenance per DD-016 (`KNOWN_LIMITATIONS.md`) |
| **MSC BOT, UASP & SCSI (`src/class/msc/`)** | Audited | Side-effect-free `plan()` resolves all 13 BOT cases before storage mutation, 64-bit `count * block_size` & `lba + count` overflow guards on `READ(16)`/`WRITE(16)`/`UNMAP`, bounded 8-tag UASP engine rejecting overlapped/zero/0xFFFF tags and invalid LUNs, `msc_host` CSW residue/signature validation + Reset Recovery | None |
| **CDC & RNDIS (`src/class/cdc/`, `src/class/rndis/`)** | Audited | NCM NDP cycle/depth (16) and header/NDP overlap guards, `NCM1` CRC-32 verification, EEM reserved-bit rejection & CRC/sentinel check, RNDIS subtraction-only 32-bit-safe `PACKET_MSG` bounds validation & state gating, bounded host/device notification & response queues | None |
| **HID & DFU (`src/class/hid/`, `src/class/dfu/`)** | Audited | Bounded HID Push/Pop stack (depth 8), 32-bit Report Size/Count without truncation, Report ID 0 rejection, `hid_host` bounded report descriptor fetch (256 B), DFU firmware-validity invalidation on first `DNLOAD` preventing corrupt-firmware boot after mid-download abort/reset | None |
| **UAC / MIDI / UVC (`src/class/uac/`, `src/class/uvc/`)** | Audited | Strict `bmRequestType` direction, interface/entity/channel, and `wLength` validation; volume/frequency range clamping; bounded `pcm_ring` without overflow; UVC 1.1/1.5 Probe/Commit capability clamping, `uvc_host` header-length/ERR/overflow guards on untrusted video payloads | None |
| **USB/IP & UsbLab (`src/usbip/`, `usblab/`)** | Audited | Protocol version & status validation on `OP_REQ_IMPORT`, strict NUL-terminated busid length checks, zeroed `RET_SUBMIT` padding, bounded 16-entry pending-URB table with unlink suppression, shell-quoted UsbLab CLI commands | None |

## 3. Fuzzing & Sanitizer Coverage

All 8 untrusted wire-parser groups are covered by dedicated `LLVMFuzzerTestOneInput` harnesses in [`fuzz/`](../fuzz/README.md):

| Harness | Exercised Parsers & Invariants |
| :--- | :--- |
| `fuzz_setup_packet` | 8-byte SETUP codec + round-trip check, USB PID check-nibble, Token & SOF CRC5 decode/re-encode |
| `fuzz_descriptors` | Bounded descriptor walker + Device, Configuration, Interface, Endpoint, IAD, BOS, USB 2.0 Ext codecs |
| `fuzz_bot_cbw` | 31-byte CBW & 13-byte CSW codecs, all 6 UASP Information Unit codecs + `uasp_device::feed_command_iu()`, and SCSI `plan()`/`execute()` (including VPD, `READ(16)`, `UNMAP`) |
| `fuzz_ncm_ntb` | NCM NTB16 & NTB32 multi-datagram + chained NDP walks, EEM transfer loop, CDC functional descriptors |
| `fuzz_rndis` | RNDIS `PACKET_MSG`, `INITIALIZE`, `KEEPALIVE`, `QUERY`/`SET`, and `rndis_device::process_command` |
| `fuzz_hid_report` | HID descriptor decode + Report Descriptor parser (short/long items, Main/Global/Local, Push/Pop) |
| `fuzz_uac_uvc` | UAC 1.0/2.0 descriptors + feedback + MIDI, UVC 1.1/1.5 Probe/Commit + payload header + descriptors |
| `fuzz_usbip` | `op_common`, `OP_REQ_IMPORT`, `usb_device`, `usb_interface`, `CMD_SUBMIT`, `CMD_UNLINK`, `iso_packet_descriptor` |

- **CI Deterministic Mutation Smoke (`host-debug` & `host-sanitizers`):** Every CI run executes **18,673** deterministic seed, mutated-seed, and pseudo-random inputs across all 8 harnesses under ASan + UBSan.
- **Coverage-Guided Clang libFuzzer (`-DIRIS_ENABLE_LIBFUZZER=ON`):** All parser libraries are compiled with `-fsanitize=fuzzer-no-link,address,undefined` so coverage feedback drives deep parser branches. Verified locally with Clang 17 across 65,000+ runs including all 6 UASP IUs and SCSI SBC extras (0 crashes, 0 UB, 0 leaks) and build-checked in CI on every push/PR.
