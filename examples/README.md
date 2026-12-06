<!-- SPDX-License-Identifier: MIT -->
<!-- Copyright (c) 2026 Mrunmoy <mrunmoy@gmail.com> -->

# Iris Examples & RTOS / Bare-Metal Integration Guide

Iris has **zero OS dependencies, zero hidden globals, and zero heap allocation**. You consume it identically on **bare-metal MCUs, FreeRTOS, ThreadX, Zephyr, or custom RTOSes** by plugging in three tiny platform pieces:

1. **A 1 µs monotonic clock** (`iris::pal::monotonic_clock`) — used by `host_stack` timers.
2. **A USB controller adapter:**
   - **Synopsys DWC2** (STM32F4/F7/H7, Raspberry Pi, ESP32-S2/S3): implement 4 methods on `iris::drivers::dwc2::dwc2_mmio` (`read32`, `write32`, `to_dma`, `delay_us`) and instantiate `dwc2_dcd` or `dwc2_hcd`.
   - **ChipIdea** (NXP i.MX RT, Xilinx Zynq-7000): implement 5 methods on `iris::drivers::chipidea::mmio_bus` (`read32`, `write32`, `to_dma`, `cache_clean`, `cache_invalidate`) and instantiate `chipidea_dcd` or `chipidea_hcd`.
   - **Any other MCU controller:** implement `iris::pal::device_controller` and/or `iris::pal::host_controller`.
3. **One serialized execution context** calling `controller.handle_irq()` and `stack.poll()` (no internal mutexes needed!).

---

## Dropping Iris Into Your OS (Bare-Metal, FreeRTOS, ThreadX, Zephyr)

Because Iris never requires locks inside its protocol state machines, the hardware USB ISR simply disables/acknowledges the NVIC/GIC source or notifies a single USB worker task:

### Bare-Metal Superloop (No RTOS)
```cpp
extern "C" void OTG_HS_IRQHandler() {
    g_usb_irq_pending = true;           // Or mask NVIC until main loop services it
    NVIC_DisableIRQ(OTG_HS_IRQn);
}

void app_main_loop() noexcept {
    for (;;) {
        if (g_usb_irq_pending) {
            g_usb_irq_pending = false;
            g_controller.handle_irq();
            NVIC_EnableIRQ(OTG_HS_IRQn);
        }
        if (g_stack.poll() != iris::core::error::ok) { /* handle fault */ }
    }
}
```
*(See real, bootable bare-metal ARMv7-A images in [`tests/qemu/raspi2b_dwc2/main.cpp`](../tests/qemu/raspi2b_dwc2/main.cpp) and [`tests/qemu/zynq_chipidea/main.cpp`](../tests/qemu/zynq_chipidea/main.cpp).)*

### FreeRTOS
```cpp
static TaskHandle_t g_usb_task = nullptr;

extern "C" void OTG_HS_IRQHandler() {
    BaseType_t woken = pdFALSE;
    NVIC_DisableIRQ(OTG_HS_IRQn);
    vTaskNotifyGiveFromISR(g_usb_task, &woken);
    portYIELD_FROM_ISR(woken);
}

void usb_task(void*) {
    g_usb_task = xTaskGetCurrentTaskHandle();
    for (;;) {
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(10));
        g_controller.handle_irq();
        NVIC_EnableIRQ(OTG_HS_IRQn);
        if (g_stack.poll() != iris::core::error::ok) { /* handle fault */ }
    }
}
```

### Azure RTOS / Eclipse ThreadX
```cpp
static TX_EVENT_FLAGS_GROUP g_usb_events;

extern "C" void OTG_HS_IRQHandler() {
    NVIC_DisableIRQ(OTG_HS_IRQn);
    tx_event_flags_set(&g_usb_events, 0x1U, TX_OR);
}

void usb_thread_entry(ULONG) {
    ULONG actual = 0;
    for (;;) {
        tx_event_flags_get(&g_usb_events, 0x1U, TX_OR_CLEAR, &actual, 10);
        g_controller.handle_irq();
        NVIC_EnableIRQ(OTG_HS_IRQn);
        if (g_stack.poll() != iris::core::error::ok) { /* handle fault */ }
    }
}
```

