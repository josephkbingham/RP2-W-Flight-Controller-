# GASB ONE — Stepwise AI Code-Generation Plan

**Native RP2350 / Pico 2 W flight controller · FreeRTOS SMP · No Arduino · Flying wing**

This document is the master prompt for an AI coding agent. It layers an execution plan on top of two
source documents that must be present in the repository:

- `docs/GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx` — **hardware source of truth** (wiring, power, pinout, bring-up, safety). Its firmware sections (Arduino IDE / madflight config) are **reference only** — we are NOT using Arduino or madflight.
- `docs/TOOLCHAIN.txt` — full engineering requirements (architecture, FreeRTOS rules, safety coding rules, testing strategy, task tables, risk register). Everything in it applies unless overridden in the "Corrections" section below.

The agent must read both before writing any code. This plan tells you **what to build, in what
order, and how each step is verified on real hardware before the next step begins.**

---

## 1. Mission

Implement, one verified phase at a time, a modular fixed-wing flight controller ("GASB ONE") for a
flying-wing airframe on a Raspberry Pi Pico 2 W (RP2350, dual Cortex-M33), using:

- Official Raspberry Pi Pico C/C++ SDK (native APIs only), C++17, CMake + Ninja, VS Code Pico extension
- FreeRTOS SMP (RP2350 ARM port, pinned commit), static allocation preferred
- CYW43 + lwIP for a maintenance-mode HTTP server (setup/diagnostics only — never a flight-control link)

**Owner's build context (facts, do not re-ask):**

- The ExpressLRS RC link is **already bound and working**: RadioMaster RP3 receiver + EdgeTX handset. RC input is therefore the **first hardware subsystem** to bring up.
- Sensors are added **one at a time**; each is verified through the **USB CLI and the HTTP interface** before the next is started.
- An official **Raspberry Pi Debug Probe is available** and is the primary flash/debug path (SWD + OpenOCD + GDB — see §3.4). UF2 drag-and-drop remains the fallback and every phase must still support it.
- SD card is optional hardware, phased in late.
- Answers to TOOLCHAIN.txt's open questions — use these defaults: C++17 (not pure C); Wi-Fi AP-only, WPA2, disabled when armed; no in-flight Wi-Fi telemetry; dependencies as pinned git submodules; NMEA first for GPS (UBX-ready parser architecture); SD after manual control works; first assisted mode = rate damping then attitude (FBWA); no OTA initially (reserve flash layout); web UI password-protected; current sensor on GP27 is future hardware; no airspeed sensor initially; servo limits conservative 1000–2000 µs @ 50 Hz, ESC standard PWM 1000–2000 µs @ 50 Hz; maintenance mode entered via CLI command while disarmed (plus RC-switch option later).

---

## 2. Non-negotiable rules (condensed — full text in TOOLCHAIN.txt)

1. **No Arduino anything.** No arduino-pico, no `.ino`, no `setup()/loop()`, no `String`, no Arduino libraries, no `digitalWrite()`-style wrappers.
2. Board is `pico2_w` (`set(PICO_BOARD pico2_w CACHE STRING "Board type")`), ARM Cortex-M33, not RISC-V, not RP2040.
3. Hardware truth = the build guide. Never silently change GPIO assignments, power architecture, PWM slice allocation, signal directions, divider values. Conflicts are **reported, not patched over**.
4. Core 1 = flight-critical real-time domain (IMU, AHRS, controllers, mixer, output commit, failsafe evaluation). Core 0 = comms/storage/services (Wi-Fi, HTTP, CRSF parse, GPS, baro, battery, CLI, logging). Task affinity enforced via the pinned FreeRTOS SMP port's documented API.
5. Flight loop: no dynamic allocation, no blocking, no printf, no filesystem, no network. Driven by the IMU data-ready interrupt (GP22), not the RTOS tick.
6. Every queue bounded with overflow counters; every sample timestamped, sequence-numbered, validity-flagged; every consumer checks data age. Latest-value data uses `xQueueOverwrite()`-style single-element mailboxes or seq-lock snapshots.
7. HTTP requests never touch hardware directly: parser → validated command → bounded queue → responsible manager → safety validation. Config changes rejected while armed. Motor/servo tests require disarmed + maintenance mode + explicit enable + timeout + stop command.
8. SI units internally; unit-suffixed names (`gyro_rad_s`, `pressure_pa`, `voltage_v`, `time_us`).
9. Static allocation preferred everywhere (`xTaskCreateStatic` etc.); heap use instrumented and bounded where unavoidable (lwIP pools).
10. Pin all dependencies (pico-sdk, FreeRTOS-Kernel, FatFs, test framework) as git submodules at exact commits, with a dependency manifest (repo / commit / license / purpose / modifications).
11. Build stamps firmware with semver, git commit + dirty flag, SDK version, FreeRTOS commit, build type, compiler, timestamp, board target.
12. Warnings-as-errors for project code after bring-up (`-Wall -Wextra -Wpedantic -Wshadow -Wdouble-promotion -Wconversion` where practical); third-party warnings isolated.
13. Errors via result/status types, not exceptions. No RTTI. Rate-limited fault reporting, error counters everywhere.
14. Nothing is "flight-ready" because it compiles, flashes, or moves servos. Flight readiness comes only from completing the staged ground/flight validation.
15. madflight may be consulted as an **algorithm reference only**. Check its license before porting any code; record provenance and license of anything ported. Do not import Arduino compatibility layers.

