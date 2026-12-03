# `iris::msc` — USB Mass Storage Class (BOT + UASP + SCSI block)

Device-side Mass Storage Class transports (Bulk-Only and USB Attached SCSI), the SCSI
block command engine they share, and a host-side Bulk-Only class driver (`msc_host`). Zero heap allocation, `-fno-exceptions -fno-rtti`, every
error code propagated.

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
| `USB-MSC-UASP-1.0` (USB-UAS-1.0) | UASP 1.0 | Pipe Usage descriptor name (Table 1), 4-pipe model |
| `INCITS-UAS` | T10 UAS (INCITS 471) | Paywalled — implemented from DD-016 secondary references (below) |
| `T10-SPC` / `T10-SBC` | ANSI/INCITS SPC / SBC | Paywalled — implemented from DD-016 secondary references (below) |

### DD-016 secondary references (paywalled T10 UAS / SPC / SBC)

Per `docs/DESIGN_DECISIONS.md` DD-016, the following wire formats are implemented against
upstream Linux kernel sources because the normative ANSI/INCITS documents are paywalled.
Every affected struct, codec, and command carries a provenance comment in the source.

| Linux source | Used for |
|---|---|
| `include/linux/usb/uas.h` | IU IDs (`IU_ID_*`), `struct command_iu` / `sense_iu` / `response_iu` / `task_mgmt_iu`, TMF codes (`TMF_*`), response codes (`RC_*`), pipe IDs, Pipe Usage descriptor |
| `drivers/usb/storage/uas.c` | Host-side use of tags (1..FFFEh), additional-CDB-length encoding, LUN encoding |
| `drivers/usb/gadget/function/f_tcm.c` | Device-side UASP flow (READ READY / WRITE READY then SENSE), `len & ~3` masking |
| `include/scsi/scsi_proto.h` | Opcodes `42h`/`88h`/`8Ah`/`9Eh`, `SAI_READ_CAPACITY_16`, SAM status codes |
| `drivers/usb/gadget/function/f_mass_storage.c` | INQUIRY / MODE SENSE / READ CAPACITY response layouts, Caching mode page |
| `drivers/target/target_core_spc.c`, `target_core_sbc.c` (driven by `f_tcm.c`) | VPD 00h/80h/83h layouts, READ CAPACITY(16) data, UNMAP parameter-list parsing |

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
| 12h | INQUIRY | 6 | Di ≤ 36 | Product ID `"VIRTUAL DISK    "` (16 ASCII chars, no NUL); PAGE CODE ≠ 0 without EVPD → 24h |
| 12h (EVPD) | INQUIRY VPD | 6 | Di ≤ 36 | 00h supported pages `[00 00 00 03 00 80 83]`; 80h Unit Serial Number (default `IRIS-MSC-0000001`, `set_serial_number()`); 83h T10 Vendor ID designator (ASCII, `"IRIS    VIRTUAL DISK    "`); other pages → 24h (DD-016) |
| 1Ah | MODE SENSE(6) | 6 | Di ≤ 56 | Header WP bit; pages 05h, 08h, 3Fh (= 05h + 08h) |
| 5Ah | MODE SENSE(10) | 10 | Di ≤ 40 | 8-byte header (WP = byte 3 bit 7); pages 05h, 08h, 3Fh (= 05h only, see below); PC = changeable → zero mask, PC = saved → 39h/00h |
| 1Bh | START STOP UNIT | 6 | Dn | `block_store::start_stop()`; eject while prevented → 53h/02h |
| 1Eh | PREVENT ALLOW MEDIUM REMOVAL | 6 | Dn | `block_store::set_prevent_removal()` |
| 35h | SYNCHRONIZE CACHE(10) | 10 | Dn | `block_store::flush()` |
| 23h | READ FORMAT CAPACITIES | 10 | Di ≤ 12 | Descriptor 02h (formatted) / 03h (no cartridge) |
| 25h | READ CAPACITY(10) | 10 | Di 8 | Requires medium, `block_count() > 0`, `block_size() > 0` |
| 28h / 2Ah | READ(10) / WRITE(10) | 10 | Di / Do | Medium, write protect (DATA PROTECT 07h/27h), LBA range (21h), 64-bit checked length (24h on > 4 GiB) |
| 9Eh / 10h | READ CAPACITY(16) | 16 | Di ≤ 32 | 64-bit last LBA, block length, protection/exponent bytes 0; 32-bit allocation length; other service actions → 24h (DD-016) |
| 88h / 8Ah | READ(16) / WRITE(16) | 16 | Di / Do | 64-bit LBA, 32-bit count, overflow-safe 64-bit range check, streamed via `read_blocks64()` / `write_blocks64()` (DD-016) |
| 42h | UNMAP | 10 | Do ≤ 136 | 8-byte header + up to 8 × 16-byte descriptors; all descriptors validated before any `unmap_blocks()`; write protect 27h; LBA range 21h; length 1..7 or > 136 → 1Ah; ANCHOR → 24h; length 0 → Dn (DD-016) |

CDBs longer than the minimum are accepted (Boot spec CDBs are PAD-ded to 12 bytes).

