# GASB ONE — Hardware As-Built and Rev3 Deviation Register

**Class:** WORKING
**Status:** Phase 10 MPU-9250 automated candidate over passed Phases 7/8 and owner-waived Phase 9, audited against firmware at `VERSION 0.1.0`
**Audit date:** 2026-08-14
**Supersedes for the live firmware:** Rev3 build guide §5 (Pinout), §6 (Per-Module Connection Guide), §8 (Firmware Configuration)
**Does not supersede:** Rev3 §3 (passives), §4 (power budget), §7 (power distribution rules), §9 (elevon mixing), §10 (bring-up stages), §12 (checklist)

---

## 0. Why this document exists

`docs/README.md` classifies `docs/GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx` as **SOURCE** (never edit) and
`docs/generated/GASB_ONE_Build_Guide_Rev3.md` as **DERIVED** (never hand-edit, regenerate only). Reconciling the
guide with the live firmware by editing either file would destroy the source-preservation chain and the
SHA-256 provenance header in the generated copy.

This file is therefore the reconciliation product: a WORKING-class document that records **what the firmware
actually does**, and a deviation register mapping every difference back to the Rev3 clause it changes.

**Authority chain for hardware:** `include/board/BoardDefinition.hpp` (compile-time enforced) → this document →
Rev3 guide §5/§6. Where this document and Rev3 disagree, this document describes reality; Rev3 records the
original design intent and is preserved for that reason.

---

## 1. Executive summary of the audit

Twenty-three GPIO assignments were checked line-by-line against Rev3 §5. **Every pin number matches.** The
board pin map has not drifted. All deviations fall into four classes:

| Class | Count | Meaning |
|---|---:|---|
| **A — Firmware stack replaced** | 1 | Rev3 §8 documents Arduino/madflight. The firmware is native Pico SDK + FreeRTOS C++17. Every madflight parameter name in Rev3 §8.2 is inert. |
| **B — Documented but not implemented** | 5 | Pin declared in `BoardDefinition.hpp`, no driver, no peripheral init, no CMake link. Pin sits in RP2350 reset state. |
| **C — Implemented but undocumented** | 6 | Live subsystems Rev3 never mentions. Two of them (Wi-Fi AP, SWD) have direct PCB-layout consequences. |
| **D — Value/semantic conflict** | 3 | Same pin, different meaning or different number in firmware than in Rev3 §8.2. |

Three of these were already adjudicated in `docs/ARCHITECTURE.md` §3 at Phase 0 approval and are reproduced
here for completeness, not re-litigated.

---

## 2. Deviation register

### D-01 — Firmware stack is not madflight *(Class A, already resolved in ARCHITECTURE §3)*

| | |
|---|---|
| **Rev3 clause** | §8.1 "Arduino IDE → install arduino-pico v4.x… install madflight… File → Examples → Plane.ino". §8.2 the entire `madflight_config` block. |
| **Actual** | Native Pico SDK 2.2.0 (`a1438dff…`), FreeRTOS-Kernel (`4269c69a…`), C++17, CMake + Ninja, Arm GNU 10.3.1. `CMakeLists.txt` builds a `check-no-arduino` target that fails the build on any Arduino symbol. |
| **Impact** | None on hardware. Rev3 §8.2 must be read as *design intent for pin roles*, never as configuration to type. |
| **Action** | §3 of this document replaces Rev3 §8.2. |

### D-02 — Throttle/yaw channel map inverted *(Class D, already resolved in ARCHITECTURE §3)*

| | |
|---|---|
| **Rev3 clause** | §8.2 `rcl_yaw_ch 3`, `rcl_thr_ch 4`. |
| **Actual** | `ParameterRegistry.hpp`: `rc.map.throttle = 3` (ID `0x0104`), `rc.map.yaw = 4` (ID `0x0105`). |
| **Impact** | Rev3 §8.2 is wrong. Following it would put throttle on the yaw channel. |
| **Action** | Firmware wins. Verify live before any actuator phase. |

