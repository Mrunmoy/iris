# iris::rndis

Device-side RNDIS function: CDC encapsulated control channel, the MS-RNDIS state machine,
the minimal 802.3 OID set, and the PACKET_MSG bulk data plane. No heap, no exceptions.

| Header | Purpose |
|---|---|
| `iris/class/rndis/rndis.hpp` | Message codecs, `rndis_device` control handler, data plane |

## Control channel

- `SEND_ENCAPSULATED_COMMAND` (0x00) feeds the state machine. `GET_ENCAPSULATED_RESPONSE`
  (0x01) dequeues the oldest response from a bounded queue (`k_response_queue_depth` x
  `k_response_capacity` = 4 x 256 bytes). When nothing is pending it returns a single `0x00` byte.
- Each queued response raises one 8-byte `RESPONSE_AVAILABLE` notification
  (`A1 01 00 00 <iface> 00 00 00`), drained via `has_response_available()` /
  `pop_response_available()`.
- The EP0 buffer must hold `k_response_capacity` bytes. Otherwise a response gets cut short.

## State machine (MS-RNDIS §3.2.1)

| State | Entered by | Accepts |
|---|---|---|
| `uninitialized` | construction, HALT, configuration change | INITIALIZE, HALT (no-op) |
| `initialized` | INITIALIZE (v1.0), RESET, packet filter = 0 | all control messages |
| `data_initialized` | `OID_GEN_CURRENT_PACKET_FILTER` != 0 | control + PACKET_MSG |

- INITIALIZE with a version other than 1.0, or a host MaxTransferSize below 44, gets an
  INITIALIZE_CMPLT with a failure status.
- In the `uninitialized` state, any message other than INITIALIZE or HALT is STALLed.
- Once initialized, malformed or unknown messages queue an INDICATE_STATUS_MSG
  (`INVALID_DATA` / `NOT_SUPPORTED`), as §3.2.5 requires.
- Unknown OIDs complete with `RNDIS_STATUS_NOT_SUPPORTED` and never STALL.
- The host's MaxTransferSize (from INITIALIZE) limits bulk IN.
- The device MaxTransferSize (44 + `max_frame_bytes()`) limits bulk OUT and control messages.

## Data plane

- `feed_bulk_out()` validates every concatenated PACKET_MSG and forwards the frames to
  `network_interface::send_frame()`. All bounds checks use subtraction, so they cannot wrap
  on a 32-bit `size_t`.
- `pull_bulk_in()` wraps one `poll_rx()` frame.

## Authoritative references (`docs/SPEC_MANIFEST.md`)

| Manifest ID | Use |
|---|---|
| `MS-RNDIS` | §2.2 message formats and status codes, §3.2 device state machine |
| `USB-CDC-1.2-PACKAGE` | CDC120 encapsulated command/response requests, RESPONSE_AVAILABLE |
| `MS-OS-2.0-DESC` | Windows driver binding for composite RNDIS functions |

## Tests

`tests/test_rndis.cpp` covers the codecs, overflow-safe PACKET_MSG bounds, every state
transition, the QUERY/SET OIDs, NOT_SUPPORTED replies, notification and queue bounds, and
bulk OUT/IN.
