# DWC2 host-channel seam

USB transfer semantics follow manifest `USB-2.0`; see `docs/SPEC_MANIFEST.md`.
The register offsets and PID fields use the standard Synopsys DWC_otg 2.0 host
channel map. A vendor TRM is not bundled in `references/`; EHCI is not a source
for this register layout. Integrators must verify their core revision's TRM.

Programming validates address, endpoint, transfer size, packet count and the
11-bit maximum packet field. Zero-length transfers use one packet. HCTSIZ and
HCDMA are written through volatile access before HCCHAR enables the channel.
The caller supplies accessible DMA storage and platform memory/cache ordering.
