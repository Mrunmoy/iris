# Iris Static Memory Budget

All memory in **Iris** is statically allocated at compile time or owned by the caller's composition root. Dynamic heap allocation (`malloc`, `free`, `operator new`, `operator delete`), C++ exceptions, and RTTI are strictly prohibited in all library targets and verified automatically in CI on x86_64, ARM Cortex-M4F, and ARM Cortex-A9 via `tools/check_no_alloc.py`.

## 1. Library Static RAM (`.data + .bss`)

Measured via `arm-none-eabi-size` across all 15 static library archives in `MinSizeRel` (`-Os -fno-exceptions -fno-rtti`):

| Target | Total Flash (`.text + .data`) | Library Static RAM (`.data + .bss`) | Dynamic Alloc / Exceptions / RTTI |
|---|---:|---:|---|
| **ARM Cortex-M4F** (Thumb-2, `-Os`) | **102,013 B (99.6 KiB)** | **0 B** *(caller-owned)* | **0 symbols** (verified) |
| **ARM Cortex-A9** (ARMv7-A, `-Os`) | **159,655 B (155.9 KiB)** | **0 B** *(caller-owned)* | **0 symbols** (verified) |

## 2. Caller-Owned Compile-Time Bounds

All protocol state machines, hardware drivers, descriptor builders, queues, and tables use fixed compile-time capacities with zero hidden globals:

| Subsystem | Key Bounded Parameter | Default Bound | Notes |
|---|---|---:|---|
| Core | `fixed_vector<T, N>` / `ring_buffer<T, N>` / `object_pool<T, N>` | Caller-configured | Zero heap, generational handles |
| Core | `event_bus<MaxSubs, QueueCap>` | Caller-configured | Non-recursive bounded dispatch |
| Core | `timer_scheduler<MaxTimers>` | Caller-configured | Monotonic wrap-safe deadlines |
| Device | `device_stack` endpoint table / EP0 buffer | 16 EPs / 256 B | Caller-owned control buffer |
| Host | `host_stack` root ports / devices / class transfers / config buffer | 8 ports / 16 devices / 32 xfers / 512 B | Bus-wide addr-0 serialization & DD-014 dispatch |
| Host | `hub_port_tracker` / `hub_host` downstream ports | 15 ports | Bounded per-hub state & enumeration |
| ChipIdea | `chipidea_hcd` / `chipidea_dcd` transfers / endpoints / events | 16 QH+qTD slots / 8 bidir EPs / 64 events | Inline aligned DMA descriptor tables |
| DWC2 | `dwc2_hcd` / `dwc2_dcd` channels / endpoints / events | 16 channels / 8 bidir EPs / 64 events | Caller-owned channel DMA bounce storage |
| MSC | `bot_device` / `uasp_device` / `msc_host` | 16 LUNs / 8 concurrent UASP tags / 24 status IUs | Multi-block streaming via `block_store` |
| CDC | `acm`/`ecm`/`ncm`/`eem` device + `acm`/`ecm`/`ncm` host | 8 Union sub-IFs / 16 NDP depth / 4 notifs | Bounded Interrupt-IN & Bulk-IN/OUT state |
| RNDIS | `rndis_device` / `rndis_host` | 256 B control buf / 4 notifs / 1600 B frame buf | Holds full `OID_GEN_SUPPORTED_LIST` |
| HID | `hid_device` / `hid_host` / `parse_report_descriptor` | Push/Pop depth 8 / 64 items / 32 fields / 256 B desc | Bounded stack prevents stack exhaustion |
| UAC | `uac_device` / `uac_host` / `pcm_ring` | Caller-owned PCM ring + 1024 B isoc packet bufs | Full-duplex speaker + mic streaming |
| UVC | `uvc_device` / `uvc_host` | Caller-owned frame buffer + 3072 B HS isoc packet | Frame packetizer + reassembler |
| Composite | `configuration_builder` / `descriptor_provider` | 512 B config / 16 strings | Multi-string `1..16` table |
| USB/IP | `server` exported devices / pending URBs | 4 devices / 16 URBs | Bounded session & unlink tracking |

## 3. Per-Archive ARM Flash Breakdown (`-Os`)

| Archive | Cortex-M4F Flash (B) | Cortex-A9 Flash (B) | Static RAM (B) |
|---|---:|---:|---:|
| `libiris_usb.a` | 4,630 | 7,364 | 0 |
| `libiris_device.a` | 5,768 | 9,334 | 0 |
| `libiris_host.a` | 6,666 | 10,020 | 0 |
| `libiris_otg.a` | 1,226 | 2,104 | 0 |
| `libiris_chipidea.a` | 6,364 | 9,510 | 0 |
| `libiris_dwc2.a` | 7,566 | 11,420 | 0 |
| `libiris_msc.a` | 14,619 | 23,017 | 0 |
| `libiris_cdc.a` | 16,132 | 24,552 | 0 |
| `libiris_rndis.a` | 6,221 | 10,023 | 0 |
| `libiris_hid.a` | 5,341 | 8,345 | 0 |
| `libiris_dfu.a` | 2,018 | 3,468 | 0 |
| `libiris_uac.a` | 8,045 | 13,183 | 0 |
| `libiris_uvc.a` | 10,337 | 15,987 | 0 |
| `libiris_composite.a` | 1,792 | 2,812 | 0 |
| `libiris_usbip.a` | 5,288 | 8,516 | 0 |
| **Total (15 archives)** | **102,013 B (99.6 KiB)** | **159,655 B (155.9 KiB)** | **0 B** |