### D-03 — Arm and mode switch thresholds use a different model *(Class D)*

| | |
|---|---|
| **Rev3 clause** | §8.2 `rcl_arm_min 1600` / `rcl_arm_max 2500`; `rcl_flt_min 1165` / `rcl_flt_max 1815` — a min/max *window*. |
| **Actual** | `rc.arm_high_us = 1600`, `rc.arm_low_us = 1400` — a *hysteretic pair*, not a window. `rc.mode_low_us = 1300`, `rc.mode_high_us = 1700` — two thresholds splitting a 3-position switch into low/mid/high. |
| **Impact** | The numbers are not translatable one-for-one. A transmitter set up from Rev3 §8.2 will produce a mode switch whose middle detent lands outside the firmware's mid band. |
| **Action** | Configure EdgeTX against `docs/PARAMETERS.md`, not Rev3 §8.2. |

### D-04 — GPS protocol is NMEA, not UBX *(Class D)*

| | |
|---|---|
| **Rev3 clause** | §8.2 `gps_gizmo UBLOX` (u-blox binary UBX). §2.1 lists the NEO-6M as "NMEA, 9600 baud default". |
| **Actual** | `include/gps/NmeaGps.hpp` — ASCII NMEA sentence parser, `$GxRMC` / `$GxGGA`, 96-byte bounded line, resync on `$`. `gps.baud` (ID `0x0220`) default 9600, range 9600–115200, **reboot-required**. `gps.stale_ms` (ID `0x0221`) default 3000 ms. |
| **Impact** | The NEO-6M ships in NMEA mode, so no module reconfiguration is needed. If a module is ever flashed to UBX-only output the firmware sees nothing. |
| **Action** | Leave NEO-6M at factory NMEA. GP8 (`UART1_TX`) exists solely so u-center-style reconfiguration remains possible; the firmware never transmits on it. |

### D-05 — CRSF electrical parameters were never stated *(Class C — omission)*

| | |
|---|---|
| **Rev3 clause** | §6.2 says only "uninverted and full duplex". No baud rate, no framing. |
| **Actual** | `Application.cpp`: `uart0`, **420 000 baud, 8N1**, hardware flow control **off**, FIFOs **enabled**, exclusive shared RX/TX `UART0_IRQ` handler. RX bytes enter a 1024-byte SPSC ring; scheduled telemetry frames enter a separate 256-byte whole-frame-admission TX ring. The ISR drains RX first and never parses. |
| **Impact** | 420 kbaud over a hand-soldered harness is the single fastest signal in the aircraft. It constrains harness length and PCB routing. |
| **Action** | Recorded in §3. Treat `UART0_RX`/`UART0_TX` as controlled-impedance-adjacent: keep the run short, keep it off the ESC side of the board. |

### D-06 — Wi-Fi access point and HTTP server are live and undocumented *(Class C — most significant gap)*

| | |
|---|---|
| **Rev3 clause** | §5 lists GP23/24/25/29 as "RESERVED (CYW43)" and §1.1 says they are "consumed by the CYW43439 Wi-Fi chip". That is the only mention of the radio. |
| **Actual** | A complete maintenance network stack is built and linked: `pico_cyw43_arch_lwip_sys_freertos`, `CYW43_TASK_PRIORITY=13`, WPA2-AES access point `GASB-ONE-<suffix>` (`wifi.ap_ssid_suffix` default `SETUP`), `wifi.ap_channel` default **6**, static gateway **192.168.4.1**, an integrated DHCP server (`src/network/DhcpServer.cpp`), a bounded 2-client HTTP/JSON server, and a linker wrap on `cyw43_cb_process_ethernet` for ingress evidence. `wifi.ap_enabled` defaults to **1**. Wi-Fi is force-disabled before `ARMED` per ARCHITECTURE §4. |
| **Impact** | **Direct PCB consequence.** The Pico 2 W's on-module 2.4 GHz antenna is active in normal ground operation and transmits on the same band as the ELRS receiver. Any carrier or integrated board must honour the module's antenna keep-out and must not place the ELRS antenna or the ESC beneath it. |
| **Action** | See `docs/hardware/PCBA_MIGRATION.md` §6 (RF and antenna keep-out). |

