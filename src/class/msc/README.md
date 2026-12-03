# `iris::msc` — USB Mass Storage Class (BOT + SCSI block)

Device-side Mass Storage Class transport and SCSI block command engine. Zero heap
allocation, `-fno-exceptions -fno-rtti`, every error code propagated.

## Authoritative specifications

All IDs refer to `docs/SPEC_MANIFEST.md`; the raw documents live in `references/` and are
never committed.

| Manifest ID | Document | Used for |
|---|---|---|
| `USB-MSC-OVERVIEW-1.4` (USB-MSC-OVW-1.4) | MSC Specification Overview 1.4 | Subclass/protocol codes, Pipe Usage `bDescriptorType` 24h (Table 4) |
| `USB-MSC-BOT-1.0` | Bulk-Only Transport 1.0 (`usbmassbulk_10.pdf`) | CBW/CSW (Tables 5.1–5.3), class requests (§3.1–§3.2), Reset Recovery (§5.3.4), valid/meaningful CBW (§6.2), error classes (§6.6), thirteen cases (§6.7, Table 6.1) |
| `USB-MSC-BOOT-1.0` | MSC Bootability 1.0 | INQUIRY (§3.1), READ(10) (§3.2), REQUEST SENSE (§3.3), TEST UNIT READY (§3.4), MODE SENSE(10) + Flexible Disk Page (§4.1), READ CAPACITY (§4.2), WRITE(10) (§6.3) |
| `USB-MSC-UFI-1.0` | UFI Command Specification 1.0 | Mode parameter header WP bit (Table 16), Flexible Disk Page (Table 19), READ FORMAT CAPACITIES capacity list (Tables 31–33), sense keys (Table 50) |
| `T10-SCSI-OPCODES` | T10 numeric opcode list | Operation codes |
| `T10-SCSI-ASC` | T10 numeric ASC/ASCQ list | Additional sense codes |
| `USB-MSC-UASP-1.0` (USB-UAS-1.0) | UASP 1.0 | Pipe Usage descriptor name (Table 1) |
| `INCITS-UAS` | T10 UAS (INCITS 471) | **Blocked** (membership/paywall) — see below |

## Components

### `scsi_block_device` (`scsi_block.hpp`)

Three-step execution so a transport can resolve host/device disagreement before any
side effect:

1. `plan(cdb) const` — pure: returns `scsi_command_plan { valid_cdb, direction (Dn/Di/Do),
   device_length }`. Commands that would fail before moving data plan as Dn.
2. `begin(cdb)` — updates sense, runs non-data commands, stages small Di responses.
3. `read_chunk(offset, out)` / `write_chunk(offset, in)` — stream the data phase in
   block-aligned chunks (`transfer_granularity()`); `execute(cdb, data)` wraps all three.

| Opcode | Command | Min CDB | Data | Notes |
|---|---|---|---|---|
| 00h | TEST UNIT READY | 6 | Dn | NOT READY / MEDIUM NOT PRESENT without medium |
| 03h | REQUEST SENSE | 6 | Di ≤ 18 | Honours allocation length; a truncated read returns the prefix and keeps the sense; Additional Sense Length stays 10 |
| 12h | INQUIRY | 6 | Di ≤ 36 | Product ID `"VIRTUAL DISK    "` (16 ASCII chars, no NUL); EVPD rejected |
| 1Ah | MODE SENSE(6) | 6 | Di ≤ 36 | Header WP bit; page 05h / 3Fh |
| 5Ah | MODE SENSE(10) | 10 | Di ≤ 40 | 8-byte header (WP = byte 3 bit 7), Flexible Disk Page 05h; PC = changeable → zero mask, PC = saved → 39h/00h |
| 1Bh | START STOP UNIT | 6 | Dn | `block_store::start_stop()`; eject while prevented → 53h/02h |
| 1Eh | PREVENT ALLOW MEDIUM REMOVAL | 6 | Dn | `block_store::set_prevent_removal()` |
| 35h | SYNCHRONIZE CACHE(10) | 10 | Dn | `block_store::flush()` |
| 23h | READ FORMAT CAPACITIES | 10 | Di ≤ 12 | Descriptor 02h (formatted) / 03h (no cartridge) |
| 25h | READ CAPACITY(10) | 10 | Di 8 | Requires medium, `block_count() > 0`, `block_size() > 0` |
| 28h / 2Ah | READ(10) / WRITE(10) | 10 | Di / Do | Medium, write protect (DATA PROTECT 07h/27h), LBA range (21h), 64-bit checked length (24h on > 4 GiB) |