---

## 3. Authoritative hardware (validated against both source documents)

### 3.1 Pin map — Pico 2 W

| GPIO | Function | Connects to | Notes |
|---|---|---|---|
| GP0 | UART0 TX | RP3 receiver RX pad | CRSF telemetry out (FC → RX) |
| GP1 | UART0 RX | RP3 receiver TX pad | CRSF control in (RX → FC) |
| GP2 | PWM out | ESC signal | Shares PWM slice with GP3 |
| GP3 | — | **LEAVE EMPTY** | Slice-locked to GP2's frequency. Never a servo. |
| GP4 | PWM out | LEFT elevon servo | Shares slice with GP5, both 50 Hz |
| GP5 | PWM out | RIGHT elevon servo | Shares slice with GP4 |
| GP6 | GPIO out | Status LED via 330 Ω | Onboard LED is on CYW43 — unusable directly |
| GP7 | PWM out | Spare actuator | Future third surface etc. |
| GP8 | UART1 TX | NEO-6M RX | Optional (GPS reconfig only) |
| GP9 | UART1 RX | NEO-6M TX | NMEA in, 9600 baud default |
| GP12 | SPI1 MISO | SD card (optional) | Black-box logging |
| GP13 | GPIO out | SD CS (optional) | |
| GP14 | SPI1 SCLK | SD card (optional) | |
| GP15 | SPI1 MOSI | SD card (optional) | |
| GP16 | SPI0 MISO | MPU-9250 AD0/SDO | |
| GP17 | GPIO out | MPU-9250 NCS | IMU chip select |
| GP18 | SPI0 SCLK | MPU-9250 SCL/SCLK | |
| GP19 | SPI0 MOSI | MPU-9250 SDA/SDI | |
| GP20 | I2C0 SDA | BMP388 SDA | Pull-ups usually on breakout |
| GP21 | I2C0 SCL | BMP388 SCL | |
| GP22 | GPIO in (IRQ) | MPU-9250 INT | Data-ready interrupt — flight loop trigger |
| GP26 | ADC0 | spare | |
| GP27 | ADC1 | Current sensor (future) | |
| GP28 | ADC2 | Battery divider tap | R1 = 10 kΩ (VBAT→GP28), R2 = 2.2 kΩ (GP28→GND), C8 = 100 nF |
| GP23/24/25/29 | **RESERVED** | CYW43 Wi-Fi | Never assign to external hardware |

### 3.2 Derived constants for `BoardDefinition`

- Battery divider ratio: `2.2 / 12.2 = 0.18033` → 12.6 V (3S full) reads 2.27 V at ADC; theoretical full-scale ≈ 18.3 V at 3.3 V ADC ref. Store a **calibrated** `battery.scale` parameter; nominal ratio is only the default.
- PWM: GP2/GP3 = one slice, GP4/GP5 = one slice. Add `static_assert`s using the SDK's `pwm_gpio_to_slice_num()` mapping (constexpr-replicated if needed): ESC slice ≠ servo slice; GP3 unassigned; both servos same slice → same 50 Hz base.
- Compile-time pin validation: duplicate-GPIO check, reserved-pin check (23/24/25/29), IMU INT present, bus pin-mux validity (UART0 on 0/1, UART1 on 8/9, SPI0 on 16/18/19, SPI1 on 12/14/15, I2C0 on 20/21).
- Body frame: **X forward, Y right, Z down** (NED). Board-to-airframe rotation is a calibration parameter, set by measurement (Phase 11), never by guessing.

### 3.3 Power facts firmware must respect

- Electronics rail and servo rail are separate 5 V bucks; ESC BEC disconnected; VSYS fed through Schottky D1 (~4.7 V). Firmware implication: brownout risk is real → capture reset reason including brownout at every boot and display it.
- RP2350 GPIO is **not 5 V tolerant** — all connected modules are 3.3 V logic (verified in guide §4.1). Document this in the board header for future additions.
- Wi-Fi and ELRS are both 2.4 GHz: Wi-Fi **off when armed** (policy enforced by state machine). Expect minor bench interference when AP + RC run simultaneously; the ELRS range test (pre-flight) is done with Wi-Fi off.

### 3.4 Debug Probe, SWD, and host communication — the no-UART-conflict plan

