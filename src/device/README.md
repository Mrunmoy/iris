# iris::device

USB 2.0 device stack: the Chapter 9 state machine, the Default Control Pipe, and the
standard request dispatcher. Class and vendor requests go to registered `control_handler`s.

Specification: `USB-2.0` (`docs/SPEC_MANIFEST.md`): Chapter 9 (§9.1.1, §9.2.6, §9.2.7,
§9.3, §9.4), §5.5 (control transfers), and §8.5.3 (control transfer protocol).

## Components

| Header | Role |
|---|---|
| `device_stack.hpp` | `device_stack<MaxInterfaceHandlers, MaxInterfaces, Ep0BufferSize>`, caller-owned, no heap; `device_listener` hook |
| `control_pipe.hpp` | EP0 Data/Status stage sequencing, ZLP rule, protocol STALL |
| `device_state.hpp` | Visible device states (Table 9-1) |
| `descriptor_provider.hpp`, `control_handler.hpp` | Frozen M2 contracts |

One `poll()` call drains the `device_controller` event queue (at most 64 events) and drives
everything: bus reset, suspend and resume, VBUS, SETUP, and transfer completions. Completions
on non-zero endpoints are handed to the `device_listener`.

## State machine (Figure 9-1)

```mermaid
stateDiagram-v2
    [*] --> Detached
    Detached --> Attached: start()
    Attached --> Powered: VBUS on
    Attached --> Default: bus reset
    Powered --> Default: bus reset
    Default --> Address: SET_ADDRESS(n != 0), after Status
    Address --> Default: SET_ADDRESS(0), after Status
    Address --> Configured: SET_CONFIGURATION(n != 0)
    Configured --> Address: SET_CONFIGURATION(0)
    Powered --> Attached: VBUS off
    Default --> Attached: VBUS off
    Address --> Attached: VBUS off
    Configured --> Attached: VBUS off
    Address --> Default: bus reset
    Configured --> Default: bus reset
    Attached --> Detached: stop()
```

Powered, Default, Address, and Configured each enter Suspended on a `suspend` event and
come back to the same state on resume, SOF, or SETUP. A bus reset in any of those states
closes non-zero endpoints, forgets the configuration, and disables remote wakeup (DD-004).

## Control transfers

```mermaid
sequenceDiagram
    participant H as Host
    participant C as device_controller
    participant S as device_stack
    H->>C: SETUP
    C->>S: setup_received
    alt control read
        S->>C: submit IN (min(answer, wLength)) + submit OUT (status, primed)
        opt answer < wLength and a multiple of bMaxPacketSize0
            S->>C: submit IN (zero-length packet)
        end
        C->>S: OUT complete -> transfer done
    else control write
        S->>C: submit OUT (exactly wLength)
        C->>S: OUT complete -> handler called with the data
        S->>C: submit IN (zero-length status)
    else no data
        S->>C: submit IN (zero-length status)
    end
```

Any Request Error stalls both EP0 directions until the next SETUP. SET_ADDRESS calls
`device_controller::set_address()` before the status stage is submitted (DD-003); the
stack's own state changes when that stage completes. SET_FEATURE(TEST_MODE) is applied
through `device_listener::enter_test_mode()` after the status stage.
