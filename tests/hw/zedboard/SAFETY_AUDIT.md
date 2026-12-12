# ZedBoard (`XC7Z020`) USB0 OTG (`J13`) — Safety Audit & Pre-Connection Checklist

**Hardware:** Digilent ZedBoard (`XC7Z020-CLG484`), PS `USB0 @ 0xE0002000`, TI `TUSB1210` ULPI PHY (`VID=0x0451`, `PID=0x1507`) on `MIO[28:39]`, Micro-AB OTG receptacle `J13`.  
**Audit Method:** Bare-metal ARMv7-A non-bus silicon qualification firmware (`tests/hw/zedboard/`) executed over JTAG and UART1 (`115200 8N1`) with `J13` disconnected (`26/26 PASS`). No physical USB bus transfers were executed on `J13`.

---

## 1. Plausible Contributing Hazards (Not Conclusively Established)

> **Important:** The exact root cause of the previous development-PC freeze when connecting `J13` has **not** been conclusively established. The items below document plausible hardware and software hazards identified from the ZedBoard Hardware User's Guide (v2.2), Xilinx UG585, and live register inspection, together with preventive checks prior to any future physical reconnection.

1. **`JP2` (VBUS 5V Enable) Shorted -> 5V VBUS Back-Feed Into Host PC Root Hub (Plausible Hardware Hazard)**
   - On ZedBoard (HW UG v2.2 §4 Table 22), shorting `JP2` connects the ZedBoard's onboard 5V rail to `J13` VBUS (`VBUS` power switch / supply for Host mode).
   - Plugging a Micro-B cable from a Host PC into `J13` while `JP2` is shorted fights the PC's USB 5V VBUS rail, which can trip motherboard xHCI over-current protection or disturb the host USB power rail.
2. **`JP3` (USB VBUS Bulk Capacitor) Shorted -> >120 µF Inrush Current Spike (Hardware Hazard)**
   - Per USB 2.0 §7.2.4.1, a USB device must present **≤ 10 µF** on VBUS (`JP3` OPEN selects `4.7 µF`).
   - Shorting `JP3` places the Host-mode `>120 µF` bulk capacitor directly across `J13` VBUS, causing a massive inrush current transient on hot-plug that can trip host-hub over-current or droop the PC's 5V USB rail.
3. **ULPI `OTG_CTRL.DRVVBUS` / `DRVVBUSEXTERNAL` or `PORTSC1.PP=1` in Device Mode (Software/PHY Hazard)**
   - Asserting `PORTSC1.PP=1` or writing TUSB1210 `OTG_CTRL` bit 5 (`DRVVBUS`) / bit 6 (`DRVVBUSEXTERNAL`) commands the PHY's charge pump / external VBUS switch (`CPEN`) to drive 5V onto `J13` VBUS.
   - If `JP2` is shorted or `CPEN` is active while plugged into a Host PC, this actively drives VBUS against the PC.
4. **Manual ULPI `FUNC_CTRL.TermSelect=1` Before `USBCMD.RS=1` (Protocol/Bus Hazard)**
   - Manually forcing `TermSelect=1` or toggling `OpMode` via `ULPIVIEWPORT` before `ENDPTLISTADDR` and `USBCMD.RS=1` are armed fights the ChipIdea link controller, can glitch `D+`/`D-` into a bogus Low-Speed attach or bus babble, and triggers repeated host-controller resets (`EPROTO -71`) on the PC's xHCI root hub.
5. **`SLCR.USB0_CLK_CTRL` (`0xF8000130`) Corruption (Silicon Clock Hazard)**
   - Per UG585 Appendix B, `USB0_CLK_CTRL` has reserved "do not modify" bits (`[25:20]=0x1`, `[13:8]=0x19`, `[0]=0x1`) and `SRCSEL[6:4]=0x4` (60 MHz ULPI input from TUSB1210 on `MIO36`). Writing a divisor into `[13:8]` or clearing `SRCSEL` breaks the 60 MHz ULPI clock domain and wedges USB0.