Both hardware UARTs are already allocated (UART0 = CRSF on GP0/GP1, UART1 = GPS on GP8/GP9), and the
RP2350 has only two. So the debug/host channels are chosen to consume **zero UARTs and zero GPIOs**:

| Channel | Used for | Conflict |
|---|---|---|
| **SWD** via Debug Probe "D" port | Flashing (OpenOCD), breakpoints, GDB, optional RTT logging | **None.** SWDIO/SWCLK are dedicated RP2350 debug pins, not GPIOs — nothing on the pin map is touched. |
| **USB CDC** (`pico_stdio_usb`) | CLI, serial monitor, boot banner, logs (`CliTask`) | **None.** USB is independent of both UARTs. |
| Debug Probe **"U" (UART) port** | **Leave unwired.** | Would require a hardware UART we don't have — never repurpose the CRSF or GPS pins for debug serial. |

**Wiring.** The Pico 2 W has a 3-pin JST-SH debug connector at the board edge: **SWCLK — GND — SWDIO**.
Connect it to the probe's **"D"** port with the keyed JST-SH↔JST-SH cable (foolproof). If using the
jumper-wire breakout cable instead, as supplied: orange = SWCLK (SC), black = GND, yellow = SWDIO (SD).
The probe's own USB goes to the PC; the Pico's micro-USB also stays connected for CDC CLI + power on
the bench. Common ground is inherent via the SWD cable.

**Toolchain integration (the agent implements in Phase 1):**