**Mode pages.** Caching page 08h is `[08h, 12h, WCE (bit 2) | RCD (bit 0), 0…]` (20 bytes),
WCE from `block_store::write_cache_enabled()`. No block descriptors are returned, so DBD is
honoured trivially. "Return all pages" (3Fh) differs by CDB: MODE SENSE(10) is pinned by
USB-MSC-BOOT-1.0 §4.1.1 to a 28h-byte answer (Mode Data Length 26h, FDMP only), so it stays
Boot-conformant; MODE SENSE(6) is not covered by the Boot spec and returns 05h + 08h per SPC,
which Linux usb-storage relies on (it reads WCE through 3Fh).

**LBA64.** All block I/O goes through the 64-bit `block_store` hooks. Their defaults forward
to the 32-bit API, so existing stores keep working unchanged. When `block_count64()` exceeds
2^32, READ CAPACITY(10) reports last LBA `FFFFFFFFh` so the host switches to READ
CAPACITY(16).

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

All wire layouts follow DD-016 (`include/linux/usb/uas.h`); multi-byte fields are big-endian.

| IU | ID | Size | Codec |
|---|---|---|---|
| COMMAND | 01h | 32 | `command_iu` — tag (1..FFFEh), prio/attr, additional CDB length (bits 7..2; non-zero → `unsupported`), 8-byte LUN, 16-byte CDB |
| SENSE | 03h | 16 + len | `sense_iu` — tag, status qualifier, status (GOOD 00h, CHECK CONDITION 02h, BUSY 08h, RESERVATION CONFLICT 18h, TASK SET FULL 28h), length ≤ 18, fixed-format sense |
| RESPONSE | 04h | 8 | `response_iu` — tag, 3-byte additional info, response code (00h/02h/04h/05h/08h/09h/0Ah) |
| TASK MANAGEMENT | 05h | 16 | `task_management_iu` — tag, function, task tag, LUN |
| READ READY | 06h | 4 | `read_ready_iu` — tag |
| WRITE READY | 07h | 4 | `write_ready_iu` — tag |

Pipe Usage descriptor: `[bLength = 4, bDescriptorType = 24h, bPipeID, bReserved = 0]`.

#### `uasp_device` — bounded 4-pipe tagged engine

```mermaid
sequenceDiagram
    participant H as Host
    participant C as Command pipe
    participant S as Status pipe
    participant D as Data-In / Data-Out
    H->>C: COMMAND IU (tag T)
    alt Dn
        C-->>S: SENSE IU (T)
    else Di
        C-->>S: READ READY (T)
        D-->>H: pull_data_in(T) …
        D-->>S: SENSE IU (T)
    else Do
        C-->>S: WRITE READY (T)
        H->>D: feed_data_out(T) …
        D-->>S: SENSE IU (T)
    end
```

- **Tags**: up to `k_max_tags = 8` commands can be in a data phase at once, serviced in any
  order. Block READ/WRITE data streams straight between the caller's buffer and the store in
  whole-block chunks. Non-block Di responses (INQUIRY, MODE SENSE, …) and Do parameter lists
  (UNMAP) are staged in a per-tag buffer of `k_response_capacity` (136) bytes, so tags sharing
  a LUN never clobber each other. When another tag has used the LUN, a block stream re-arms
  its CDB with `begin()`, which only validates and records the LBA for READ/WRITE.
- **Status pipe**: FIFO ring of `k_status_queue_depth = 24` compact entries, encoded on
  `pull_status_iu()`. Each active tag reserves room for its final SENSE IU, so completions are
  never dropped. When the queue is full, `feed_command_iu()` returns `queue_full` and the IU
  is not processed.
- **Rejections** (all reported on the Status pipe): unknown IU ID or undecodable IU → RESPONSE
  INVALID IU (02h); tag already active → OVERLAPPED TAG ATTEMPTED (0Ah); LUN out of range or
  multi-level → INCORRECT LUN (09h); tag table full → SENSE TASK SET FULL (28h).
- **CHECK CONDITION** SENSE IUs carry the 18-byte fixed-format sense (70h, key, ASC/ASCQ)
  taken from the LUN's `scsi_block_device`.
- **Task management**: ABORT TASK (withdraws the tag's pending ready IU; an aborted task gets
  no SENSE), ABORT TASK SET / CLEAR TASK SET / LOGICAL UNIT RESET (all tags on the LUN),
  I_T NEXUS RESET (all tags), QUERY TASK / QUERY TASK SET (SUCCEEDED if active, else
  COMPLETE). CLEAR ACA, QUERY ASYNC EVENT, and unknown functions → NOT SUPPORTED (04h).
- **LUNs**: single `scsi_block_device&` or a table of up to 16 (`std::span<scsi_block_device*
  const>`). Single-level peripheral / flat LUN addressing.
- `on_bus_reset()` drops every tag and pending Status pipe IU.

### `msc_host` (`msc_host.hpp`) — host-side BOT class driver

`iris::host::class_driver` for USB flash drives and other BOT block devices. Register it for
`(08h, 06h, 50h)`; transfers go through `host_stack_core::submit_class_transfer()` (DD-014).
Exactly one request is in flight, so CBW → Data → CSW ordering is strict.

