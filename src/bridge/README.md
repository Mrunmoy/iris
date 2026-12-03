# iris::bridge

No-heap Ethernet frame sink/source shared by the CDC ECM/NCM/EEM and RNDIS functions.

| Header | Purpose |
|---|---|
| `iris/bridge/network_interface.hpp` | Abstract MAC: link control, frame TX/RX, sizing, EUI-48 |

## Frame sizing contract

- `max_frame_bytes()` — largest frame from destination address through end of data,
  **excluding** the 4-byte FCS. Default `1514` (14-byte MAC header + 1500-byte payload).
  Every class function validates frames against this value.
- `mtu()` — layer-3 payload, `max_frame_bytes() - 14` (default `1500`). Informational only.

## Authoritative references (`docs/SPEC_MANIFEST.md`)

| Manifest ID | Use |
|---|---|
| `USB-CDC-1.2-PACKAGE` | ECM120 Table 3 `wMaxSegmentSize` semantics |
| `USB-CDC-NCM-1.0` | NTB datagram sizing |
| `USB-CDC-EEM-1.0` | EEM data packet length |
| `MS-RNDIS` | `OID_GEN_MAXIMUM_FRAME_SIZE` / `OID_GEN_MAXIMUM_TOTAL_SIZE` |

## Tests

`tests/test_network_interface.cpp` — default sizing, overrides, rejection paths.
