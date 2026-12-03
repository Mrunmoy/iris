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

## Host driver

`rndis_host(host_stack_core&, network_interface&)` implements DD-014 dispatch.
Register the instance for `02/02/FF` or `E0/01/03`. One instance owns one function;
keep it and its collaborators alive until disconnect cancellations complete, and
call its APIs from the host polling context.

Bring-up sends INITIALIZE, queries `OID_802_3_CURRENT_ADDRESS`, and sets directed,
broadcast, and all-multicast filtering. Every response is checked for type, length,
RequestID, and success status. `mac_address()` exposes the queried six bytes;
`max_transfer_size()` exposes the device's advertised transfer bound. `ready()`
becomes true after filter completion and bridge link-up.

The Union descriptor selects the data interface. Legacy descriptors without Union
may use the immediately adjacent CDC Data interface. The optional notification
endpoint is discovered; responses are fetched directly after command completion.
The current bring-up expects the response to be available on that request and does
not implement notification-driven delayed-response retries.

`poll_tx()` pulls a bridge frame, or `send_frame()` copies a supplied frame, then
wraps it in PACKET_MSG subject to the device transfer limit. Bulk IN parses all
concatenated messages and forwards frames to the bridge. Frames are bounded at
1514 bytes; RX/TX storage is 16 KiB each, control storage 256 bytes. Submission
errors return directly; asynchronous failures appear in `last_error()`. Idle RX
timeouts re-post reception. Disconnect cancels transfers and lowers the bridge link.

`tests/test_rndis_host_integration.cpp` verifies full enumeration, MAC readback,
packet filtering, bidirectional Ethernet traffic, both class triples, legacy
Union-free descriptors, and rejection of a mismatched response RequestID.