### D-07 — SWD debug access is mandatory workflow, absent from Rev3 *(Class C)*

| | |
|---|---|
| **Rev3 clause** | No SWD section anywhere. §8.1 assumes Arduino IDE upload only. |
| **Actual** | `cmake/openocd_gasb.cfg`, `flash-swd` / `flash-usb` CMake targets, `.vscode/launch.json`. `BRING_UP_LOG.md` records a full Phase 1 SWD debugging session (Debug Probe `2E8A:000C`, firmware 2.3.1). |
| **Impact** | The three SWD pads are on the *underside* end of the Pico 2 W, not on the 40-pin header. Any integrated board must break them out or debugging is lost. |
| **Action** | `docs/hardware/PINOUT_NETS.md` §4 defines `SWCLK` / `SWDIO` nets and the connector. |

### D-08 — Console is USB CDC with a 1200-baud BOOTSEL trap *(Class C)*

| | |
|---|---|
| **Rev3 clause** | §8.2 note: "connect over USB serial at 115200 baud". |
| **Actual** | USB CDC on the Pico's own port, VID:PID **2E8A:0009**. Baud rate is meaningless on CDC — *except* that `PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=1` is set, so **opening the port at 1200 baud reboots the board into BOOTSEL**. `PICO_STDIO_USB_CONNECT_WAIT_TIMEOUT_MS=2000`. The Debug Probe's UART port is deliberately unwired. |
| **Impact** | A terminal configured to 1200 baud will silently reset the flight controller. |
| **Action** | Use `tools/gasb_serial.ps1 -Open`, or resolve by VID:PID and set any baud except 1200. |

### D-09 — Dual-slot flash configuration store *(Class C)*

Rev3 has no persistence concept. `src/storage/FlashConfigurationBackend.cpp` + `include/storage/FlashLayout.hpp`
implement a validated dual-slot record in internal QSPI flash, written only while disarmed, under the Pico SDK's
SMP-safe `pico_flash` procedure. No SD card is involved. No hardware impact; recorded for completeness.

### D-10 — Battery divider matches Rev3 exactly *(no deviation — confirmed)*

Rev3 §7.1 specifies R1 = 10 kΩ 1 %, R2 = 2.2 kΩ 1 %, ratio 0.180, C8 = 100 nF, to GP28/ADC2.
Firmware: `kBatteryAdcPin = 28`, `adc_select_input(2)`, `battery.scale` default **5545** milli-units.
1 / 5.545 = 0.18034; 2.2 / (10 + 2.2) = 0.18033. **Agreement to four significant figures.** Sampling is
25 Hz with 16× oversampling, a configurable IIR (`battery.filter_hz`, default 2.000 Hz), and plausibility
faults at < 2.500 V/cell (disconnected) and > 4.500 V/cell (over-range).

Note the firmware model accepts `battery.cell_count` 2–6 and `battery.scale` 4.000–7.000. ARCHITECTURE §3
constrains the *airframe* to 3S regardless; the wider model range exists so the divider can be re-sized in
hardware without a firmware change.

### D-11 — GP27 current sense declared in Rev3, unimplemented and unallocated *(Class B)*

Rev3 §5 assigns GP27/ADC1 to `pin_bat_i`, "Current sensor (optional)". The firmware has **no ADC1 use at all**,
and `kAssignedPins` does not contain 27. GP27 is genuinely free. `docs/hardware/HW_EXPANSION.md` claims it.

### D-12 — Barometer and IMU are implemented; SD (SPI1) remains declared only *(Class B)*

