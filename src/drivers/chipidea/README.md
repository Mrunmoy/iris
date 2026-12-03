# ChipIdea / EHCI seams

Register and descriptor definitions follow manifest `USB-HC-EHCI-1.0`, especially
Table 2-9, §§3.3–3.6 and Appendix B Figure B-4; see `docs/SPEC_MANIFEST.md`.
Requirement group: USB-HC-001. Volatile operational-register access checks the
window bounds, and the async advance doorbell requires an enabled schedule.

The 64-bit QH contains five extended buffer pointers. Figure B-4 ends at offset
0x43: 68 bytes of hardware data, padded to 96 bytes for 32-byte C++ alignment.
Invalid qTD page/length inputs produce an inactive halted token. DMA allocation,
cache maintenance and platform barriers remain the platform's responsibility.
