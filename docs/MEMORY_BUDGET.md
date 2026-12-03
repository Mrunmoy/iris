# Iris Static Memory Budget

All memory in **Iris** is statically allocated at compile time or owned by the caller's composition root. Dynamic heap allocation (`malloc`, `free`, `operator new`, `operator delete`), C++ exceptions, and RTTI are strictly prohibited in all library targets and verified automatically in CI on x86_64, ARM Cortex-M4F, and ARM Cortex-A9 via `tools/check_no_alloc.py`.

## 1. Library Static RAM (`.data + .bss`)

Measured via `arm-none-eabi-size` across all 15 static library archives in `MinSizeRel` (`-Os -fno-exceptions -fno-rtti`):

| Target | Total Flash (`.text + .data`) | Library Static RAM (`.data + .bss`) | Dynamic Alloc / Exceptions / RTTI |
|---|---:|---:|---|
| **ARM Cortex-M4F** (Thumb-2, `-Os`) | **61,156 B (59.7 KiB)** | **0 B** *(caller-owned)* | **0 symbols** (verified) |
| **ARM Cortex-A9** (ARMv7-A, `-Os`) | **97,384 B (95.1 KiB)** | **0 B** *(caller-owned)* | **0 symbols** (verified) |

## 2. Caller-Owned Compile-Time Bounds

All protocol state machines, descriptor builders, queues, and tables use fixed compile-time capacities with zero hidden globals:

| Subsystem | Key Bounded Parameter | Default Bound | Notes |
|---|---|---:|---|
| Core | `fixed_vector<T, N>` / `ring_buffer<T, N>` / `object_pool<T, N>` | Caller-configured | Zero heap, generational handles |
| Core | `event_bus<MaxSubs, QueueCap>` | Caller-configured | Non-recursive bounded dispatch |
| Core | `timer_scheduler<MaxTimers>` | Caller-configured | Monotonic wrap-safe deadlines |
| Device | `device_stack` endpoint table / EP0 buffer | 16 EPs / 256 B | Caller-owned control buffer |
| Host | `host_stack` root ports / config buffer / bindings | 8 ports / 512 B / 16 bindings | Bus-wide addr-0 serialization |
| Host | `hub_port_tracker` downstream ports | 15 ports | Bounded per-hub state |
| MSC | `bot_device` LUN table / write staging buffer | 16 LUNs / 512 B | Multi-block streaming via `block_store` |
| CDC | `union_descriptor` subordinates | 8 subordinates | Variable length `4 + N` |
| CDC | `acm_device` / `ecm_device` / `ncm_device` notification queue | 4 notifications | Bounded Interrupt-IN queue |
| CDC | `ncm_device` NDP chain depth limit | 16 NDPs | Cycle-safe streaming walk |
| RNDIS | `rndis_device` control response buffer / notification queue | 256 B / 4 | Holds full `OID_GEN_SUPPORTED_LIST` |
| HID | `parse_report_descriptor` Push/Pop stack / items / fields | 8 / 64 / 32 | Bounded stack prevents stack exhaustion |
| HID | `hid_device` report store | Bounded `(type, id)` table | Per-Report-ID storage |
| Composite | `configuration_builder` / `descriptor_provider` | 512 B config / 16 strings | Multi-string `1..16` table |
| USB/IP | `server` exported devices / pending URBs | 4 devices / 16 URBs | Bounded session & unlink tracking |

## 3. Per-Archive ARM Flash Breakdown (`-Os`)

| Archive | Cortex-M4F Flash (B) | Cortex-A9 Flash (B) | Static RAM (B) |
|---|---:|---:|---:|
| `libiris_usb.a` | 4,630 | 7,364 | 0 |
| `libiris_device.a` | 5,768 | 9,334 | 0 |
| `libiris_host.a` | 4,290 | 6,356 | 0 |
| `libiris_otg.a` | 1,226 | 2,104 | 0 |
| `libiris_chipidea.a` | 122 | 204 | 0 |
| `libiris_dwc2.a` | 302 | 440 | 0 |
| `libiris_msc.a` | 5,185 | 8,297 | 0 |
| `libiris_cdc.a` | 12,216 | 18,648 | 0 |
| `libiris_rndis.a` | 4,857 | 7,927 | 0 |
| `libiris_hid.a` | 3,034 | 4,826 | 0 |
| `libiris_dfu.a` | 2,018 | 3,468 | 0 |
| `libiris_uac.a` | 4,332 | 7,492 | 0 |
| `libiris_uvc.a` | 6,096 | 9,596 | 0 |
| `libiris_composite.a` | 1,792 | 2,812 | 0 |
| `libiris_usbip.a` | 5,288 | 8,516 | 0 |
| **Total (15 archives)** | **61,156 B (59.7 KiB)** | **97,384 B (95.1 KiB)** | **0 B** |
