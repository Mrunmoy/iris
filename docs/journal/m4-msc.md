# M4 — Mass storage (BOT + SCSI + partial UASP)

## Delivered

- DD-012: non-EP0 completions and halt-cleared notifications prefer the owning
  `control_handler`, with `device_listener` as fallback.
- BOT 1.0 CBW/CSW codecs, class requests (Bulk-Only Reset / Get Max LUN), and a
  device-side state machine covering thin-diagonal cases plus invalid-CBW reset recovery.
- SCSI block engine for the boot/profile opcode set against a caller-owned `block_store`.
- UASP: Pipe Usage descriptor name recorded; IU codecs marked blocked pending T10 UAS
  (INCITS 471) in `references/`.

## Verification

- `test_msc` unit tests for CBW/CSW, BOT device flows, SCSI read/write, UASP blocked flag.
