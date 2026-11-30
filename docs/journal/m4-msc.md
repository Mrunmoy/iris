# M4 — Mass storage (BOT + SCSI + partial UASP)

## Delivered

- DD-012 folded in M4: non-EP0 completions and halt-cleared notifications go to the
  owning `control_handler` first, with `device_listener` as a compatibility fallback.
- BOT 1.0 (`usbmassbulk_10.pdf`): CBW/CSW codecs, Bulk-Only Reset / Get Max LUN,
  meaningful/valid CBW checks, invalid-CBW reset recovery via `bot_endpoint_control`,
  and the host/device data-transfer matrix (thin diagonal plus mismatch cases).
- SCSI block engine (`scsi_block_device` + `block_store`) for the boot/profile opcode
  set with ASC/ASCQ from T10 listings.
- UASP: Pipe Usage `bDescriptorType = 0x24` from Mass Storage Overview Table 4; CTS
  pipe IDs recorded; IU codecs blocked pending T10 UAS (INCITS 471).

## Verification

- `ctest -R 'bot_|scsi_|uasp_'` under `build/host-debug`.
