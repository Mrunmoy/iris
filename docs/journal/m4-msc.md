# M4 — Mass storage (BOT + SCSI + partial UASP)

## Delivered

- DD-012 folded in M4: non-EP0 completions and halt-cleared notifications go to the
  owning `control_handler` first, with `device_listener` as a compatibility fallback.
- BOT 1.0 (`usbmassbulk_10.pdf`): CBW/CSW codecs, Bulk-Only Reset / Get Max LUN,
  meaningful/valid CBW checks, full invalid-CBW Reset + Bulk-IN/Bulk-OUT halt-clear
  recovery via `bot_endpoint_control`, side-effect-free `plan()` resolving all 13
  host/device data-transfer matrix cases, and multi-block streaming.
- SCSI block engine (`scsi_block_device` + `block_store`) for the boot/profile opcode
  set including `MODE SENSE(10)`, short `REQUEST SENSE` truncation, write-protect &
  missing-medium handling, and ASC/ASCQ from T10 listings.
- UASP: Pipe Usage `bDescriptorType = 0x24` (`[len, type, pipe_id, reserved]`) from
  Mass Storage Overview Table 4; IU codecs blocked pending T10 UAS (INCITS 471).

## Verification

- `ctest -R 'bot_|scsi_|uasp_'` under `build/host-debug`.