```mermaid
stateDiagram-v2
    [*] --> get_max_lun: on_bound (Bulk-IN/OUT discovered)
    get_max_lun --> inquiry: LUN or STALL → 0 (BOT §3.2)
    inquiry --> test_unit_ready: vendor / product / revision
    test_unit_ready --> test_unit_ready: CHECK CONDITION → REQUEST SENSE (≤ 8 attempts)
    test_unit_ready --> read_capacity: GOOD
    read_capacity --> read_capacity: last LBA FFFFFFFFh → READ CAPACITY(16)
    read_capacity --> ready
    test_unit_ready --> failed: attempts exhausted
    ready --> busy: read_blocks / write_blocks / request_sense / reset_recovery
    busy --> ready: on_operation_complete
```

- **Bring-up**: Get Max LUN (STALL → `max_lun() == 0`), INQUIRY (`vendor_id()`,
  `product_id()`, `revision()`), TEST UNIT READY with REQUEST SENSE on CHECK CONDITION
  (bounded by `k_max_ready_attempts`, then `failed` / `not_configured`), READ CAPACITY(10) and,
  when the last LBA is `FFFFFFFFh`, READ CAPACITY(16) (DD-016) → `block_count64()`,
  `block_size()`, `msc_host_listener::on_ready()`.
- **Block I/O**: `read_blocks()` (READ(10), Bulk-IN data), `write_blocks()` (WRITE(10),
  Bulk-OUT data), `request_sense(lun)`. Asynchronous: buffers stay caller-owned until
  `on_operation_complete()`. A failed CSW returns `io_error` (fetch sense next).
- **CSW validation** (§6.3): 13 bytes, `USBS`, matching tag, status ≤ 2, residue ≤
  `dCBWDataTransferLength`. Anything else, a STALLed CBW, a Phase Error, a second CSW STALL,
  or a transport fault runs Reset Recovery and reports `transaction_error`.
- **STALL handling**: a STALLed data stage → ClearFeature(ENDPOINT_HALT) on that pipe, then the
  CSW (§6.7.2/§6.7.3); a STALLed CSW → clear Bulk-IN and retry the CSW once (§5.3.3 Fig. 2).
- **Reset Recovery** (§5.3.4, also `reset_recovery()`): Bulk-Only Mass Storage Reset (FFh) →
  ClearFeature(HALT) Bulk-IN → ClearFeature(HALT) Bulk-OUT.
- `on_unbound()` cancels the in-flight request; the cancelled completion is absorbed.

## Tests

`src/class/msc/tests/` (`test_msc`):

- `test_bot_cbw.cpp` — CBW/CSW codecs.
- `test_bot_device.cpp` — class requests, all thirteen cases (CSW status, residue,
  halt counts, storage integrity), multi-block streaming (4 and 8 blocks), Reset Recovery,
  out-of-phase CBWs, halt-failure propagation, multi-LUN, completion hooks.
- `test_scsi_block.cpp` — plan purity and per-opcode lengths, CDB length validation,
  INQUIRY, REQUEST SENSE truncation, MODE SENSE(6/10), capacity commands, missing medium,
  write protect, overflow, backend error mapping, non-data hooks; VPD 00h/80h/83h
  (allocation length, serial setter), Caching page 08h / 3Fh / changeable mask, READ
  CAPACITY(10) clamping on a > 2 TB store, READ CAPACITY(16), READ(16)/WRITE(16) beyond
  2^32 blocks and 64-bit wrap, UNMAP (streamed list, write protect, LBA range, list
  validation, backend errors).
- `test_uasp.cpp` — Pipe Usage descriptor; all six IU codecs (byte layout, round trip,
  truncated / wrong-ID / reserved-tag rejection); `uasp_device` Dn/Di/Do flows, concurrent
  out-of-order tagged READ/WRITE/READ(16), per-tag buffering, TASK SET FULL, status queue
  bound, OVERLAPPED TAG, INCORRECT LUN, INVALID IU, CHECK CONDITION with 18-byte sense,
  mid-stream read errors, UNMAP over UASP, ABORT TASK, ABORT TASK SET, I_T NEXUS RESET,
  LOGICAL UNIT RESET (multi-LUN), QUERY TASK / QUERY TASK SET, unsupported TMFs, bus reset.

`test_msc_host_integration` — `host_stack` + `msc_host` ↔ `device_stack` + `bot_device` +
`scsi_block_device` over `sim_bus`: full bring-up (`"IRIS    "` / `"VIRTUAL DISK    "`,
READ CAPACITY(10)), WRITE(10) of 1,024 bytes verified in the `block_store` and READ(10)
byte-for-byte readback, Bulk-IN STALL on an out-of-range READ (clear halt → failed CSW →
REQUEST SENSE LBA OUT OF RANGE), invalid-CBW halt → automatic Reset Recovery, explicit
`reset_recovery()`, Get Max LUN STALL, absent medium (bounded TUR/REQUEST SENSE), READ
CAPACITY(16) on a 2^33-block store, disconnect while busy, and descriptor rejection.