| Subsystem | Pins declared | As-built state |
|---|---|---|
| MPU-9250 IMU | GP16 MISO, GP17 CS, GP18 SCK, GP19 MOSI, GP22 DRDY | `PicoMpu9250Bus` owns SPI0 in mode 3 at 1 MHz with a 500 µs transaction deadline. GP22 rising edges notify the priority-15 Core 1 `FlightLoop`; the MPU burst runs at 1 kHz and AK8963 detection/sampling uses the MPU auxiliary I2C master. |
| BMP388 barometer | GP20 SDA, GP21 SCL | `PicoBmp388Bus` owns I2C0 at 400 kHz with 5 ms transaction limits and bounded bus recovery; `hardware_i2c` is linked. `BarometerTask` probes 0x76/0x77 and publishes compensated diagnostics. |
| microSD black box | GP12 MISO, GP13 CS, GP14 SCK, GP15 MOSI | SPI1 remains unused; no FatFs or logger implementation. |

The four SD pins remain in the RP2350 **reset state**. IMU SPI pins are configured by `FlightLoopTask`;
GP17 is then driven high when idle and GP22 has an internal pull-down. The short reset-to-task-start window
still relies on the module/PCBA pull resistors described in the hardware documents.

### D-13 — Actuator outputs are inhibited, not merely idle *(Class B)*

Rev3 §5 assigns GP2 = ESC, GP4 = left elevon, GP5 = right elevon, GP7 = spare, all as PWM. The firmware:

- `InitializeSafePins()` runs in `main()` **before** `vTaskStartScheduler()`, so no task can race it.
- GP2, GP4, GP5, GP7 are driven as plain SIO outputs, **held low**, in that order: `gpio_init` → `gpio_put(false)` → `gpio_set_dir(OUT)`. Setting the level before the direction avoids a glitch.
- `hardware_pwm` is **not linked into the binary**. There is no PWM code to accidentally enable.

Pin numbers and slice pairing match Rev3 §5.1 exactly. Only the *state* differs, by design.

---

## 3. As-built peripheral configuration

This section replaces Rev3 §8.2 for the live firmware.

### 3.1 Active peripherals

| Subsystem | Peripheral | Pins | Configuration | Source |
|---|---|---|---|---|
| RC / CRSF | `uart0` | GP0 TX, GP1 RX | 420 000 baud, 8N1, no flow control, FIFO on, RX IRQ only, 1024 B SPSC ring | `Application.cpp` `Uart0IrqHandler`, `kCrsfBaud` |
| GPS / NMEA | `uart1` | GP8 TX, GP9 RX | `gps.baud` (default 9600), 8N1, no flow control, FIFO on, RX IRQ only, 512 B ring, 96 B line cap | `Application.cpp`, `NmeaGps.hpp` |
| MPU-9250 / AK8963 | `spi0` + auxiliary I2C master | GP16 MISO, GP17 CS, GP18 SCK, GP19 MOSI, GP22 DRDY | SPI mode 3 at 1 MHz; ±2000 dps, ±8 g, 92 Hz DLPF, 1 kHz DRDY; 22-byte accel/temperature/gyro/magnetometer burst; AK8963 100 Hz when present | `PicoMpu9250Bus.cpp`, `Mpu9250.hpp`, `Application.cpp` |
| BMP388 | `i2c0` | GP20 SDA, GP21 SCL | 400 kHz, 5 ms transaction deadline, 50 Hz task and bounded recovery | `PicoBmp388Bus.cpp`, `Bmp388.hpp` |
| Battery | `adc` input 2 | GP28 | 25 Hz, 16× oversample, IIR `battery.filter_hz`, 12-bit, 3.300 V ref | `PicoBatteryMonitor.cpp` |
| Status LED | SIO output | GP6 | Plain GPIO, driven by `SetStatusLed()` | `BoardPlatform.cpp` |
| Actuator safing | SIO output, low | GP2, GP4, GP5, GP7 | Held low pre-scheduler, PWM never initialised | `BoardPlatform.cpp` |
| Wi-Fi AP | CYW43439 | GP23/24/25/29 (internal) | WPA2-AES, SSID `GASB-ONE-<suffix>`, channel 6, gateway 192.168.4.1, DHCP, 2-client HTTP | `HttpServer.cpp`, `DhcpServer.cpp` |
| Console | USB CDC | USB D+/D− | VID:PID 2E8A:0009, 1200-baud → BOOTSEL | `main.cpp`, `CMakeLists.txt` |
| Config store | QSPI flash | internal | Dual-slot, disarmed-only writes | `FlashConfigurationBackend.cpp` |
| Reset reason | POWMAN | internal | `chip_reset` decode: POR / BOR / RUN-low / watchdog / debug | `BoardPlatform.cpp` |

