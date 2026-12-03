# USB host

Implements enumeration, periodic admission and bounded hub state using manifest
`USB-2.0` (§§5.5.3, 5.10–5.11, 9.2.6.3, 9.6, 11.12 and 11.23–11.24), and exposes
`USB-HC-XHCI-1.2B` controller seams. Requirement groups: USB-HOST-001/002 and
USB-HUB-001/002. See `docs/SPEC_MANIFEST.md` for authoritative local documents.

Enumeration serializes default-address ownership, observes address recovery,
validates descriptors in a 512-byte buffer and records up to 16 exact interface
bindings per port. A failed submission fails the port rather than retrying forever.
The default port budget is 500 mA. Cancellation retains transfer storage until its
completion; a busy stop must be polled/retried before destroying the stack.

Periodic claims reserve worst-case bus time in every frame or microframe, even
for longer intervals. This deliberately conservative policy does not spread
endpoints over phases. Host delay and low-speed hub setup time are configurable
per claim. Hub tracking supports 31 ports and leaves control-transfer execution
and change acknowledgement to the caller.
