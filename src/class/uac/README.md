<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# USB audio and MIDI

UAC1/UAC2 descriptor codecs, addressed Mute/Volume/Clock controls, explicit feedback, and MIDI event packets. GET replies are bounded by the host length and destination; SET volume and frequency round down to the configured resolution after clamping. The volume silence sentinel remains unchanged.

Authoritative manifest IDs: `USB-UAC-1.0`, `USB-UAC-1.0-FRMTS`, `USB-UAC-2.0-PACKAGE` (including Formats 2.0 Table 2-2), `USB-UAC-2.0-CONSOLIDATED-2026`, `USB-MIDI-1.0`, `USB-2.0`.

Tests: `test_uac`. Alternate summaries must contain the actual data endpoint attributes.

## Streaming adapters

`uac_device` implements a UAC2 speaker, microphone, or duplex headset. Supply
`uac_device_config`, caller-owned speaker RX and microphone TX byte storage, the
device stack, and that stack's controller. Register the adapter on its AudioControl
interface and every enabled AudioStreaming interface. Use `0xFF` for a disabled
stream interface. The application supplies matching descriptors with alt 0 (no
endpoints) and alt 1 (isochronous data). The stack opens/closes the endpoints;
submission uses the controller because `device_stack_core` exposes no public
transfer-submission method.

`read_speaker_pcm()` consumes received bytes; `write_mic_pcm()` queues bytes for
the next microphone packets. Both return the actual byte count. Storage is bounded:
RX overflow keeps older bytes and reports `no_buffer`; TX writes can be partial.
Microphone packets are fixed at the configured bytes per service interval and
zero-fill underruns. Applications must keep PCM slot alignment and choose packet
sizes matching the descriptors, channels, subslot size, and sample rate. Queued
microphone bytes should precede stream activation: alt 1 immediately prepares the
first packet. Configuration changes and bus reset discard queued audio.

The optional feedback endpoint emits nominal clock-rate feedback (FS 10.14 or HS
16.16). It does not measure hardware oscillator drift. Mute/volume controls expose
state for application DSP; they do not alter transferred PCM. Sample-rate controls
likewise expose state, without resampling or changing the configured packet size.

`uac_host` registers with `(class=0x01, subclass=0x01, protocol=0xFF)`. It discovers
UAC1/UAC2 Feature Units, UAC2 Clock Sources, and the first active data alternate in
each direction, ignoring explicit feedback endpoints. IAD boundaries and UAC1
AudioControl collections limit discovery to the bound function. Endpoint interval,
packet size, and high-speed transaction multiplier are retained. One driver serves
one function; alternate/format negotiation and adaptive feedback pacing are left to
the application.

Host controls are asynchronous. A successful `set_mute()`, `get_volume()`,
`set_sample_rate()`, or stream start/stop means the request was submitted. Poll the
host until `control_pending()` is false, check `last_error()`, and read `mute()`,
`volume()`, or `sample_rate()` after the corresponding GET. Only one control is
in flight. Streaming becomes active only after successful SET_INTERFACE completion.
`send_speaker_frame()` copies one service interval into owned transfer storage;
`poll_microphone()` requests one interval and `read_mic_pcm()` consumes received
bytes. Each direction permits one outstanding transfer and returns `busy` until
completion. The application schedules successive intervals; this driver does not
provide a real-time scheduler. Stop and unbind cancel pending requests while
retaining buffer ownership until completion. Keep adapters, controllers, and ring
storage alive through cancellation draining. All APIs use the stack's single
context, without allocation, exceptions, or RTTI.

`test_uac_streaming` exercises real host/device stacks and composite descriptors on
`sim_bus`: enumeration, entity controls/readbacks, exact multi-frame stereo PCM in
both directions, silence, bounded overflow, restart, bus reset, disconnect, and
safe discovery of UAC1 high-bandwidth endpoints. Requirements: `USB-UAC-001`,
`USB-UAC-002`; transport contracts: DD-014 and DD-015.