- OpenOCD: `openocd -f interface/cmsis-dap.cfg -f target/rp2350.cfg -c "adapter speed 5000"`; flash task: `program build/debug/gasb_one.elf verify reset exit`. Keep `GASB: Flash with Picotool` and UF2 drag-drop as fallbacks.
- `launch.json`: Cortex-Debug (or the Pico VS Code extension's debug config) against OpenOCD; both Cortex-M33 cores are exposed — document how to select/halt each core, and enable FreeRTOS thread awareness if the pinned OpenOCD build supports it for the SMP port.
- **Watchdog + debugger:** configure the RP2350 watchdog to **pause while the cores are halted** (SDK pause-on-debug behavior) so breakpoints and single-stepping don't cause watchdog resets. Verify this explicitly in the Phase 2 watchdog test.
- Probe serial number parameterized (env/CMake preset), never hard-coded, per TOOLCHAIN.txt.

**Bench realities to document in `BRING_UP.md`:**

- Halting on a breakpoint stops both the 1 kHz loop and CRSF servicing — after resume, expect RC frame-age timeout, loop-deadline counters, and possibly failsafe entry. That is correct behavior, not a bug; clear counters or reboot after a debug session before judging timing stats.
- A long halt can make the host drop the USB CDC port (TinyUSB stops being serviced); reconnect the monitor after resuming. This is the one weakness of USB-CDC-as-console — SWD/GDB and RTT are unaffected by halts, which is why the probe is the primary debug path.
- Never debug-halt while armed or with servo/ESC power applied beyond bench-test needs; prop stays off for all debugger work.

**Optional halt-tolerant log channel (only if ever needed):** a TX-only **PIO UART** at 115 200 baud on a
genuinely free pin (GP10 or GP11 — I2C1 is unused in this build) wired to the probe's **"U"-port RX
(yellow) + GND**. This gives a text stream that survives USB re-enumeration without touching UART0/UART1.
Do not implement unless USB CDC proves insufficient; GP3 remains forbidden and reserved pins untouched.

---

## 4. RC-community protocol standards (compatibility requirements)

These are the standard protocols used across the RC ecosystem (Betaflight/iNav/ArduPilot/ExpressLRS).
Implement them to spec so the aircraft interoperates with standard transmitters, receivers, and tooling.

### 4.1 CRSF (Crossfire serial protocol — used by ExpressLRS)

- **UART: 420 000 baud, 8N1, NOT inverted, full duplex** on UART0. (Neither source doc stated the baud — this is the CRSF/ELRS standard and is required.) No half-duplex, no inverter — if that seems needed, something else is wrong.
- Frame format: `[dest_addr][len][type][payload...][crc8]`. `len` = count of bytes after the len byte (type + payload + crc). Max frame 64 bytes. Frames addressed to the FC arrive with dest `0xC8` (CRSF_ADDRESS_FLIGHT_CONTROLLER).
- CRC8: polynomial **0xD5** (DVB-S2), init 0x00, computed over type + payload. Reject on mismatch; count rejects.
- **`0x16` RC_CHANNELS_PACKED**: 22-byte payload, 16 channels × 11 bits, little-endian bit-packed. Value range 172–1811, center 992. Standard µs conversion (Betaflight-compatible): `us = 1500 + (ticks − 992) * 5 / 8` → 172→987.5 µs, 992→1500 µs, 1811→2012 µs. Normalize from ticks, but expose µs in CLI/HTTP because that is what RC users expect to see (~1000–2000).
- **`0x14` LINK_STATISTICS**: uplink RSSI (ant 1/2, dBm negated), link quality %, SNR, active antenna, RF mode, TX power; downlink equivalents. Parse and expose — LQ/RSSI display is standard practice.
- Robust parser: byte-stream reassembly through a fixed ring buffer (UART IRQ or DMA fills it; parsing in a high-priority Core 0 task), resync on bad length/CRC, counters for CRC errors / length errors / resyncs / frames OK. Publish only complete validated 16-channel snapshots, atomically, with timestamp + sequence number. Never publish a partial frame.
- **Failsafe semantics (ELRS default):** on link loss the receiver simply **stops sending RC frames** ("no pulses"). Link-loss detection is therefore the FC's own frame-age timeout. Default `rc.timeout_ms = 300` (warn/failsafe-enter), independent staleness re-check inside the Core 1 flight loop (a stuck Core 0 parser must still produce failsafe, not frozen controls).
- **Telemetry frames (FC → RX → handset)** — implement in Phase 9, standard sensor IDs the ELRS/EdgeTX ecosystem expects:
  - `0x08` BATTERY_SENSOR: voltage (dV, big-endian), current (dA), used capacity (mAh), remaining %
  - `0x02` GPS: lat/lon (deg × 1e7), groundspeed (km/h × 10), heading (deg × 100), altitude (m + 1000 offset), satellite count
  - `0x1E` ATTITUDE: pitch/roll/yaw (int16, rad × 10 000)
  - `0x21` FLIGHT_MODE: null-terminated string
  This gives voltage/LQ alarms on the EdgeTX handset with zero custom transmitter setup — the standard RC telemetry path.

### 4.2 Channel map — **correction to both source documents**

ExpressLRS **requires AETR** channel order on channels 1–4 (ch1 = Aileron/roll, ch2 = Elevator/pitch,
**ch3 = Throttle**, ch4 = Rudder/yaw), and treats AUX1 (ch5) as the arm channel by convention.
Both source documents map throttle to **ch4** and yaw to ch3 — that contradicts the ELRS-required AETR
order and the EdgeTX default, and would fail with a stock ELRS setup.

**Resolution:** default channel map is AETR — `roll=1, pitch=2, throttle=3, yaw=4, arm=5 (2-pos), mode=6 (3-pos)` —
and the map is fully configurable via parameters (`rc.map.roll` … `rc.map.mode`). Phase 4 verification
confirms the live map stick-by-stick before anything downstream consumes it. Yaw is mapped but unused
(no rudder on a wing); keep it as an architectural axis.

Additional RC-input requirements: per-channel min/center/max calibration, deadband (default 0 for
serial receivers), optional reversal, optional expo (FC-side, off by default — pilot may use TX expo),
range validation (reject frames with channels outside 800–2200 µs equivalent),
**no transmitter-side elevon mixing ever** (mixing happens after the control laws, in the FC — guide §9.1).

### 4.3 GPS — NMEA 0183 now, UBX-ready

- NEO-6M on UART1, 9600 baud, 1 Hz defaults. Parse **RMC** (fix, lat/lon, speed, course, time) and **GGA** (fix quality, sats, HDOP, altitude); tolerate GSA/GSV/VTG by skipping cleanly.
- Checksum: XOR of chars between `$` and `*`, two hex digits; verify always. Bounded line buffer (82 chars per spec + margin), partial/malformed/overflow handling, no `sscanf` in hot paths, no unbounded string ops.
- Parser sits behind an `IGps` interface; a UBX protocol parser (and CFG-RATE/CFG-PRT reconfiguration to 5 Hz) can be added later without touching navigation, HTTP, or logging code.

### 4.4 Actuator outputs — standard RC PWM

- Servos: 50 Hz, pulse 1000–2000 µs initial conservative limits (MG90S tolerates 500–2400 µs; widen only deliberately via parameters), center 1500 µs, per-servo reversal, slew limiting available.
- ESC: standard PWM 50 Hz, 1000–2000 µs, arm-gated, min-throttle on boot/disarm/failsafe. FLYCOLOR 30 A accepts 50–490 Hz; keep 50 Hz initially. Architecture leaves room for a future DShot backend behind `IActuatorOutput` (PIO-based) — do not implement now.
- Elevon mixing (guide §9): `left = Lsign·(Gp·pitch − Gr·roll)`, `right = Rsign·(Gp·pitch + Gr·roll)`; **normalize on saturation** (divide both by the max |value| if > 1.0 — preserves pitch/roll ratio; never clip sides independently); default gains 0.5 for first flight; all four signs/gains are parameters.

### 4.5 Future compatibility (architecture hooks only, no implementation now)

- MAVLink over a serial/Wi-Fi link (GCS compatibility) — keep telemetry encoding behind an interface.
- MSP (Betaflight-configurator ecosystem) — not planned, do not preclude.
- UBX, DShot, CRSF telemetry extensions — behind existing interfaces.

---

## 5. Corrections and decisions from document review

1. **Channel order** — both docs say throttle=ch4/yaw=ch3; ELRS requires AETR (throttle=ch3). Corrected per §4.2; verified live in Phase 4. *(Report this to the owner during Phase 4 verification: his EdgeTX model should be AETR with arm on ch5.)*
2. **CRSF baud unstated** in both docs → fixed at the standard 420 000 (§4.1).
3. **Arduino/madflight content in the build guide** (its §8, §11) is superseded by the native-SDK requirement; the guide remains authoritative for hardware, wiring, power, mixing math, bring-up sequencing, and safety checks.
4. **Phase reordering vs TOOLCHAIN.txt** per owner instruction: RC link (CRSF) is the first hardware subsystem (his link is already up); then sensors one at a time, each verified over CLI + HTTP. Battery ADC moved before baro/GPS because it is the simplest driver and proves the snapshot→CLI→HTTP telemetry plumbing with minimal risk. Flash parameter persistence moved earlier (before calibrations, which need to persist). IMU comes after the simpler sensors — it is the highest-risk driver and brings the flight loop with it.
5. **Guide's madflight parameter names** (`imu_gizmo` etc.) are irrelevant to this codebase; the *values* they encode (SPI0, alignment-by-measurement philosophy, CRSF, BMP388 on I2C0, AK8963-may-be-absent) carry over as requirements.
6. **Counterfeit MPU-9250 handling** (both docs): detect AK8963 at startup (via I2C-master pass-through at sub-address 0x0C, WHO_AM_I = 0x48). If absent → report "MPU-6500 (no magnetometer)", mark heading source unavailable, block magnetometer-dependent modes, continue everything else. Never fabricate heading.
7. **15-second still window at power-up** (guide stage 8) becomes a *conditional* startup gyro-bias calibration with stationary detection (variance + gravity-magnitude checks); if motion is detected, keep last saved calibration and report the skip — never overwrite good calibration with a bad one.

---

## 6. Architecture snapshot

Full details in TOOLCHAIN.txt (domains, task table template, IPC rules, diagrams list). Summary the
agent expands in Phase 0:

- **Core 1:** `FlightLoopTask` (highest prio, IMU-DRDY-notified, ~1 kHz): acquire → validate → AHRS → read RC snapshot → mode/failsafe eval → controllers → elevon mix → limit → atomic actuator commit → downsampled telemetry publish → timing stats. Sub-rate scheduling inside the loop (attitude 100–250 Hz, servo commit 50 Hz).
- **Core 0:** `RcInputTask` (high), `GpsTask`, `BarometerTask`, `BatteryTask`, `HealthTask`, `LoggerTask`, `HttpTask`, `CliTask`, `ConfigurationTask`, `WatchdogSupervisor` (feeds hardware watchdog only when required heartbeats — including Core 1's — are current).
- IPC: single-element latest-value mailboxes for sensor/RC snapshots; bounded event queues for commands; ring buffer for logging; direct task notifications for ISRs. All bounded, all counted, all timestamped.
- Interfaces: `IImu, IMagnetometer, IGps, IBarometer, IRadioInput, IActuatorOutput, IBatteryMonitor, IParameterStore, ILogSink, IClock` — compile-time driver selection.
- State machines: Arming (`BOOT → SELF_TEST → DISARMED ⇄ ARMING_CHECK → ARMED → FAILSAFE/FAULT`, plus `MAINTENANCE`) separate from flight mode (`MANUAL`, `RATE_ASSIST`, `ATTITUDE_ASSIST`, later `HEADING/ALT/NAV/RTL`). Assistance is a mode + per-axis authority arbitration — not a naive 0–100 % blend of unrelated control laws.
- Repository tree, CMake presets, VS Code tasks, warning set, versioning: exactly as specified in TOOLCHAIN.txt.

---

## 7. Phase execution protocol (applies to every phase)

The agent works **one phase per session/step** and stops for owner verification on hardware.

**Before writing code, state:** phase number + goal; acceptance criteria; files to create/modify; hardware that may be connected; safety precautions.

**Deliver:** the code; resulting file tree; build/flash/test commands (CMake preset + Ninja + UF2 path and picotool alternative); expected USB-CLI output; expected HTTP output (endpoint + example JSON); native-test results (honestly); compiler warnings; RAM/flash usage; known limitations; the bench verification checklist the owner runs.

**Then stop.** Do not begin the next phase until the owner reports the checklist passed. Record results in `docs/BRING_UP_LOG.md` (date, firmware version, git commit, checklist outcomes, anomalies).

**Every phase's definition of done includes:** clean build with project warnings addressed; native unit tests passing for any hardware-independent logic added; new CLI command(s) and HTTP endpoint(s) working; health reporting integrated (`INITIALIZING/OK/DEGRADED/FAILED/STALE/NOT_PRESENT`); no regression in flight-loop timing stats (once the flight loop exists); actuator pins safe at all times.

---

## 8. Phases

> Mapping note: Phases 0–3 correspond to TOOLCHAIN.txt Phases 0–3. From Phase 4 on, the order is
> adjusted per §5.4. TOOLCHAIN.txt's per-phase content still applies wherever referenced.

### Phase 0 — Architecture confirmation (no firmware)
Read both source docs. Produce: module architecture, full task table (name/core/priority/stack/trigger/rate/WCET target/queues/failure behavior/heartbeat), the 13 Mermaid diagrams listed in TOOLCHAIN.txt, repository tree, parameter list draft, risk register, and any *genuinely unresolved* questions (most are pre-answered in §1). **Stop for approval.**

### Phase 1 — Toolchain and skeleton
VS Code Pico extension project targeting `pico2_w`; pinned pico-sdk + FreeRTOS-Kernel SMP submodules; CMake presets (debug/release/size/test); Ninja; warning set; build metadata (version/commit/SDK/FreeRTOS/timestamp printed at boot); UF2+ELF+MAP+size report; `compile_commands.json`; Catch2 (pinned) native-test target with one trivial test; `.vscode/` tasks incl. Flash UF2, Serial Monitor, Run Native Tests; FreeRTOS boots with a heartbeat task per core printing core ID.
**Hardware:** Pico 2 W + USB + Debug Probe on the SWD connector (§3.4). **Verify:** clean build; UF2 flashes; OpenOCD flash-via-probe works; GDB attaches, hits a breakpoint in `main`, resumes; USB serial shows version banner + both cores alive. No Arduino symbols anywhere (`grep` check).

### Phase 2 — Board definition, CLI, state machine, health scaffolding
`BoardDefinition` + compile-time pin validation (§3.2); system state machine (BOOT/SELF_TEST/MAINTENANCE/DISARMED/…); GP6 LED patterns per state; reset-reason capture (incl. watchdog/brownout) reported at boot; USB CLI (`help, version, status, tasks, health, reboot, maintenance on/off`) with bounded line buffer; task monitor (stack high-water, per-task CPU); parameter registry in RAM with typed, range-validated parameters and `config list/get/set`; watchdog supervisor skeleton (heartbeat registry, not yet feeding on Core 1 health).
**Hardware:** Pico 2 W + LED. **Verify:** CLI responds; LED patterns track state; `tasks` shows both cores' tasks with affinity; watchdog test resets and the reason is reported on next boot; sitting at a GDB breakpoint does **not** trigger a watchdog reset (pause-on-debug works, §3.4); GP2/4/5 configured as inactive-safe.

### Phase 3 — HTTP maintenance server
CYW43 init (FreeRTOS-aware, per official pinned-SDK examples), AP mode with WPA2 + static IP + DHCP; lwIP `NO_SYS=0`; bounded HTTP server (fixed request/response buffers, timeouts, small client limit); embedded static dashboard (plain HTML/CSS/JS compiled in, no CDN); bounded JSON writer; endpoints `GET /api/v1/status`, `/health`, `/tasks`; Server-Sent Events stream at 5–10 Hz; Wi-Fi lifecycle tied to system state (off when armed — testable via CLI now).
**Hardware:** Pico 2 W only. **Verify:** phone connects to AP; dashboard live-updates without internet; HTTP load does not disturb Core 1 heartbeat timing (measure and print); `maintenance off` / simulated arm kills Wi-Fi cleanly.

### Phase 4 — CRSF RC input  ← first external subsystem (link already up)
UART0 @ 420 000 8N1; IRQ (or DMA) → fixed ring buffer → `RcInputTask` parser per §4.1; CRC/length/resync counters; LINK_STATISTICS; atomic validated 16-channel snapshots (ticks + µs + normalized floats); channel map per §4.2 (configurable, default AETR); per-channel calibration + deadband + reversal; frame-age tracking and `rc.timeout_ms` link-loss detection; arm(ch5)/mode(ch6) decode as *reported values only* (nothing acts on them yet); CLI `rc` (live channels µs + normalized, LQ, RSSI, frame age, error counters); HTTP `GET /api/v1/rc` + dashboard radio card + SSE fields; native tests against a recorded/synthetic CRSF corpus (good frames, bad CRC, truncated, burst resync, channel-value boundaries) plus `tools/send_test_crsf.py`.
**Hardware:** + RP3 receiver (no servos, no ESC, no motor).
**Verify (with the owner's live handset):** every channel responds; **map check** — throttle stick moves ch3, roll ch1, pitch ch2, yaw ch4 (if not, fix the model to AETR or adjust `rc.map.*` and record it); roll and pitch arrive **unmixed** (moving one stick changes one channel); arm switch toggles ch5 cleanly; sticks-at-rest values plausible (≈1500 µs centers, ≈1000 µs throttle low); powering off the TX → frame age grows, link-loss flag within `rc.timeout_ms`, error counters stable; CRC-corrupt frames rejected (test script).

### Phase 5 — Parameter persistence (flash)
Dual-slot versioned store in internal flash (magic/version/length/revision/CRC), newest-valid-wins, safe-default fallback with fault report, no-arm-after-corruption; `config save`; flash writes only while disarmed, centralized, using the SDK-safe procedure verified under FreeRTOS SMP (both cores coordinated); flash layout documented with space reserved for future OTA.
**Verify:** set→save→power-cycle→value persists; corrupt one slot (test hook) → other slot recovers + fault shown; corrupt both → defaults + fault + arming blocked until acknowledged.

### Phase 6 — Battery monitor
GP28/ADC2 driver: oversampling, filtering, calibrated `battery.scale` (multimeter workflow via CLI `cal battery <measured_v>`), per-cell estimate (`battery.cell_count`), warning/critical thresholds, implausible-reading detection (open divider ≈ 0 V).
**Hardware:** + battery via divider (props/motor absent). **Verify:** matches multimeter within ±0.1 V after calibration; calibration persists; alarms trigger at configured thresholds; CLI `battery`, HTTP `/api/v1/battery`, dashboard card.

### Phase 7 — BMP388 barometer
I2C0 driver: chip-ID check, factory compensation (Bosch algorithm), oversampling/ODR/IIR config, pressure (Pa) + temperature, relative altitude + zeroing, plausibility checks, timeout/disconnect detection with bus recovery, error counters.
**Hardware:** + BMP388. **Verify:** plausible local pressure; stationary noise ≈ few Pa RMS (guide: ~3 Pa); unplugging sensor → DEGRADED/FAILED health, no I2C lockup, system otherwise unaffected; CLI `baro`, HTTP `/api/v1/barometer`.

### Phase 8 — GPS
UART1 NMEA parser per §4.3 behind `IGps`; fix state, lat/lon, altitude, ground speed/course, sat count, HDOP; stale-data detection; health integration.
**Hardware:** + NEO-6M. **Verify:** indoors → parser runs, no-fix state clean; outdoors → valid fix, sane coordinates/sat count (cold start may take minutes — normal); malformed-NMEA fuzz tests pass; GPS loss/absence never degrades anything else; CLI `gps`, HTTP `/api/v1/gps`.

### Phase 9 — CRSF telemetry output
FC→handset frames per §4.1: BATTERY_SENSOR, GPS, FLIGHT_MODE now; ATTITUDE placeholder until Phase 12. Scheduled, rate-limited, interleaved with parsing on the full-duplex UART.
**Verify:** EdgeTX telemetry screen shows pack voltage matching CLI within 0.1 V; GPS coordinates appear once fixed; handset low-voltage alarm configurable against the received sensor. This is the standard RC telemetry path working end-to-end.

### Phase 10 — MPU-9250 driver + flight-loop skeleton
SPI0 driver: WHO_AM_I, reset/startup verification, gyro/accel range + DLPF + ODR config, burst reads, GP22 DRDY ISR → `FlightLoopTask` notification (Core 1, highest priority); 1 kHz acquisition with timestamp/sequence/validity; AK8963 detection per §5.6 (present → mag samples at 100 Hz; absent → clear report, heading marked unavailable); error counters, bus timeout, reinit policy; timing instrumentation (period, WCET, jitter, deadline misses, IRQ-to-read latency) published to Core 0.
**Hardware:** + MPU-9250 (keep SPI leads <10 cm per guide). **Verify:** stable 1 kHz for a ≥30 min bench run, zero SPI errors, interrupt count == sample count; axis sanity (rotate → correct gyro sign per NED); mag presence verdict printed either way; HTTP `/api/v1/imu` shows downsampled data without disturbing loop timing; CLI `imu`, `timing`.

### Phase 11 — IMU orientation + calibration
Board-to-airframe rotation parameter set by measurement (guide stage 2 procedure): CLI `imu raw` while holding level / nose-down / right-wing-down must read az≈+1 g, ax≈+1 g, ay≈+1 g respectively (NED); gyro-bias calibration (commanded + conditional startup per §5.7) with stationary detection and quality metric; accelerometer offset/scale capture; CalibrationManager state machines; calibration persisted with CRC + firmware version + sensor identity; bad calibrations rejected, never silently applied.
**Verify:** all three orientation checks pass exactly (no "near miss" — guide is emphatic); calibration survives power cycle; moving the airframe during startup-cal → skip reported, old data kept.

### Phase 12 — AHRS (Mahony)
Quaternion Mahony filter (port a permissively-licensed reference or implement clean; record provenance): gyro integration + accel tilt correction, optional mag correction gated on mag health, dt validation, accel-magnitude rejection, quaternion normalization, NaN/Inf detection → attitude-invalid flag, initialization state. Runs in the 1 kHz loop within budget. Native replay tests using recorded IMU CSV (stationary drift, tilt sequence). Attitude → CRSF ATTITUDE telemetry + `/api/v1/attitude` + dashboard horizon readout.
**Verify:** roll/pitch track physical tilt (guide stage 2 `pahr` equivalent); stationary drift measured and recorded; yaw behavior matches mag verdict; loop timing still in budget; long-run (≥1 h) with no numerical faults.

### Phase 13 — Servo output + elevon mixer
`IActuatorOutput` PWM backend (GP4/GP5 @ 50 Hz, §4.4 limits/centers/reversal, atomic frame commit, boot-safe neutral, arming gate, failsafe output); elevon mixer per §4.4 as pure hardware-independent code with the full native-test battery (neutral, full deflections, combined, saturation-normalization, reversals, NaN); maintenance-mode servo test (HTTP + CLI, disarmed-only, timeout, stop command); MANUAL passthrough wiring RC→mixer→servos gated on a bench-test enable.
**Hardware:** + both servos + Buck #1. **Motor phase wires disconnected. No prop in the building.**
**Verify (guide stage 4):** pitch up → both elevons up; roll right → right up/left down; equal throw; flush at 1500 µs (mechanical trim); signs fixed via parameters one at a time; TX off → outputs to failsafe neutral; HTTP cannot move servos outside maintenance mode.

### Phase 14 — Arming, MANUAL mode, failsafe framework
ArmingManager with full check list (RC fresh, throttle low, arm-switch transition, IMU/AHRS healthy, loop timing OK, battery OK, config valid — GPS/baro **not** required for MANUAL); explicit rejection reasons; ModeManager (MANUAL now, switch decode from ch6); FailsafeManager with the conservative policy table from TOOLCHAIN.txt (RC loss → defined safe response, never untested RTL); ControlArbiter skeleton (per-axis authority source reporting); Wi-Fi forced off on arm.
**Verify:** valid sequence arms; each violated precondition rejects with the correct reason (CLI + HTTP show it); RC-loss in armed state → failsafe entry + safe outputs + event log; disarm always instant; mode/authority visible everywhere.

### Phase 15 — SD black-box logging *(optional hardware — skippable without blocking later phases)*
SPI1 + pinned FatFs; LoggerTask sole filesystem owner; fixed binary record format (magic/version/type/length/timestamp/CRC) fed by a bounded ring buffer with drop counters; log-per-session with config+build header; host-side `tools/decode_log.py` + CSV export; log list/download over HTTP while disarmed.
**Verify:** logging adds zero Core 1 deadline misses; card removal detected and tolerated; decoder round-trips; power-loss behavior documented.

### Phase 16 — Rate assist
Per-axis rate PID (roll/pitch) with anti-windup, saturation feedback, parameterized gains; bumpless MANUAL↔RATE transfer (integrator init from current output); bench disturbance testing; full logging of setpoint/measurement/output.
**Verify (bench, guide stage 5 sense-check applies):** corrective direction opposes motion on both axes; no oscillation at conservative gains; transitions bumpless; unit tests for PID/anti-windup pass.

### Phase 17 — Attitude assist (FBWA)
Outer attitude loop (bank/pitch angle setpoints from sticks, configurable max bank/pitch) cascaded onto the rate loop; mode-entry guard requires valid attitude; pilot override semantics; integrator management.
**Verify (guide stage 5 — the critical 90-second check):** nose down → both elevons UP; bank right → right elevon DOWN, left UP; bank left → reverse; every axis *fights* the disturbance; reversed-axis condition is loudly diagnosable; mode refuses entry with invalid attitude.

### Phase 18 — Motor bench test
**PROP REMOVED — say it out loud (guide stage 6).** ESC on GP2 enabled: safe startup (min throttle), arm gate, throttle range calibration if the ESC requires it, direction check (swap two phase wires if wrong), smooth response, immediate disarm cut; run motor at part throttle while watching IMU timing/vibration and battery-rail behavior — no resets, no IMU data loss, no attitude corruption; status LED behavior under vibration verified.

### Phase 19 — Ground validation → first flight
Execute the guide's stage 7–8 and §12 checklist end-to-end: full sensor suite check (`calinfo` equivalents), ELRS ground range test (Wi-Fi off), CG per airframe spec, failsafe injection tests, watchdog test, log verification, 15 s still window honored, MANUAL-reachable-without-looking confirmed. First flight in MANUAL only, per the guide; assisted modes only after clean manual flight + log review (TOOLCHAIN Phase 19+ ordering).

---

## 9. Deliverables recap per phase

Every phase ships: code + tests + CLI command(s) + HTTP endpoint/dashboard update + health integration
+ docs update (`ARCHITECTURE.md` / `HTTP_API.md` / `BRING_UP_LOG.md`) + the owner's bench checklist.
Nothing advances until the checklist passes on hardware. Flight readiness is earned in Phases 13–19,
never declared from a compiler.