6. **TUSB1210 ULPI Timing / Reset Behavior**
   - Immediately after SRST + `ps7_init_openocd.tcl`, USB0 is in `USBMODE=0x00000000` (IDLE). Issuing `USBCMD.RST=1` and selecting `USBMODE=0x0A` (`CM=Device | SLOM=1`) cleanly synchronizes the TUSB1210 ULPI interface (`ULPISS=1`, `VID=0x0451`, `PID=0x1507`) without manual ULPI writes.

---

## 2. Live Verified Register Proof (Iris `chipidea_dcd` is Safe for Device Mode)

Captured directly from physical ZedBoard XC7Z020 silicon over UART1:

| Register / Field | Live Measured Value | Safety Invariant |
|---|---|---|
| `SLCR.USB0_CLK_CTRL` (`0xF8000130`) | `0x00101941` (`SRCSEL=4`) | **Untouched** — reset/FSBL value preserved |
| `SLCR.APER_CLK_CTRL` (`0xF800012C`) | `0x01EC044D` (`USB0_1X=1`) | Enabled safely |
| `SLCR.USB_RST_CTRL` (`0xF8000210`) | `0x00000000` (`USB0_RST=0`) | Released cleanly |
| `USB0.ID` / `DCCPARAMS` | `0xE441FA05` / `0x0000018C` | ChipIdea CI13xxx, 12 device EPs |
| `TUSB1210 VID` / `PID` | `0x0451` / `0x1507` | Confirmed TI TUSB1210 over ULPI |
| `USB0.USBMODE` (post `dcd.init()`) | `0x0000000A` | `CM=Device (0x2) \| SLOM=1` |
| `USB0.USBCMD` (post `dcd.init()`) | `0x00080000` (`RS=0`) | Detached until explicit `connect()` |
| `USB0.PORTSC1` (post `dcd.init()`) | `0x8C000004` (`PTS=2`, **`PP=0`**) | **Port Power OFF (VBUS not driven)** |
| `TUSB1210 OTG_CTRL` (`0x0A`) | `0x07` (**`DRVVBUS=0`, `DRVVBUSEXT=0`**) | **PHY VBUS drive disabled** |
| `USB0.OTGSC` (`0x1A4`) | `0x00313120` (`IDPU=1`, `ID=1`, `AVV=0`, `BSV=0`) | B-device ID floating, no VBUS present |
| `chipidea_dcd` manual `ULPIVIEWPORT` writes | **`0`** | Never fights ChipIdea ULPI link FSM |

---

## 3. Safe Reconnection Checklist (Before Plugging `J13` Into Any Host)

Complete **every** item before reconnecting `J13`:

- [ ] **1. Visually verify `JP2` is OPEN (jumper removed)** — disables ZedBoard 5V VBUS back-feed to `J13`.
- [ ] **2. Visually verify `JP3` is OPEN (jumper removed)** — selects `4.7 µF` Device-mode VBUS capacitance instead of `>120 µF` Host-mode inrush cap.
- [ ] **3. Use a standard Micro-B USB data cable** (ID pin floating/open on ZedBoard `J13` side), **NOT** a Micro-A OTG adapter (which grounds ID).
- [ ] **4. Connect through a disposable external powered USB 2.0 hub (or USB current-limiter/isolator)** rather than directly into a motherboard root port on the first bring-up test.
- [ ] **5. Boot the Iris Device-mode firmware over JTAG first** and confirm on UART1 that `USBMODE=0x0000000A`, `PORTSC1.PP=0`, and `TUSB1210 OTG_CTRL` bits `[6:5]=00` **before** plugging the Micro-B cable into `J13`.
- [ ] **6. Never run `chipidea_hcd::set_port_power(1, true)`** while `J13` is connected to a Host PC.