### 3.2 Declared but inactive

GP12–GP15 (SPI1/SD). They are named in `BoardDefinition.hpp` and compile-time checked for uniqueness,
but no runtime SD/FatFs code exists.

### 3.3 Free

GP3 (constrained — see F-01), GP10, GP11 (I2C1), GP26 (ADC0), GP27 (ADC1).

---

## 4. New findings raised by this audit

### F-01 — GP3 is left floating, and RP2350-E9 makes that worse *(action recommended)*

`kUnusedEscMatePin = 3` exists only inside a `static_assert`. GP3 is **not** in `kAssignedPins` and is **not**
touched by `InitializeSafePins()`. It sits in the RP2350 reset state: input, input buffer enabled, no pull.

Erratum **RP2350-E9** applies. On RP2350, a Bank 0 GPIO configured as an input with the input buffer enabled
and the pad sitting between logic levels exhibits leakage of up to ~120 µA, which the internal pull-down
(≈ 55 kΩ) cannot overcome — the pad latches at roughly 2.1–2.2 V. On a bare dev board GP3 is a stub and this
is harmless. **On a PCB, GP3 becomes a copper trace next to a 420 kbaud UART and switching regulators**, and a
latched intermediate level on an enabled input buffer is exactly the condition E9 describes.

Two independent fixes, both cheap, and the recommendation is to do both:

1. **Firmware:** add GP3 to the `kActuatorPins` array in `InitializeSafePins()` so it is driven low as an output. This defeats E9 outright — the erratum only affects inputs.
2. **Hardware:** fit an external pull-down of **8.2 kΩ or less** (4.7 kΩ recommended) from GP3 to GND. This is the erratum's own documented workaround and it protects the pin even in BOOTSEL, during reset, and before `main()` runs.

The same reasoning applies permanently to the four declared-but-unimplemented SD pins (GP12–GP15),
and during reset/startup to the IMU pins before `FlightLoopTask` configures them. On the PCBA they must
either be driven, externally pulled, or left as unrouted no-connects as appropriate.

### F-02 — `PwmSliceForPin()` is only correct for GP0–GP15 *(latent, no live bug)*

`BoardDefinition.hpp` line 69:

```cpp
constexpr std::uint8_t PwmSliceForPin(std::uint8_t pin) { return pin / 2U; }
```

with the comment "RP2 PWM slices are GPIO / 2". The Pico SDK's authoritative macro
(`third_party/pico-sdk/.../hardware/pwm.h`) is:

```c
#define PWM_GPIO_SLICE_NUM(gpio)  (((gpio) >> 1u) & 7u)     /* for gpio < 32 */
```

RP2350 has 12 PWM slices (`NUM_PWM_SLICES 12`) but only slices **0–7** are reachable from Bank 0 GPIO 0–31;
slices 8–11 require GPIO 32–47, which the QFN-60 package on the Pico 2 W does not bring out. So the mapping
**wraps every 16 pins**: GP16 → slice 0, GP18 → slice 1, GP22 → slice 3.