### Zephyr RTOS
```cpp
K_SEM_DEFINE(g_usb_sem, 0, 1);

void usb_isr(const void*) {
    irq_disable(USB_IRQ_NUM);
    k_sem_give(&g_usb_sem);
}

void usb_thread(void*, void*, void*) {
    for (;;) {
        k_sem_take(&g_usb_sem, K_MSEC(10));
        g_controller.handle_irq();
        irq_enable(USB_IRQ_NUM);
        if (g_stack.poll() != iris::core::error::ok) { /* handle fault */ }
    }
}
```

---

## Runnable Examples Catalog

Every example below separates its **portable, zero-heap USB application code** (copy directly into your firmware) from a small `main()` runner backed by `iris::pal::sim::sim_bus`, so you can compile, run, and step through every USB class on your host PC before flashing hardware:

| # | Example | USB Role / Feature Demonstrated |
| :-: | :--- | :--- |
| 01 | [`01_cdc_acm_serial.cpp`](01_cdc_acm_serial.cpp) | Virtual COM port (`acm_device` ↔ `acm_host`): `115200 8N1` line coding, DTR/RTS, serial echo |
| 02 | [`02_msc_flash_drive.cpp`](02_msc_flash_drive.cpp) | USB Mass Storage (`bot_device` + `scsi_block_device` + `block_store` ↔ `msc_host`): `INQUIRY`, `READ CAPACITY`, `WRITE(10)`, `READ(10)` |
| 03 | [`03_hid_keyboard.cpp`](03_hid_keyboard.cpp) | HID Boot Keyboard (`hid_device` ↔ `hid_host`): Report Descriptor parsing, keystroke reports, Caps Lock LED `SET_REPORT` |
| 04 | [`04_usb_ethernet.cpp`](04_usb_ethernet.cpp) | USB Ethernet (`ncm_device` ↔ `ncm_host` + `iris::bridge::network_interface` for lwIP / NetX / Charon) |
| 05 | [`05_dfu_firmware_update.cpp`](05_dfu_firmware_update.cpp) | DFU 1.1 Bootloader (`dfu_device` + `firmware_store`): `DFU_DETACH` → reset → `DFU_DNLOAD` → manifestation → `DFU_UPLOAD` verify |
| 06 | [`06_uac_audio_stream.cpp`](06_uac_audio_stream.cpp) | USB Audio (`uac_device` ↔ `uac_host`): Mute/Volume/48 kHz controls + full-duplex isochronous Speaker/Mic PCM streaming |
| 07 | [`07_uvc_camera_stream.cpp`](07_uvc_camera_stream.cpp) | USB Camera (`uvc_device` ↔ `uvc_host`): Probe/Commit negotiation + isochronous YUY2 video frame packetization & reassembly |
| 08 | [`08_composite_iad.cpp`](08_composite_iad.cpp) | Composite IAD Device (`configuration_builder` + `composite_provider`): CDC ACM + HID Boot Keyboard on one USB device |
| 09 | [`09_otg_dual_role.cpp`](09_otg_dual_role.cpp) | USB OTG 2.0 Dual-Role (`otg_fsm`): A-device / B-device SRP & HNP role swap walkthrough |
| 10 | [`10_rtos_and_hardware_port.cpp`](10_rtos_and_hardware_port.cpp) | Complete hardware MMIO (`dwc2_mmio` + `dwc2_dcd`) + ISR-to-task wake pattern ready for STM32 / FreeRTOS / ThreadX / Zephyr |

## Building & Running All Examples

```bash
./tools/build.sh examples
```

Or run any single example directly:

```bash
./build/host-debug/examples/example_01_cdc_acm_serial
./build/host-debug/examples/example_02_msc_flash_drive
```