CDBs longer than the minimum are accepted (Boot spec CDBs are PAD-ded to 12 bytes).

Backend errors map to sense data: `disconnected`/`not_configured` → NOT READY 3Ah,
`busy`/`would_block`/`timeout` → NOT READY 04h, `unsupported` → DATA PROTECT 27h,
`invalid_argument`/`not_found`/`overflow` → ILLEGAL REQUEST 21h, anything else → MEDIUM
ERROR (11h read, 0Ch write/flush).

### `bot_device` (`bot.hpp`)

```mermaid
stateDiagram-v2
    [*] --> idle
    idle --> data_in: CBW (cases 5, 6)
    idle --> data_out: CBW (cases 11, 12)
    idle --> status: CBW (cases 1–4, 7–10, 13)
    data_in --> status: last chunk acknowledged / read error
    data_out --> status: Do processed / write error
    status --> csw_in_flight: pull_bulk_in (CSW)
    csw_in_flight --> idle: on_csw_sent / next CBW
    idle --> recovery_wait_reset: invalid or non-meaningful CBW
    data_in --> recovery_wait_reset: CBW out of phase
    status --> recovery_wait_reset: CBW out of phase
    recovery_wait_reset --> recovery_wait_halt_clear: Mass Storage Reset
    recovery_wait_halt_clear --> idle: Bulk-IN and Bulk-OUT halts cleared
```

- **Thirteen cases** are resolved from `plan()` before `begin()` runs, so cases 2, 3, 7,
  8, 10 and 13 never touch storage. Phase Error residues: 0 for cases 2/3, H for 7/8/10/13.
  Cases 7 and 8 STALL Bulk-IN without sending data.
- **Streaming**: Data-In chunks are written straight into the caller's IN buffer
  (rounded down to whole blocks); Data-Out is staged through a 512-byte buffer
  (`k_bot_staging_bytes`) and committed per block group, so transfers of any length stream.
  Block sizes must not exceed the staging buffer for WRITE(10).
- **Residues** count bytes actually sent/committed, so a write that fails before the first
  block reports the full `dCBWDataTransferLength`.
- **Halts**: every `halt_bulk_in()`/`halt_bulk_out()` result is checked; a failed STALL
  is treated as an internal device error (§6.6.2) and the error is returned.
- **Reset Recovery** (§5.3.4, §6.6.1): an invalid CBW halts both pipes; CBWs are rejected
  and early CLEAR_FEATUREs are re-halted until the Mass Storage Reset, after which both
  Bulk-IN and Bulk-OUT halt-cleared notifications are required.
- **Class requests** compare the full 16-bit `wIndex` with the interface number.
- **LUNs**: one `scsi_block_device` per LUN (bounded table of up to 16); Get Max LUN
  returns `lun_count() - 1`.
- **Completion-aware**: payloads from `pull_bulk_in()` must be acknowledged with
  `on_data_in_sent()` / `on_csw_sent()` (or a `transfer_complete` event via
  `on_transfer_complete()`). `on_bus_reset()` and `on_configuration_changed()` abort the
  command and clear halt bookkeeping.

### UASP (`uasp.hpp`)

Only the Pipe Usage class-specific descriptor is encoded:
`[bLength = 4, bDescriptorType = 24h, bPipeID, bReserved = 0]`.

**Deferred:** UAS Information Unit codecs (COMMAND, SENSE, RESPONSE, TASK MANAGEMENT,
READ READY, WRITE READY). Their IDs and field layouts are defined only by T10 UAS
(`INCITS-UAS`, INCITS 471), which is a normative blocker: it requires T10 membership or
purchase and is not in `references/`. `uasp::iu_codecs_available()` returns `false` until
it is.

## Tests

`src/class/msc/tests/` (`test_msc`):

- `test_bot_cbw.cpp` — CBW/CSW codecs.
- `test_bot_device.cpp` — class requests, all thirteen cases (CSW status, residue,
  halt counts, storage integrity), multi-block streaming (4 and 8 blocks), Reset Recovery,
  out-of-phase CBWs, halt-failure propagation, multi-LUN, completion hooks.
- `test_scsi_block.cpp` — plan purity and per-opcode lengths, CDB length validation,
  INQUIRY, REQUEST SENSE truncation, MODE SENSE(6/10), capacity commands, missing medium,
  write protect, overflow, backend error mapping, non-data hooks.
- `test_uasp_blocked.cpp` — Pipe Usage wire layout and the IU blocker.
