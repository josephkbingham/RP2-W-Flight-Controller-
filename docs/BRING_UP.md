# GASB ONE Bench Bring-Up

This is the **expanded runbook for phases that are being or have been executed**: allowed hardware,
exact commands, expected console output, and the checklist as it was actually run.

The forward-looking plan for *every* phase — steps, automated tests, and owner checkboxes — is
[`PHASE_PLAN.md`](PHASE_PLAN.md). A phase's section is expanded here from that plan when the phase
starts; results go to [`BRING_UP_LOG.md`](BRING_UP_LOG.md). See [`README.md`](README.md) for how the
documents relate.

The USB CDC console is the Pico's own native USB port (`2E8A:0009`, currently `COM4`), resolved by
`pwsh -File tools/gasb_serial.ps1`. The Debug Probe's UART port is unwired by design. See
[`BUILDING.md`](BUILDING.md#host-ports-and-probe-identity).

## Phase 1 — Toolchain and SMP skeleton

### Allowed hardware

- Raspberry Pi Pico 2 W.
- Pico native USB cable for power and USB CDC.
- Official Raspberry Pi Debug Probe connected only to the dedicated SWCLK/GND/SWDIO connector.

Leave every receiver, sensor, LED, servo, ESC, motor, battery, and external rail disconnected. The Debug Probe UART port is not used. The propeller must not be fitted.

### Build and flash

Follow `docs/BUILDING.md`, build Debug and Release, then flash through both UF2/native USB and SWD where available. GDB must stop in `main`, resume, and show both heartbeat core IDs afterward.

Expected USB CDC output begins with fields equivalent to:

```text
GASB ONE
phase:       1 - native toolchain and SMP skeleton
firmware:    0.1.0
git:         <12-character commit> (clean)
pico-sdk:    2.2.0
FreeRTOS:    4269c69a16f924c11adeedbb31591f6fad9f41b2
build:       Debug
compiler:    <Arm GNU version>
timestamp:   <UTC ISO-8601>
board:       pico2_w
platform:    rp2350-arm-s (Arm Cortex-M33)
console:     USB CDC only; UART0=CRSF reserved, UART1=GPS reserved
outputs:     unconfigured; connect no actuators or external modules
heartbeat: core0 expected=0 actual=0 ... stack_free=<words> | core1 expected=1 actual=1 ... stack_free=<words>
```

The USB CDC port may disappear during a long GDB halt because TinyUSB is not serviced. Reconnect the monitor after resume. A later watchdog must pause on debug. Never halt with an armed aircraft or powered actuators; Phase 1 has neither.

### Owner checklist

- [ ] Recursive submodule status matches `docs/DEPENDENCIES.md`.
- [ ] Debug configure/build is clean and creates all documented outputs.
- [ ] Release configure/build is clean and creates all documented outputs.
- [ ] Native tests and prohibited-Arduino check pass.
- [ ] UF2 BOOTSEL/native-USB flash succeeds.
- [ ] OpenOCD SWD program/verify/reset succeeds.
- [ ] GDB attaches to RP2350 Arm, stops at `main`, and resumes.
- [ ] USB banner reports the expected board/platform/dependency/build fields.
- [ ] Heartbeats repeatedly report Core 0 actual 0 and Core 1 actual 1.
- [ ] Both heartbeat stack high-water values remain nonzero and stable.
- [ ] No UART or external GPIO is configured by the application.
- [ ] No receiver, sensor, actuator, battery, or propeller was connected.

Do not start Phase 2 until every applicable item is reported and recorded in `docs/BRING_UP_LOG.md`.

## Phase 2 — Board health and maintenance mode

### Allowed hardware

- Raspberry Pi Pico 2 W, native USB, and the official Debug Probe (optional).
- One external status LED only: GP6 → 330 Ω resistor → LED anode; LED cathode → GND.

Keep the RP3 receiver, GPS, barometer, IMU, SD card, battery, ESC, servos, motor, propeller, and every actuator-power rail disconnected. GP2, GP4, GP5, and GP7 are driven SIO-low with their PWM slices disabled; Phase 2 never produces pulses.

### Candidate, build, and flash

Build and flash the current committed Phase 2 candidate. The firmware banner must report the same
commit as the checked-out candidate and mark it `(clean)`.

```powershell
cmake --preset debug
cmake --build --preset debug
cmake --build --preset flash-swd
```

Native USB/BOOTSEL flashing remains valid as an independent check. Reconnect the USB CDC monitor after either flash path.

Expected initial output is equivalent to:

```text
GASB ONE
phase:       2 - board health and maintenance mode
git:         <current Phase 2 candidate> (clean)
board:       pico2_w
platform:    rp2350-arm-s (Arm Cortex-M33)
outputs:     GP2/GP4/GP5/GP7 SIO-low; PWM disabled; connect no actuators
gasb_one: phase=2 board=pico2_w platform=rp2350-arm-s reset=<reason>
safety: GP2 GP4 GP5 GP7 SIO-low; PWM disabled; no external actuator power permitted
phase2: self-test passed; state=DISARMED; type help
gasb>
```

### Ordered USB CLI check

Run each command and retain the complete serial output for the log:

```text
help
status
health
tasks
config list
config set watchdog.timeout_ms 1500
maintenance on
config set watchdog.timeout_ms 1500
led test
watchdog enable
watchdog status
watchdog disable
config set system.maintenance_timeout_s 30
maintenance off
maintenance on
watchdog test
```

`config set watchdog.timeout_ms 1500` must be rejected before maintenance and accepted after `maintenance on`. Set `system.maintenance_timeout_s` to 30, leave the board untouched for 30 seconds, and confirm the console reports `notice: maintenance timeout expired; state=DISARMED`; `status` must then report `state=DISARMED`. Re-enter maintenance before `watchdog test`. The watchdog test intentionally resets the board; wait for the USB port to reappear, then run `status` and confirm `reset=WATCHDOG_TIMEOUT` and `state=DISARMED`.

### Owner checklist

- [ ] Build Debug and Release from the exact committed Phase 2 candidate and record ELF/UF2 paths, warnings, and size reports.
- [ ] Flash by native USB and by SWD; verify the normal USB CDC banner reports `phase=2`, `state=DISARMED`, and `outputs=GPIO_LOW pwm=DISABLED`.
- [ ] Run `status`, `health`, and `tasks`. Confirm each task reports its expected and actual affinity mask, observed Core 0/Core 1 identity, and nonzero `stack_free` value.
- [ ] Connect only the approved GP6 LED. Verify a short single pulse every second while `DISARMED`; run `maintenance on`, then verify a repeated triple-pulse pattern; run `led test` and verify the 5-second fast flash.
- [ ] Run `config list`; confirm all values say `persistence=RAM_ONLY`. Confirm `config set watchdog.timeout_ms 1500` is rejected outside maintenance and accepted inside it; power-cycle and confirm the default is restored.
- [ ] In maintenance, run `watchdog enable`, inspect `watchdog status`, then run `watchdog disable`. With the debugger halted, verify it does not reset while the watchdog is enabled (`debug_pause=ON`).
- [ ] Set `system.maintenance_timeout_s` to 30, enter maintenance, make no further commands, and confirm it automatically returns to `DISARMED` after 30 seconds.
- [ ] Last, in maintenance, run `watchdog test`. The board intentionally resets after the announced delay; after USB reconnects, `status` must report `reset=WATCHDOG_TIMEOUT` and `state=DISARMED`.
- [ ] Confirm no actuator connector or power rail was connected and GP2/GP4/GP5/GP7 remained low (scope/logic analyzer if available).

Record exact results, stack high-water values, LED observation, watchdog reset result, and anomalies in `docs/BRING_UP_LOG.md`. Do not tag or begin Phase 3 until the owner has confirmed every applicable item.

## Phase 3 — Local HTTP maintenance server

### Allowed hardware and safety

- Pico 2 W and native USB; the official Debug Probe and the verified GP6 LED are optional.
- Keep the receiver, sensors, battery, actuator rails, ESC, servos, motor, and propeller disconnected.
- GP2/GP4/GP5/GP7 remain SIO-low with PWM disabled. HTTP has no actuator or flight-control route.
- The AP and both network tasks are restricted to `DISARMED`/`MAINTENANCE` and Core 0.

### Build, flash, and first connection

Run the standing Debug, Release, native-test, and no-Arduino checks, then flash the exact clean
Phase 3 candidate. If CMake needs to build the CYW43 PIO assembler on a Windows machine without a
host C++ compiler, point `pioasm_DIR` to the official SDK 2.2.0 tools package supplied by the Pico
extension.

Expected console fields include:

```text
phase:       3 - local HTTP maintenance server
network:     AP-only 192.168.4.1; WPA2; web auth off; forced off before arm
phase3: self-test passed; state=DISARMED; AP startup=REQUESTED
wifi: AP ON at 192.168.4.1 channel=6 auth=WPA2 http=ON web_auth=OFF wifi_password=REDACTED
```

For the first controlled bench connection, join `GASB-ONE-SETUP` with WPA2 password
`gasb-one-setup`, then browse directly to `http://192.168.4.1`. There is no web login. Change the
Wi-Fi password in maintenance as shown in `HTTP_API.md`; confirm `config list`, `config get`,
`status`, API responses, and retained serial output never expose it.

### Ordered checks

1. Run `status`, `health`, and `tasks`. Confirm `Cyw43Worker` priority 13, `LwipTcpip` priority 12,
   and `Http` priority 5 all report affinity mask `0x1`; every stack margin is nonzero.
2. Confirm a phone/laptop receives a `192.168.4.x` DHCP lease and loads the dashboard with cellular,
   Ethernet, and upstream Wi-Fi disconnected.
3. Compare `/api/v1/status`, `/api/v1/health`, and `/api/v1/tasks` against CLI output at nearly the
   same instant. Confirm SSE remains live at no more than 5 Hz and reconnects after disconnect.
4. Use two browsers/clients concurrently. Hold both event streams open and confirm a third request
   receives `429` without a reset, leak, or stale health transition.
5. Send the parser-negative cases in `HTTP_API.md`: unsupported method, unsafe path, incomplete
   request held beyond 2 seconds, and a 1024-byte request. Observe `405/400/408/413` respectively.
6. Record `status` timing and heap fields at idle, then during five minutes of two-client HTTP + SSE
   traffic. `core0_max_gap_us`, `http_max_request_us`, free heap, Core 1 heartbeat, and all stack
   margins must remain bounded and stable; record the observed maxima.
7. Run `wifi off`; confirm both clients disconnect and the SSID disappears. Run `wifi on`; confirm
   DHCP/dashboard recovery. Run `wifi arm-test`; confirm the AP goes down while state remains
   `DISARMED` and outputs remain inhibited. Wi-Fi cannot be enabled in a genuinely armed state once
   Phase 14 introduces that transition.
8. Measure GP2/GP4/GP5/GP7 low for the entire run.

Record the exact candidate commit, Debug/Release sizes, task stack margins, heap minimum,
Core 0 maximum gap, HTTP maximum request time, client-limit verdict, Wi-Fi-password redaction verdict,
and all anomalies in `BRING_UP_LOG.md`. Do not begin Phase 4 until every Phase 3 item passes or an
explicit owner waiver is recorded, as occurred on 2026-08-04.

## Phase 4 — Report-only CRSF receiver input

### Allowed hardware and safety

- Previous Phase 3 hardware plus the RadioMaster RP3 receiver only.
- RP3 TX connects to Pico GP1/UART0 RX. Pico GP0/UART0 TX connects to RP3 RX for the reserved future
  telemetry direction. Use common ground and only the approved 3.3 V logic wiring.
- Keep GPS, barometer, IMU, SD card, battery, ESC, servos, motor, propeller, and every actuator-power
  rail disconnected. GP2/GP4/GP5/GP7 remain SIO-low with PWM disabled.
- Receiver arm and mode switches are diagnostics only. The firmware still rejects every arm request.

### Build, flash, and first checks

Build and flash the exact committed Phase 4 candidate. The startup log must include:

```text
gasb_one: phase=4 board=pico2_w platform=rp2350-arm-s
phase4: self-test passed; state=DISARMED; CRSF report-only
rc: UART0 GP1=RX GP0=TX baud=420000 format=8N1 inverted=NO duplex=FULL report_only=YES
```

Run `tasks` and confirm `RcInput` has priority 13, expected/actual mask `0x1`, observed core 0, and a
nonzero stack margin. Run `rc` with the transmitter on and verify all 16 channels, link values,
frame age, and counters. The default map must be AETR: roll ch1, pitch ch2, throttle ch3, yaw ch4,
arm ch5, mode ch6. Roll and pitch must arrive unmixed.

Open `http://192.168.4.1/api/v1/rc` and the dashboard radio card. They must agree with CLI `rc` for
the same instant. Power the transmitter off: `link_lost` must become true at 300 ms while CRC/length
counters remain stable. Restore the transmitter and confirm the link recovers without reboot.

Channel calibration is RAM-only until Phase 5 and is maintenance-gated. Examples:

```text
maintenance on
config set rc.channel.1.min_us 987
config set rc.channel.1.center_us 1500
config set rc.channel.1.max_us 2012
config set rc.channel.1.deadband_us 10
config set rc.channel.1.reversed 0
config set rc.channel.1.expo 0.200
```

For corrupt-frame injection, disconnect the RP3 TX wire first so two devices never drive GP1.
Connect a 3.3 V USB-UART adapter TX to GP1 plus common ground, then run:

```powershell
python tools/send_test_crsf.py --port COM7 --count 20 --corrupt
```

Confirm `crc_errors` increments, no RC sequence is published from corrupt frames, and reconnect the
RP3 wiring only after removing the adapter. Finish with a ten-minute live run: ring overflows must
remain zero and resync/CRC/length counters must remain stable.

## Phase 5 — Dual-slot parameter persistence

Keep the Phase 4 hardware boundary: Pico 2 W, GP6 LED, and RP3 receiver only. Actuator power,
battery, sensors, ESC, servos, motor, and propeller remain disconnected. Flash the Debug candidate;
the banner must report `phase=5`, and `tasks` must show `Configuration` on Core 0 with a nonzero
stack margin.

On a board whose configuration sectors have never been initialized, `config status` should show
both slots invalid, defaults fault active, and arming blocked. Initialize redundancy deliberately:

```text
config set safety.acknowledge_default_config 1
config save
config save
config status
```

The first save should report `DEGRADED_SAVE_AGAIN`; the second should report `FULL`. Then change a
non-secret value, save it, power-cycle, and confirm both the value and `persistence=SAVED` return:

```text
config set http.sse_hz 4
config get http.sse_hz
config save
reboot
config get http.sse_hz
config status
```

Run `config test-armed-save`; it must say the simulated armed save was rejected and flash was
unchanged. Destructive hooks exist only in Debug firmware and require `maintenance on`. Before each
single-slot test, issue `config save` until both slots are valid. Run `config test-corrupt a`, reboot,
and verify slot B recovers the expected saved value while health is degraded. Restore redundancy,
then repeat with `config test-corrupt b`. Finally restore redundancy, enter maintenance, run
`config test-corrupt both`, and reboot. Both slots must be invalid, defaults must load, configuration
health must be failed, and `arming_blocked=YES`; `config save` must be rejected until
`safety.acknowledge_default_config` is explicitly set to 1.

For the power-loss test, begin each repetition with both slots valid, modify a harmless value, issue
`config save`, and remove only USB board power while the save is in progress. Repeat five times.
Every next boot must load either the previous complete value or the new complete value—never a
partial record, reset loop, or invalid image. Record slot/revision results, the Configuration task
stack minimum, and all anomalies in `docs/BRING_UP_LOG.md`.

## Phase 6 — GP28/ADC2 battery monitor

Use the Phase 5 hardware plus only the approved battery divider. Keep every actuator rail, servo,
ESC, motor, and propeller disconnected. This bench phase is for the intended **3S pack only**. The
documented 10 kΩ/2.2 kΩ divider is not safe for a 5S or 6S pack because its GP28 voltage could
exceed 3.3 V.

Wire the divider before connecting the pack:

```text
battery + ---- R1 10 kΩ ----+---- GP28 / ADC2
                            |
                            +---- C8 100 nF ---- battery/Pico GND
                            |
                            +---- R2 2.2 kΩ ----- battery/Pico GND
```

Battery ground and Pico ground must be common. Never connect battery positive directly to GP28.
Power the Pico from native USB; the battery connection in this phase is measurement-only through
R1. Before plugging GP28 into the Pico, use the multimeter to confirm the divider node is below
3.3 V (a full 3S pack should be about 2.27 V).

Flash the Debug Phase 6 UF2. Existing Phase 5 version-2 slots should load with battery defaults and
`migration_pending=YES`; save twice to make both records canonical version 3:

```text
config status
config save
config save
config status
tasks
battery
```

Confirm `Battery` runs on Core 0 at priority 9 with nonzero stack margin. Before calibration, the
pack reading should be plausible. Measure the pack at its terminals, then enter that exact value:

```text
cal battery 12.34
battery
config get battery.scale
config save
reboot
battery
config get battery.scale
```

After filtering settles, CLI `battery`, `GET /api/v1/battery`, and the dashboard must agree and the
pack value must be within ±0.1 V of the meter. Repeat at a different pack voltage. Finally,
disconnect the battery-positive feed into R1 while leaving GP28, R2, and ground connected. R2 then
pulls the ADC node safely toward zero; `battery` must report `DISCONNECTED` and `health` must report
Battery `FAILED` without degrading unrelated components. Do not unplug GP28 and leave it floating,
and do not short GP28 or the pack to ground to perform this test.

## Phase 7 — BMP388 barometer on I2C0

Keep all actuators, actuator power, motor, propeller, IMU, and SD card disconnected. Power down the
Pico before changing wiring. For a 3.3 V-safe BMP388 breakout, connect:

```text
BMP388 VIN/VCC -> Pico 3V3(OUT), physical pin 36
BMP388 GND     -> Pico GND
BMP388 SDA     -> Pico GP20, physical pin 26 (I2C0 SDA)
BMP388 SCL     -> Pico GP21, physical pin 27 (I2C0 SCL)
BMP388 CS/CSB  -> 3V3 if exposed (selects I2C mode)
BMP388 SDO     -> GND for address 0x76, or 3V3 for 0x77; do not leave floating
```

Some breakout boards label regulated power `VIN`; others expose the bare sensor supply. Use 3.3 V
only unless that specific board's schematic says otherwise. Check whether the module already has
SDA/SCL pull-ups. The Bosch reference value is 4.7 kΩ to the sensor I/O supply; avoid fitting a
second strong set in parallel. The driver probes both `0x76` and `0x77`, uses I2C0 at 400 kHz, and
bounds each transaction to 5 ms. The 50 Hz default uses 4× pressure and 1× temperature
oversampling so the conversion fits safely inside its 20 ms ODR period; the registry rejects
ODR/oversampling combinations that cannot finish in time.

Flash `build/debug/gasb_one.uf2`. Version-4 configuration records migrate safely to version 5 with
BMP388 defaults. Save twice only when convenient to restore both canonical slots:

```text
config status
config get barometer.odr_hz
baro
health
tasks
```

`baro` must reach `present=YES valid=YES state=READY`, show chip ID `0x50`, and report the actual
address. Its register diagnostic should normally show `error=0x00 pwr_ctrl=0x33 osr=0x02
odr=0x02 config=0x04`; data-ready bits in `status` can vary depending on exactly when the command
runs. Wait until `noise_samples=250` (about five seconds at 50 Hz), then record
`noise_pa_rms`. Compare pressure with a local station as a sanity check; airport reports corrected
sea-level pressure, so an altitude correction may be needed before comparison.

Run `baro zero`, wait one sample, and confirm relative altitude is near 0.000 m. Raise the board
about one metre: relative altitude must become positive by roughly one metre. Then unplug only the
barometer while the board runs. Health must progress through `DEGRADED`/`FAILED`, the CLI/HTTP and
heartbeats must remain responsive, and the timeout/recovery counters must advance. Reconnect it and
confirm `READY` returns without a reboot. Finally compare CLI `baro`,
`GET /api/v1/barometer`, and the dashboard card, and run `tasks` to record Barometer and HTTP stack
margins.

## Phase 8 — NEO-6M GPS on UART1

Phase 6 battery checks may remain deferred. Keep all actuators, actuator power, motor, propeller,
IMU, and SD card disconnected. Power the GPS with the voltage
required by the specific breakout, but its UART logic connected to the Pico must be 3.3 V safe.
Connect a common ground and wire data as follows:

```text
NEO-6M TX  -> Pico GP9  (UART1 RX)
NEO-6M RX  -> Pico GP8  (UART1 TX, optional/reserved; firmware sends nothing)
NEO-6M GND -> Pico GND
```

Flash `build/debug/gasb_one.uf2`. Existing version-3 configuration slots load safely with GPS
defaults and `migration_pending=YES`. Save twice only when convenient to rewrite both slots as
version 4; GPS operation itself does not require that rewrite:

```text
config status
config get gps.baud
gps
health
tasks
```

With no GPS attached, `gps` must report `present=NO valid=NO` and health must show GPS
`NOT_PRESENT`, without delaying boot. At the default 9600 baud, an attached receiver should advance
the byte, line, and checksum-valid sentence counters. Indoors, `present=YES valid=NO` and GPS health
`DEGRADED` is an honest no-fix result. Outdoors, wait several minutes for a cold start, then compare
CLI `gps`, `GET /api/v1/gps`, and the dashboard. Record coordinates, satellites, HDOP, and
time-to-first-fix. Finally unplug/replug the GPS and verify `STALE` followed by recovery without a
reboot.

## Phase 9 — CRSF telemetry to RadioMaster/EdgeTX

Use the same hardware as Phase 8. Keep the RP3 full-duplex wiring already verified: RP3 TX to Pico
GP1/UART0 RX and Pico GP0/UART0 TX to RP3 RX, with a common ground and 3.3 V-safe logic. Keep the
IMU, SD card, servos, ESC, motor, propeller, and every actuator-power rail disconnected. Telemetry
does not enable arming or initialize PWM.

Flash `build/debug/gasb_one.uf2`. Version-5 slots load safely with default telemetry rates and
`migration_pending=YES`; telemetry works before saving. After confirming the candidate, two saves
rewrite both slots in canonical version-6 format:

```text
config status
config get telemetry.battery_hz
config get telemetry.gps_hz
config get telemetry.flight_mode_hz
config get telemetry.attitude_hz
telemetry
rc
gps
battery
tasks
```

Default rates are battery 2 Hz, GPS 2 Hz, flight mode 1 Hz, and attitude disabled. `telemetry` must
show rising queued/sent byte and flight-mode counters. GPS frames rise only with a fresh fix;
battery frames rise only with a valid GP28 divider reading. An intentionally absent/invalid source
increments `invalid_source_skips` and is not a failure. `queue_full`, `ring_overflows`,
`budget_deferrals`, and `encoding_errors` must remain zero. Current and consumed-capacity fields are
zero because the future GP27 current sensor is not installed.

On the RadioMaster, select the correct EdgeTX model and open its Telemetry page. Delete old sensors
if they could make the result ambiguous, start **Discover new sensors**, and wait at least 20
seconds with the RP3 linked. Stop discovery after the values appear. The flight-mode sensor should
show `DISARMED` (or `MAINTENANCE` only while that state is deliberately active). A fresh GPS fix
should populate position, speed/heading, altitude, and satellite count. Compare those values with
CLI `gps` and `/api/v1/gps`.

The battery sensor is deliberately suppressed until the approved 10 kΩ/2.2 kΩ/100 nF GP28 divider
and a valid pack measurement exist. Do not connect pack voltage directly to any GPIO. When that
circuit is ready, compare handset voltage with CLI `battery` within 0.1 V. Test the EdgeTX alarm by
temporarily setting its threshold just above the present received voltage, confirm it fires, then
restore the intended threshold; do not discharge a pack to a dangerous voltage for this test.

Record `rc` counters before discovery and again after at least five minutes. CRC errors, resyncs,
and RX-ring overflows must not increase because telemetry is active. Confirm `telemetry` agrees
with `GET /api/v1/telemetry`, and run `tasks` after the test to preserve the RcInput, CLI, and HTTP
minimum-ever stack margins.

## Phase 10 — MPU-9250 and the DRDY-driven flight loop

Add only the MPU-9250: GP16=MISO/SDO, GP17=CS/NCS, GP18=SCK, GP19=MOSI/SDI, GP22=INT/DRDY,
3.3 V, and common ground. Keep every SPI lead under 10 cm. Leave the SD card, servos, actuator
rails, ESC, motor, and propeller disconnected. GP2/GP4/GP5/GP7 must remain SIO-low with PWM
disabled.

Flash `build/debug/gasb_one.uf2`. Version-6 configuration slots migrate safely to version 7 with
the qualified 1 kHz, ±2000 dps, ±8 g, 92 Hz DLPF profile. Save twice only after validating the
candidate if full A/B version-7 redundancy is desired.

```text
version
config status
imu
timing clear
tasks
health
```

`imu` must identify `WHO_AM_I=0x71` as MPU-9250 or `0x70` as MPU-6500. The AK8963 verdict must be
explicit: `READY` with `WHO_AM_I=0x48`, or `NOT_PRESENT` with heading unavailable. Missing
magnetometer hardware does not fail six-axis acquisition and must never create a heading value.

After `timing clear`, leave the board undisturbed for at least 30 minutes and then capture:

```text
imu
timing
tasks
health
```

Pass requires 1 kHz acquisition, `irq_count == sample_count`, zero SPI errors/timeouts,
zero notification overruns, and zero unexplained deadline misses. Record period min/max, maximum
jitter, maximum execution time, maximum IRQ-to-read latency, and the FlightLoop stack margin.
Then load `/api/v1/imu` and the dashboard under SSE/HTTP traffic and confirm those timing counters
remain clean.

For sensor-frame sign sanity, rotate one axis at a time and inspect `imu`; do not define the body
rotation yet. At rest, acceleration magnitude should be near 9.81 m/s². Phase 11 performs the
formal level/nose-down/right-wing-down body-frame measurement.

To create the bounded Phase 12 replay fixture:

```text
imu capture start
imu capture status
imu capture dump
```

Wait for `COMPLETE` before dumping. The capture is ten seconds at 100 Hz, deterministically
downsampled from the 1 kHz samples; redirect the CSV serial output to a host file. Dumping happens
on Core 0 after capture and never prints from the flight loop.

Finally unplug the IMU mid-run. `imu`/health must move through bounded degraded/failed handling,
Core 0 services must continue, and there must be no watchdog reset storm. Reconnect and verify a
bounded no-reboot reinitialization. A GDB halt deliberately disturbs timing; after resuming, run
`timing clear` before collecting a new clean interval.