The three `static_assert`s that use this helper only involve GP2, GP4 and GP5, where `pin / 2` and
`(pin >> 1) & 7` agree. **There is no bug today.** But the helper silently returns 8, 9, 10 and 11 — values
that cannot exist — for any pin above GP15, so the next engineer who adds an output on GP16+ will get a
compile-time check that passes and hardware that collides.

Recommended one-line correction:

```cpp
constexpr std::uint8_t PwmSliceForPin(std::uint8_t pin) { return (pin >> 1U) & 7U; }
```

Two collisions this exposes, worth knowing before the PCBA is routed:

- **GP6 and GP7 share slice 3** (GP6 = 3A, GP7 = 3B). The status LED and the spare actuator output cannot have independent PWM frequencies. Today GP6 is plain SIO so it does not matter; if LED brightness control is ever added, the spare servo inherits its frequency.
- **GP22 shares slice 3 as well** (22 → (22>>1)&7 = 3, channel A). GP22 is the IMU DRDY input, so this is benign — but it means GP22 can never be used as a PWM output alongside GP6/GP7.

### F-03 — GP29/ADC3 is a reserved pin that is also the VSYS monitor

`kReservedWirelessPins{23, 24, 25, 29}` matches Rev3 §5 exactly and is correct. Worth recording that on
Pico W / Pico 2 W hardware, **GP29 is dual-purpose**: it is the CYW43 SPI clock *and* ADC3 reading VSYS ÷ 3,
gated by GP25 (WL_CS) being driven high. Reading it while the Wi-Fi AP is up will corrupt an in-flight SPI
transaction and can hang the CYW43 driver.

Since the firmware runs the AP by default (`wifi.ap_enabled = 1`), **VSYS monitoring via GP29 is not available
to this design.** Pack voltage comes from the GP28 divider instead, which is the correct choice anyway — VSYS
sits behind the Schottky D1 and tells you nothing about the battery. No action; do not "recover" GP29.

### F-04 — Rev3 §6.5 routes ESC and servo signals through the 74AHCT125; the firmware drives nothing

Rev3 §6.5 specifies the ESC and both servo signals pass through the optional 74AHCT125 buffer. Since GP2/GP4/GP5
are currently held at SIO low, the buffer outputs would sit at a solid 0 V — which is the correct and safe
inactive level for both an ESC and a servo. **No conflict**, but note the consequence for the PCBA: if the
buffer is fitted and powered from the electronics rail while the MCU is unpowered, its inputs float. Tie the
fourth (spare) channel's input to GND as Rev3 already instructs, and add the same 4.7 kΩ pull-downs on the
three live inputs so a half-powered board cannot produce a pulse.

---

## 5. Change control

| Item | Owner action required |
|---|---|
| F-01 firmware fix (drive GP3 low) | Small, safe, uncontroversial. Recommend folding into the next phase candidate. |
| F-01 hardware fix (4.7 kΩ pull-down) | Carry into the PCBA design; no dev-board rework needed. |
| F-02 `PwmSliceForPin` correction | Recommend before any actuator phase begins. |
| D-03 arm/mode thresholds | Reconcile the EdgeTX setup against `docs/PARAMETERS.md` before Phase 4 live verification. |
| D-06 Wi-Fi antenna keep-out | Binding constraint on `docs/hardware/PCBA_MIGRATION.md`. |

Per `docs/BRING_UP_LOG.md` policy, none of the above may be silently patched. Each needs a log entry
identifying the firmware commit at which it was applied.

---

## 6. Related documents

- `docs/hardware/PINOUT_NETS.md` — full 40-pin table with canonical KiCad net names
- `docs/hardware/KICAD_HIERARCHY.md` — hierarchical schematic structure and net conventions
- `docs/hardware/PCBA_MIGRATION.md` — dev board → single-board roadmap and connector standard
- `docs/hardware/HW_EXPANSION.md` — current sensing, cell monitoring, external magnetometer
