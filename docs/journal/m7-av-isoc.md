# M7 — UAC / MIDI / UVC + Isochronous Completion

## Delivered

- UAC1 AC/AS descriptors (header, Input/Output Terminals, Feature Unit), UAC2 Clock
  Source, Type I PCM format descriptor, and zero-bandwidth alternate setting 0 validation.
- UAC1 Mute/Volume CUR/MIN/MAX/RES and UAC2 Mute CUR + Volume CUR/RANGE; Clock Source
  sampling CUR/RANGE; explicit feedback codecs (10.14 FS / 16.16 HS).
- USB-MIDI 1.0 32-bit Event Packet encode/decode (Cable + CIN + 3 MIDI bytes).
- UVC 1.5 VC/VS descriptors (IAD collection codes, Camera Terminal, Processing Unit,
  Output Terminal, Uncompressed and MJPEG Format/Frame).
- VS_PROBE_CONTROL / VS_COMMIT_CONTROL negotiation (SET/GET_CUR and Probe
  MIN/MAX/RES/DEF/INFO/LEN; Commit SET/GET_CUR/LEN/INFO).
- Payload header framing (`bHeaderLength` + `bmHeaderInfo` with EOF/FID/PTS/SCR/Error).
- Isochronous completion helpers: no handshake/retry policy, Low-Speed prohibition, and
  High-Speed high-bandwidth DATA0/DATA1/DATA2/MDATA PID selection.

## Verification

- Specs checked with pypdf against `references/specs/uac/audio10.pdf`,
  `frmts10.pdf`, `midi10.pdf`, `Audio2_with_Errata_and_ECN_through_Sep_14_2026.pdf`,
  UVC 1.5 Class / Uncompressed / MJPEG PDFs, and USB 2.0 §5.12.4.2 feedback pages.
- Unit tests: `test_uac`, `test_uvc`, `test_usb` (`isoc_completion`).
