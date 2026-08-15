# GASB ONE Phase Plan

This is the **single working checklist for every phase, defined ahead of time**. It is derived from
`GASB_ONE_Stepwise_Codegen_Plan.md` §8 (authority for phase order), `docs/TOOLCHAIN.txt` (authority
for engineering rules), and the Rev3 build guide (authority for hardware and bench stages). Where
those disagree, the resolution is recorded in `docs/ARCHITECTURE.md` §3 — never patched over here.

Roles of the other documents are listed in `docs/README.md`. In short: this file is the *plan*,
`docs/BRING_UP.md` is the *runbook* for the phase currently being executed, and
`docs/BRING_UP_LOG.md` is the *record* of what actually happened.

## Verification legend

| Tag | Meaning | Who runs it |
|---|---|---|
| **`[A]`** | **Automated.** Runs headless in the build/test pipeline with no hardware and no human judgement. Failing it fails the phase mechanically. | `cmake --build` / `ctest --preset native-test` |
| **`[S]`** | **Semi-automated.** A committed script or tool produces the result, but hardware must be attached and a human reads the verdict. | Owner runs the named tool |
| **`[M]`** | **Manual.** Physical observation — motion, direction, LED, voltage, feel. No script can assert it. | Owner, on the bench |

Every phase inherits this standing automated set, so it is not repeated per phase:

- `[A]` Debug and Release configure/build for `pico2_w` / `rp2350-arm-s`, zero project warnings (warnings are errors).
- `[A]` ELF/UF2/BIN/HEX/disassembly/MAP/size report generated in both build directories.
- `[A]` `ctest --preset native-test` passes under AddressSanitizer + UndefinedBehaviorSanitizer.
- `[A]` `no_arduino_dependencies` scan passes.
- `[A]` Firmware banner embeds the exact clean candidate commit and dependency metadata.

And this standing manual set:

- `[M]` Only the hardware named in "Hardware allowed" is connected. Nothing else.
- `[M]` Results, stack high-water values, anomalies, and the candidate commit recorded in `docs/BRING_UP_LOG.md`.

## Phase numbering crosswalk

Three documents number things differently. This table is the only place that reconciliation lives.

| This plan | `TOOLCHAIN.txt` phase | Rev3 guide bring-up stage |
|---:|---|---|
| 0 Architecture | 0 Requirements and architecture | — |
| 1 Toolchain and SMP skeleton | 1 Native Pico SDK toolchain | Stage 0 (board alone) |
| 2 Board health and maintenance | 2 Board health and maintenance mode | — |
| 3 HTTP maintenance server | 3 HTTP maintenance server | — |
| 4 CRSF RC input | 4 ExpressLRS / CRSF radio | Stage 3 (RC link) |
| 5 Parameter persistence | *(storage rules; no dedicated phase)* | — |
| 6 Battery monitor | 7 Battery monitor | — |
| 7 BMP388 barometer | 6 Barometer | Stage 7 |
| 8 GPS | 5 GPS | Stage 7 |
| 9 CRSF telemetry out | *(part of radio/telemetry rules)* | Stage 7 |
| 10 IMU + flight loop | 8 MPU-9250 low-level driver | Stage 1 |
| 11 Orientation and calibration | 9 IMU orientation and calibration | Stage 2 |
| 12 AHRS | 10 AHRS | Stage 2 |
| 13 Servo output and mixer | 11 Servo output and elevon mixer | Stage 4 |
| 14 Arming, MANUAL, failsafe | 12 Manual flight-control path | — |
| 15 SD black-box logging | 13 SD black-box logging | — |
| 16 Rate assist | 14 Rate assist | Stage 5 |
| 17 Attitude assist (FBWA) | 15 Attitude assist / FBWA | Stage 5 |
| 18 Motor bench test | 16 Motor bench test | Stage 6 |
| 19 Ground validation → first flight | 17 Ground validation + 18 First manual flight | Stages 7–8 and §12 |
| *post-19 backlog* | 19 First assisted flight, 20 Heading/altitude, 21 Autonomous framework | — |

`TOOLCHAIN.txt`'s ordering is **superseded** from phase 4 onward by the master plan §5.4; its
*content* for each named subject still applies.

---

## Phase 0 — Architecture confirmation — **APPROVED 2026-08-02**

Documentation only. Delivered the architecture, task table, 13 diagrams, parameter catalogue, risk
register, and traceability matrix. Approval recorded in `docs/BRING_UP_LOG.md`.

## Phase 1 — Toolchain and SMP skeleton — **PASSED 2026-08-02** (`4364805badf3`)

Pinned submodules, CMake presets, warning policy, build metadata, static dual-core heartbeat tasks,
USB CDC banner, UF2 + SWD flash paths, GDB halt/resume. Full result in `docs/BRING_UP_LOG.md`.

## Phase 2 — Board definition, CLI, state machine, health — **PASSED 2026-08-03** (`ca6ea5ab4b7f`)

**Goal:** establish a safe disarmed maintenance foundation before any receiver, sensor, actuator,
or network subsystem is connected.

**Hardware allowed:** Pico 2 W, native USB, optional Debug Probe, and an external GP6 LED through
a 330 Ω resistor. Nothing else; especially no actuator power, ESC, servo, motor, battery, or propeller.

**Steps**

1. Compile the approved pin map and PWM-slice invariants; initialize GP2/GP4/GP5/GP7 SIO-low with
   every PWM slice disabled before the scheduler starts.
2. Capture RP2350 reset cause, including power-on, brownout, debugger, external reset, and watchdog.
3. Implement the `BOOT → SELF_TEST → DISARMED → MAINTENANCE` state path; reject every arm request.
4. Add the GP6 status LED patterns: one pulse while disarmed, repeated triple pulse in maintenance,
   and a bounded five-second test flash.
5. Add Core 0/Core 1 heartbeat publication, health registry, stack/affinity task monitor, and a
   watchdog supervisor that only feeds a current dual-core heartbeat and pauses under a debugger.
6. Add a bounded USB CDC CLI and a fixed-capacity typed `SystemCommand` queue; protected mutations
   route through the queue, never directly from the CLI parser.
7. Add the volatile typed parameter subset and maintenance gate; write no flash before Phase 5.
8. Enforce `system.maintenance_timeout_s`: automatically exit to `DISARMED` on expiry and cancel a
   running LED test.

**Automated verification**

- [x] `[A]` Board-map duplicate/reserved-pin and PWM-slice relationship assertions compile.
- [x] `[A]` State-machine test accepts only Phase 2 safe transitions and rejects arming.
- [x] `[A]` RAM parameter range and maintenance-policy tests pass.
- [x] `[A]` Fixed command queue FIFO/overflow tests pass.
- [x] `[A]` Maintenance expiry test covers the exact boundary and wrapping millisecond timestamp.

**Owner bench checklist**

- [x] `[M]` `version`, `status`, `health`, and `tasks` report the candidate, `DISARMED`, valid
  Core 0/Core 1 affinity, and nonzero stack margins.
- [x] `[M]` GP6 shows the disarmed, maintenance, and five-second LED-test patterns.
- [x] `[M]` Protected watchdog configuration is rejected outside maintenance and accepted inside;
  RAM-only values return to defaults after reboot.
- [x] `[M]` A 30-second `system.maintenance_timeout_s` expires to `DISARMED` without input.
- [x] `[M]` Watchdog enable/disable works; the intentional watchdog test resets and next boot reports
  `WATCHDOG_TIMEOUT` / `DISARMED`.
- [x] `[M]` No actuator pin or rail is connected; GP2/GP4/GP5/GP7 stay low throughout.

**Exit gate:** all boxes ticked and the exact clean candidate commit, observed stack margins, reset
reason, LED observation, and anomalies appended to `docs/BRING_UP_LOG.md`.

---

## Phase 3 — HTTP maintenance server — **OWNER-WAIVED EXIT 2026-08-04 — NOT A FULL PASS**

**Goal:** a bounded, WPA2 AP-only maintenance web interface that can never become a
flight-control link.

**Hardware allowed:** Pico 2 W, native USB, optional Debug Probe, optional GP6 LED. Nothing else.

**Steps**

1. Add CYW43 init in its documented FreeRTOS Core 0 context; create `Cyw43Worker` and `LwipTcpipTask` per the architecture task table (priorities 13 and 12).
2. Configure lwIP `NO_SYS=0` with fixed pools; no dynamic growth paths.
3. Bring up AP mode: WPA2, static IP, DHCP server, SSID/password/channel as parameters; password write-only and redacted from `config list`, API, and logs.
4. Implement a bounded HTTP server: 1024-byte request buffer, 2048-byte response buffer, two-client limit, request timeout, method/path allowlist, 413/408/429 responses on limits.
5. Implement the bounded JSON writer (no allocation, truncation is an error not a silent cut).
6. Add `GET /api/v1/status`, `/api/v1/health`, `/api/v1/tasks` reading immutable snapshots only.
7. Add the Server-Sent Events stream, capped at 5 Hz, drop-on-slow-consumer, no back-pressure onto producers.
8. Embed the static dashboard (HTML/CSS/JS compiled into flash, zero CDN/external references) under `web/`.
9. Serve the read-only dashboard and diagnostics API without a second web-login prompt.
10. Tie the Wi-Fi lifecycle to system state: AP permitted only in `DISARMED`/`MAINTENANCE`, forced down before `ARMED`; expose `wifi on/off` CLI for bench testing.
11. Add Core 0 timing instrumentation so HTTP load's effect on the heartbeat is measurable and printed.
12. Write `docs/HTTP_API.md` (endpoint, method, auth, request/response schema, error codes).

**Automated verification**

- [x] `[A]` JSON writer unit tests: escaping, numeric formatting, buffer-exhaustion is reported as an error.
- [x] `[A]` HTTP request-parser unit tests against a static corpus: oversize request line, oversize header block, missing terminator, unsupported method, and path traversal attempt.
- [x] `[A]` Route table test: all current endpoints are read-only; future mutations remain armed-rejecting.
- [x] `[A]` State-policy test: `ARMED` transition requests Wi-Fi shutdown before the transition completes.

**Owner bench checklist**

- [x] `[M]` Phone/laptop connects to the AP with WPA2 and receives a DHCP lease.
- [x] `[M]` Dashboard loads and live-updates with the device offline from the internet.
- [x] `[M]` Dashboard and `/api/v1/*` load without a web username or password.
- [x] `[S]` Two simultaneous clients work; a third is refused cleanly without crashing or leaking.
- [x] `[M]` `/api/v1/status`, `/health`, `/tasks` match the CLI `status`, `health`, `tasks` output for the same instant.
- [ ] `[M]` SSE stream updates continuously and survives a client disconnect/reconnect. **Owner-waived.**
- [x] `[M]` Under sustained HTTP + SSE load, the printed Core 0 heartbeat timing shows no degradation beyond the recorded budget. Owner reported a passing five-minute run; numeric results were not supplied.
- [x] `[M]` `wifi off` and a simulated arm both bring the AP down cleanly; the AP cannot be re-enabled while armed.
- [ ] `[M]` Wi-Fi password never appears in `config list`, API output, or the serial log. **Owner-waived.**
- [ ] `[M]` GP2/GP4/GP5/GP7 still measure low throughout. **Owner-waived.**

**Exit gate disposition:** the owner explicitly waived the remaining unchecked evidence on
2026-08-04 and directed work to proceed to Phase 4. This is recorded as an owner-waived exit, not a
Phase 3 pass. `docs/HTTP_API.md` is committed with the implementation.

---

## Phase 4 — CRSF RC input *(first external subsystem)* — **OWNER-WAIVED EXIT — NOT A FULL PHASE PASS**

**Goal:** validated 16-channel RC snapshots and link statistics, reported only — nothing acts on them yet.

**Hardware allowed:** previous set **plus the RP3 receiver**. No servos, no ESC, no motor, no battery, no propeller.

**Steps**

1. Configure UART0 on GP0/GP1 at **420 000 baud, 8N1, not inverted, full duplex**. No inverter, no half-duplex.
2. Fill a 1024-byte SPSC ring from the UART IRQ (or DMA); drop-newest with an overflow counter; notify `RcInputTask`.
3. Implement the CRSF framer: `[dest][len][type][payload][crc8]`, `len` counts type+payload+crc, 64-byte max, frames addressed `0xC8`.
4. Implement CRC-8 poly **0xD5** (DVB-S2), init 0x00, over type+payload. Reject and count mismatches.
5. Parse `0x16 RC_CHANNELS_PACKED`: 16 × 11-bit little-endian bit-unpack, ticks 172–1811, centre 992.
6. Convert to microseconds Betaflight-compatibly: `us = 1500 + (ticks − 992) * 5 / 8`. Expose ticks, µs, and normalised floats.
7. Parse `0x14 LINK_STATISTICS`: uplink RSSI ant1/ant2, LQ %, SNR, active antenna, RF mode, TX power, and the downlink equivalents.
8. Add resync-on-bad-length/CRC with counters for frames OK, CRC errors, length errors, resyncs, ring overflows.
9. Publish only complete validated 16-channel snapshots, atomically, timestamped and sequence-numbered. Never publish a partial frame.
10. Implement the configurable channel map, default **AETR**: `rc.map.roll=1, pitch=2, throttle=3, yaw=4, arm=5, mode=6`.
11. Add per-channel min/centre/max calibration, deadband (default 0), reversal, optional FC-side expo (off by default).
12. Reject frames with any channel outside the 800–2200 µs equivalent range; count rejections.
13. Track frame age; raise the link-loss flag at `rc.timeout_ms` (default 300).
14. Decode arm (ch5) and mode (ch6) as **reported values only** — no consumer, no side effect.
15. Add CLI `rc`: live channels in µs and normalised, LQ, RSSI, frame age, all counters.
16. Add `GET /api/v1/rc`, a dashboard radio card, and the SSE fields.
17. Add `tools/send_test_crsf.py` and a recorded/synthetic frame corpus under `tests/data/`.

**Automated verification**

- [x] `[A]` CRC-8 0xD5 vector tests.
- [x] `[A]` Bit-unpack tests at boundaries: 172, 992, 1811, all-min, all-max, alternating patterns.
- [x] `[A]` µs conversion tests: 172→987, 992→1500, 1811→2012.
- [x] `[A]` Framer corpus tests: good frames, bad CRC, truncated frame, bad length byte, garbage burst then valid frames (resync), back-to-back frames in one ring fill, frame split across two ring fills.
- [x] `[A]` No partial snapshot is ever published — asserted over the whole corpus.
- [x] `[A]` Channel-map, calibration, deadband, reversal, and range-rejection unit tests.
- [x] `[A]` Frame-age/link-loss timing test with an injected clock.
- [x] `[A]` Ring overflow test: producer outruns consumer, counter increments, no corruption.

**Owner bench checklist**

- [x] `[M]` Every mapped control responds to its control on the handset.
- [x] `[M]` **Map check** — throttle moves ch3, roll ch1, pitch ch2, yaw ch4. If not, fix the EdgeTX model to AETR or set `rc.map.*` and record which was done.
- [ ] `[M]` Roll and pitch arrive **unmixed**: one stick moves exactly one channel. No transmitter-side elevon mix. **Owner-waived.**
- [x] `[M]` Arm switch toggles ch5 cleanly with no intermediate garbage.
- [x] `[M]` Sticks at rest read ≈1500 µs; throttle low reads ≈1000 µs.
- [ ] `[M]` LQ and RSSI are plausible at 1 m and degrade sensibly as you walk away. **Distance/degradation portion owner-waived.**
- [x] `[M]` Power off the transmitter: frame age grows, link-loss flag sets within `rc.timeout_ms`, error counters do **not** run away.
- [x] `[M]` Power the transmitter back on: link recovers, no stuck flag, no counter corruption.
- [ ] `[S]` `tools/send_test_crsf.py` CRC-corrupt injection is rejected and counted on real hardware. **Owner-waived.**
- [ ] `[M]` `/api/v1/rc` and the dashboard card agree with CLI `rc`. **Owner-waived.**
- [ ] `[M]` Ten-minute continuous run on the final rebuilt image: zero ring overflows, resync count stable. **Owner-waived.**

**Exit gate:** all boxes, plus the live channel map recorded verbatim in `docs/BRING_UP_LOG.md`.

**Exit gate disposition:** on 2026-08-05 the owner explicitly waived every remaining Phase 4 check
and authorized progression. This is an owner-waived exit, not a full Phase 4 pass.

---

## Phase 5 — Parameter persistence (flash)

**Goal:** parameters survive power cycles, corruption is detected, and corruption blocks arming.

**Hardware allowed:** same as Phase 4.

**Steps**

1. Define the flash layout with a reserved future-OTA region; assert it against the linker script.
2. Implement the dual-slot record: magic, format version, length, revision counter, CRC over payload.
3. Implement newest-valid-wins selection; fall back to safe defaults with an explicit fault when neither slot validates.
4. Set `safety.acknowledge_default_config` behaviour: after dual corruption, arming is blocked until acknowledged.
5. Store canonical binary values keyed by 16-bit parameter ID — never names, never native struct layout.
6. Centralise the flash write in `ConfigurationTask`; use the SDK-safe SMP procedure with the other core parked; writes permitted **only while disarmed**.
7. Add `config save`, and make `config set` state which values are pending-save.
8. Add test-only hooks to corrupt slot A, slot B, or both.
9. Document the layout and the migration policy in `docs/PARAMETERS.md`.

**Automated verification**

- [x] `[A]` Record encode/decode round-trip for every parameter type.
- [x] `[A]` CRC/magic/version/length rejection tests, one field corrupted at a time.
- [x] `[A]` Newest-valid-wins selection across the revision-counter wrap.
- [x] `[A]` Unknown-ID and older-format-version migration tests.
- [x] `[A]` Flash-region layout assertion.

**Owner bench checklist**

- [x] `[M]` `config set` → `config save` → power cycle → value persists.
- [x] `[M]` `config save` is rejected while armed (simulated arm).
- [x] `[S]` Corrupt slot A via the test hook → slot B recovers, fault is reported, value is correct.
- [x] `[S]` Corrupt slot B → slot A recovers, fault reported.
- [x] `[S]` Corrupt both → safe defaults load, fault reported, **arming blocked** until acknowledged.
- [ ] `[M]` Interrupt power during a save (pull USB mid-write) → next boot loads the older valid slot, never a half-written one. Repeat 5×. **Owner-waived.**
- [x] `[M]` `config list` shows correct `persistence=` state for every entry.

**Exit gate:** all boxes; the power-interrupt test repeated at least five times without a bad boot.

**Exit gate disposition:** on 2026-08-07 the owner explicitly waived the five physical
power-interruption repetitions and directed work to continue to Phase 6. Manual attempts completed
the flash write before power removal, so this item is waived rather than passed. This is an
owner-waived exit, not a full Phase 5 pass.

---

## Phase 6 — Battery monitor

**Goal:** trustworthy pack voltage, calibrated against a multimeter.

**Hardware allowed:** previous set **plus the battery through the divider** (R1 10 kΩ, R2 2.2 kΩ, C8 100 nF, GP28/ADC2). Motor and propeller absent.

**Steps**

1. Implement `BatteryTask` at 25 Hz: ADC2 oversampling, filtering, `IBatteryMonitor` behind the interface.
2. Apply the calibrated `battery.scale` (default from the 2.2/12.2 = 0.18033 nominal ratio) and `battery.cell_count`.
3. Add per-cell estimate, warning and critical thresholds with hysteresis.
4. Add implausible-reading detection: open divider (≈0 V), above-full-scale, and stuck-value detection.
5. Add CLI `cal battery <measured_v>` writing `battery.scale`; persists via Phase 5.
6. Add CLI `battery`, `GET /api/v1/battery`, dashboard card, health integration.

**Automated verification**

- [x] `[A]` Scale/offset maths, per-cell division, and threshold hysteresis unit tests.
- [x] `[A]` Calibration solver test: given a raw count and a claimed measured voltage, the produced scale reproduces it.
- [x] `[A]` Implausibility classifier tests: 0 V, over-range, stuck, noisy-but-valid.
- [x] `[A]` Filter step/settling test.

**Owner bench checklist**

- [ ] `[M]` Before calibration, reading is in the right ballpark (proves wiring and divider).
- [ ] `[M]` Run `cal battery <multimeter reading>`; afterwards firmware matches the meter within **±0.1 V**.
- [ ] `[M]` Re-check at a second, different pack voltage — still within ±0.1 V (proves scale, not offset fudge).
- [ ] `[M]` Calibration survives power cycle.
- [ ] `[M]` Warning and critical thresholds fire at the configured voltages and clear with hysteresis.
- [ ] `[M]` Disconnect the divider tap → implausible-reading fault, health `FAILED`, nothing else degrades.
- [ ] `[M]` CLI `battery`, `/api/v1/battery`, and the dashboard card agree.

**Exit gate:** ±0.1 V agreement demonstrated at two pack voltages and recorded.

**Current disposition:** on 2026-08-08 the owner deferred the remaining Phase 6 hardware checks
while the battery-divider circuit is being built and directed work to continue with GPS. Phase 6
remains open; none of the unchecked owner items is waived or passed.

---

## Phase 7 — BMP388 barometer

**Hardware allowed:** previous set **plus the BMP388** on I2C0 (GP20/GP21).

**Steps**

1. Implement `BarometerTask` at 50 Hz with a bounded 5 ms I2C timeout.
2. Chip-ID check; refuse to publish data from an unrecognised device.
3. Read the factory calibration and implement the Bosch compensation algorithm exactly.
4. Configure oversampling, ODR, and the IIR filter as parameters.
5. Publish pressure (Pa) and temperature; derive relative altitude with an explicit zeroing command.
6. Add plausibility gates (pressure range, temperature range, jump-rate limit).
7. Implement disconnect/timeout detection with I2C bus recovery and error counters; never lock the bus.
8. Add CLI `baro`, `GET /api/v1/barometer`, dashboard card, health integration.

**Automated verification**

- [x] `[A]` Bosch datasheet compensation equations tested against controlled coefficients/raw values; calibration-byte parsing is exercised through the fake bus.
- [x] `[A]` Pressure→relative-altitude conversion and zeroing tests.
- [x] `[A]` Plausibility gate tests including the jump-rate limiter.
- [x] `[A]` Fault state machine test: timeout → recovery attempt → `DEGRADED` → `FAILED`, with fake bus.

**Owner bench checklist**

- [x] `[M]` Reported pressure matches the local station pressure for your altitude (sanity, not precision).
- [x] `[M]` Stationary noise ≈ a few Pa RMS (guide expects ~3 Pa). Record the measured value.
- [x] `[M]` Raise the board ~1 m → relative altitude moves the right direction by roughly the right amount.
- [x] `[M]` Zeroing command sets relative altitude to 0.
- [x] `[M]` Unplug the sensor mid-run → health goes `DEGRADED`/`FAILED`, **no I2C lockup**, CLI/HTTP/heartbeats unaffected.
- [x] `[M]` Re-plug → recovers without a reboot.
- [x] `[M]` Confirm the I2C address actually used and whether the breakout carries pull-ups; record both.

**Exit gate:** measured noise figure and the address/pull-up finding recorded.

**Current disposition:** **PHASE 7 PASSED on 2026-08-09.** The BMP388 driver, task, bounded I2C
recovery, compensation, parameters/persistence, CLI/API/dashboard, health integration, and all four
automated groups are complete. Native ASan/UBSan tests pass 54/54 and Debug/Release RP2350 builds
pass with warnings as errors. Owner hardware checks passed pressure sanity, 1.18–1.19 Pa RMS
stationary noise, zeroing, altitude direction/magnitude, live unplug isolation, no-reboot recovery,
and CLI/API/dashboard agreement. The actual address is `0x77`, and the breakout has onboard I2C
pull-ups. Phase 8 remains passed; Phase 9 is next.

---

## Phase 8 — GPS

**Hardware allowed:** previous set **plus the NEO-6M** on UART1 (GP8/GP9), 9600 baud.

**Steps**

1. Fill a 512-byte SPSC ring from the UART1 IRQ; resynchronise on `$`.
2. Implement a bounded NMEA line assembler (96-byte line per the task table; overflow drops the line and counts).
3. Verify the XOR checksum between `$` and `*` on every sentence, always.
4. Parse **RMC** (fix status, lat/lon, ground speed, course, time) and **GGA** (fix quality, satellites, HDOP, altitude); skip GSA/GSV/VTG cleanly.
5. No `sscanf`, no unbounded string operations, no allocation in the parse path.
6. Publish the fix snapshot behind `IGps` with timestamp, sequence, validity, and stale detection.
7. Keep the parser boundary clean enough that a UBX parser can be added later without touching consumers.
8. Add CLI `gps`, `GET /api/v1/gps`, dashboard card, health integration.

**Automated verification**

- [x] `[A]` Checksum verification tests, including deliberately wrong checksums.
- [x] `[A]` RMC/GGA field-extraction tests, including empty fields, no-fix sentences, southern/western hemispheres, and altitude sign.
- [x] `[A]` Line-overflow, split-across-reads, and mid-sentence-garbage resync tests.
- [x] `[A]` Fuzz/property test over mutated NMEA: parser never reads out of bounds, never blocks, never publishes an invalid fix.
- [x] `[A]` Stale-detection test with an injected clock.

**Owner bench checklist**

- [x] `[M]` Indoors: parser runs, sentence counters advance, no-fix state is clean and honest.
- [x] `[M]` Outdoors: valid fix acquired (a cold start may take several minutes — normal), coordinates match your actual location, satellite count and HDOP plausible.
- [x] `[M]` Walk ~50 m → position and ground speed track sensibly.
- [x] `[M]` Unplug the GPS → stale/no-fix reported; nothing else degrades; re-plug recovers.
- [x] `[M]` Run with the receiver absent entirely from boot → clean `NOT_PRESENT`, no boot delay.
- [x] `[M]` CLI `gps`, `/api/v1/gps`, and the dashboard agree.

**Exit gate:** an outdoor fix logged with coordinates, satellite count, and time-to-first-fix.

**Current disposition:** **PHASE 8 PASSED on 2026-08-09.** Native ASan/UBSan tests and Debug/Release
RP2350 builds pass. The owner passed live no-fix, outdoor-fix, movement, unplug/recovery,
absent-at-boot, and CLI/API/dashboard agreement checks. After removing GPS power, the owner
reported a short reacquisition; captured message/fix counters bound the estimated warm-start
time-to-first-fix to approximately 8–20 seconds. Exact coordinates are intentionally excluded from
the repository for privacy, but the owner confirmed that they matched the actual location.

---

## Phase 9 — CRSF telemetry output

**Goal:** the standard RC telemetry path working end-to-end into EdgeTX.

**Hardware allowed:** same as Phase 8.

**Steps**

1. Add a scheduled, rate-limited telemetry transmitter interleaved with parsing on the full-duplex UART0; parsing never starves.
2. Implement `0x08 BATTERY_SENSOR`: voltage (dV, big-endian), current (dA), used capacity (mAh), remaining %.
3. Implement `0x02 GPS`: lat/lon (deg × 1e7), ground speed (km/h × 10), heading (deg × 100), altitude (m + 1000 offset), satellite count.
4. Implement `0x21 FLIGHT_MODE` as a null-terminated string from the mode state machine.
5. Reserve `0x1E ATTITUDE` (pitch/roll/yaw, int16, rad × 10 000) as a placeholder until Phase 12.
6. Keep the encoding behind an interface so MAVLink can be added later without touching producers.
7. Add per-sensor transmit rate parameters and TX error counters.

**Automated verification**

- [x] `[A]` Frame encoder byte-exact tests for each sensor ID, including endianness and the altitude +1000 offset.
- [x] `[A]` Round-trip test: encode → decode with the Phase 4 parser → original values.
- [x] `[A]` Scheduler test: telemetry never exceeds its byte budget and never blocks the RX path.

**Owner bench checklist**

- [x] `[M]` EdgeTX discovers the sensors ("Discover new sensors" finds battery, GPS, flight mode).
- [ ] `[M]` Handset pack voltage matches CLI `battery` within **0.1 V**. **Owner-waived explicit side-by-side value record.**
- [ ] `[M]` GPS coordinates appear on the handset once fixed and match `/api/v1/gps`. **Owner-waived explicit side-by-side value record.**
- [x] `[M]` Flight-mode string on the handset tracks the actual mode.
- [ ] `[M]` A handset low-voltage alarm configured against the received sensor actually fires. **Owner-waived.**
- [x] `[M]` With telemetry running, Phase 4 RX counters stay clean — no added CRC errors or resyncs.

**Exit gate:** a photo/record of the handset telemetry screen alongside the CLI values.

**Exit gate disposition:** on 2026-08-14 the owner confirmed EdgeTX discovery of GPS and battery,
confirmed the `DISARMED` flight-mode string, and ran telemetry continuously for approximately
8.5 minutes. During that interval RC accepted 83,389 frames while CRC errors, length errors,
resynchronizations, range rejections, and RX-ring overflows did not increase; telemetry queued and
transmitted the same 38,306 bytes with every transport/error counter at zero. The owner then
directed progression without supplying explicit side-by-side handset/API value records or the
low-voltage alarm test. Those three items are waived, not passed. Phase status:
**OWNER-WAIVED EXIT — NOT A FULL PHASE PASS.**

---

## Phase 10 — MPU-9250 driver + flight-loop skeleton

**Goal:** a real 1 kHz DRDY-driven flight loop on Core 1. Highest-risk driver in the project.

**Hardware allowed:** previous set **plus the MPU-9250** on SPI0 (GP16–GP19, CS GP17, DRDY GP22). Keep SPI leads under 10 cm.

**Steps**

1. Implement the SPI0 driver: WHO_AM_I check, reset sequence, verified startup, gyro/accel full-scale, DLPF, and ODR configuration.
2. Implement the burst read of accel+gyro+temp in one transaction.
3. Wire the GP22 data-ready ISR to a direct task notification (coalescing count 1) into `FlightLoopTask` on Core 1 at priority 15.
4. Build the flight-loop skeleton: acquire → validate sequence/age/dt → (estimation stub) → publish. No allocation, no blocking, no printf, no flash, no network.
5. Timestamp, sequence-number, and validity-flag every sample.
6. Detect the AK8963 through I2C-master pass-through at sub-address 0x0C, `WHO_AM_I == 0x48`. Present → sample at 100 Hz. **Absent → report "MPU-6500 (no magnetometer)", mark heading unavailable, block magnetometer-dependent modes, continue everything else. Never fabricate heading.**
7. Add error counters, SPI bus timeout, and a bounded reinit policy.
8. Add timing instrumentation: period, WCET, jitter, deadline misses, IRQ-to-read latency, IRQ count vs sample count. Publish to Core 0 at 25 Hz.
9. Add CLI `imu`, CLI `timing`, `GET /api/v1/imu`, dashboard card.
10. Record raw IMU CSV capture support for the Phase 12 replay tests.

**Automated verification**

- [x] `[A]` Register-sequence tests against a fake SPI bus: init order, configuration values written, WHO_AM_I mismatch refuses to start.
- [x] `[A]` Burst-frame decode tests: sign, scaling to rad/s and m/s², temperature.
- [x] `[A]` AK8963 present/absent branch tests, including a pass-through read that returns the wrong ID.
- [x] `[A]` Sample validation tests: dt out of range, sequence gap, stale sample.
- [x] `[A]` Timing-statistics accumulator tests (WCET, jitter, deadline miss counting).

**Owner bench checklist**

- [ ] `[M]` **≥30-minute continuous bench run** at 1 kHz: zero SPI errors, IRQ count equals sample count exactly, zero deadline misses. Record the timing stats.
- [ ] `[M]` Axis sanity: rotate the board about each axis; gyro signs match NED (X forward, Y right, Z down).
- [ ] `[M]` Accel at rest reads ≈1 g on the expected axis, ≈0 on the others.
- [ ] `[M]` Magnetometer verdict is printed explicitly either way and recorded.
- [ ] `[M]` `/api/v1/imu` under HTTP + SSE load causes **no** change in loop timing stats.
- [ ] `[M]` Unplug the IMU mid-run → bounded reinit attempts, honest `FAILED` health, no watchdog reset storm, Core 0 unaffected.
- [ ] `[M]` GDB halt then resume → timing counters show the expected disturbance; clearing counters restores clean stats (this is expected behaviour, not a bug).

**Exit gate:** the 30-minute run and the magnetometer verdict recorded. Do not proceed with any deadline miss unexplained.

**Current disposition (2026-08-14): AUTOMATED IMPLEMENTATION CANDIDATE — OWNER MPU-9250 BENCH
CHECKLIST PENDING.** The native ASan/UBSan suite passes 67/67 and the RP2350 Debug/Release builds
pass with warnings as errors. No Phase 10 hardware result is claimed yet.

---

## Phase 11 — IMU orientation and calibration

**Hardware allowed:** same as Phase 10.

**Steps**

1. Add the board-to-airframe rotation as a parameter, set **by measurement** using the guide stage 2 procedure. Never guess it.
2. Add CLI `imu raw` for the three-position orientation check.
3. Implement commanded gyro-bias calibration in `CalibrationTask` with stationary detection (variance + gravity-magnitude checks) and a quality metric.
4. Implement conditional startup calibration: if motion is detected, **keep the last saved calibration and report the skip**. Never overwrite good data with bad.
5. Implement accelerometer offset/scale capture.
6. Persist calibration as a versioned record with CRC, firmware version, and sensor identity — not as ordinary parameters.
7. Reject calibrations that fail the quality gate, with an explicit reason. Never apply silently.

**Automated verification**

- [ ] `[A]` Rotation-matrix application tests for every supported orientation.
- [ ] `[A]` Stationary-detector tests: still, vibrating, slow tilt, hard knock.
- [ ] `[A]` Bias estimator tests on synthetic data with known injected bias.
- [ ] `[A]` Quality-gate rejection tests.
- [ ] `[A]` Calibration record CRC/version/sensor-identity validation tests.

**Owner bench checklist**

- [ ] `[M]` Held **level**: `az ≈ +1 g`. Exact, not a near miss.
- [ ] `[M]` **Nose down**: `ax ≈ +1 g`. Exact.
- [ ] `[M]` **Right wing down**: `ay ≈ +1 g`. Exact.
- [ ] `[M]` Commanded gyro calibration completes; post-calibration stationary rates are near zero on all axes.
- [ ] `[M]` Calibration survives a power cycle.
- [ ] `[M]` Move the airframe deliberately during startup calibration → skip is reported and the previous calibration is retained.
- [ ] `[M]` Feed a deliberately bad calibration (move throughout) → rejected with a reason, old data intact.

**Exit gate:** all three orientation checks pass exactly. The guide is emphatic about this; a near miss is a fail.

---

## Phase 12 — AHRS (Mahony)

**Hardware allowed:** same as Phase 10.

**Steps**

1. Implement (or port with recorded provenance and license) the quaternion Mahony filter: gyro integration plus accelerometer tilt correction.
2. Gate the optional magnetometer correction on magnetometer health; with no AK8963, yaw is dead-reckoned and labelled as such.
3. Validate `dt` every iteration; reject out-of-range steps.
4. Reject accelerometer correction when acceleration magnitude departs from 1 g beyond a threshold.
5. Normalise the quaternion every iteration; detect NaN/Inf → set attitude-invalid and report, never propagate.
6. Implement the initialisation state (converging → valid) with an explicit gate.
7. Fit it inside the 1 kHz budget; re-measure WCET.
8. Publish attitude to CRSF `0x1E ATTITUDE`, `GET /api/v1/attitude`, and a dashboard horizon readout.

**Automated verification**

- [ ] `[A]` Replay tests over recorded IMU CSV: stationary drift bounded, tilt sequence tracks truth.
- [ ] `[A]` Quaternion normalisation and NaN/Inf injection tests → attitude-invalid flag, no propagation.
- [ ] `[A]` `dt` validation tests: zero, negative, huge, jittered.
- [ ] `[A]` Accel-magnitude rejection test under simulated linear acceleration.
- [ ] `[A]` Magnetometer-absent path produces no heading claim.

**Owner bench checklist**

- [ ] `[M]` Roll and pitch track physical tilt correctly in sign and magnitude.
- [ ] `[M]` Return to level → attitude returns to zero without residual offset.
- [ ] `[M]` Stationary drift measured over 10 minutes and recorded.
- [ ] `[M]` Yaw behaviour matches the magnetometer verdict (corrected if present, drifting-and-labelled if absent).
- [ ] `[M]` Loop timing still inside budget with AHRS running — re-record WCET.
- [ ] `[M]` **≥1-hour run** with no numerical faults, no attitude-invalid events.

**Exit gate:** the 1-hour run and the measured drift figure recorded.

---

## Phase 13 — Servo output and elevon mixer

**Hardware allowed:** previous set **plus both elevon servos and Buck #1**. **Motor phase wires disconnected. No propeller in the building.**

**Steps**

1. Implement the `IActuatorOutput` PWM backend on GP4/GP5 at 50 Hz, 1000–2000 µs conservative limits, 1500 µs centre.
2. Boot-safe neutral: outputs defined before the scheduler starts and gated until explicitly enabled.
3. Atomic frame commit — both servos update from one consistent frame, never mid-update.
4. Add per-servo reversal and slew limiting as parameters.
5. Implement the elevon mixer as pure hardware-independent code: `left = Lsign·(Gp·pitch − Gr·roll)`, `right = Rsign·(Gp·pitch + Gr·roll)`, default gains 0.5.
6. Implement **common normalisation on saturation**: if `max(|left|,|right|) > 1.0`, divide *both* by that magnitude. Never clip the sides independently.
7. Add the maintenance-mode servo test over CLI and HTTP: disarmed-only, explicit enable, conservative range, timeout, immediate stop path.
8. Wire MANUAL passthrough RC → mixer → servos behind a bench-test enable.
9. Implement the failsafe output state (neutral) on RC loss.

**Automated verification**

- [ ] `[A]` Mixer battery: neutral, full pitch up/down, full roll left/right, all four combined corners, saturation normalisation preserves the pitch:roll ratio, every sign combination, NaN/Inf input rejected.
- [ ] `[A]` µs mapping and limit clamping tests.
- [ ] `[A]` Slew limiter tests.
- [ ] `[A]` Gating tests: output refused when not enabled, when armed, and outside maintenance for the test command.
- [ ] `[A]` Failsafe output test: RC-loss input state produces neutral.

**Owner bench checklist**

- [ ] `[M]` At boot and before enable, servos do **not** twitch; scope confirms no pulses until enabled.
- [ ] `[M]` **Pitch up → both elevons up.** (Guide stage 4.)
- [ ] `[M]` **Roll right → right elevon up, left elevon down.** Roll left → the reverse.
- [ ] `[M]` Throws are equal left and right.
- [ ] `[M]` Surfaces sit flush at 1500 µs (mechanical trim first, then parameters).
- [ ] `[M]` Any wrong sign fixed by parameter, **one at a time**, re-verifying after each.
- [ ] `[M]` Combined full pitch + full roll → normalised, both surfaces still proportional, neither slams to a hard stop.
- [ ] `[M]` Transmitter off → outputs go to failsafe neutral within `rc.timeout_ms`.
- [ ] `[M]` HTTP servo test refuses to run outside `MAINTENANCE`, refuses while armed, times out on its own, and stops immediately on command.
- [ ] `[M]` Servo rail current and buck temperature sane during full-deflection sweeps.

**Exit gate:** every direction check passes with the recorded final sign parameters.

---

## Phase 14 — Arming, MANUAL mode, failsafe framework

**Hardware allowed:** same as Phase 13. Motor still disconnected, propeller still absent.

**Steps**

1. Implement `ArmingManager` with the full precondition list: RC fresh, throttle low, arm-switch low→high transition (never armed by a switch already high at boot), IMU healthy, AHRS valid, loop timing OK, battery OK, configuration valid. GPS and barometer are **not** required for MANUAL.
2. Every rejection returns an explicit machine-readable reason, surfaced identically on CLI and HTTP.
3. Implement `ModeManager` with MANUAL only for now; decode ch6 with guarded transitions.
4. Implement `FailsafeManager` with the conservative policy table from `TOOLCHAIN.txt`. RC loss → the defined safe response. **Never an untested RTL.**
5. Implement the `ControlArbiter` skeleton reporting the authority source per axis.
6. Force Wi-Fi down on arm; make re-enable impossible while armed.
7. Guarantee that disarm is instant and unconditional from every state.
8. Log every state transition as an event with cause.

**Automated verification**

- [ ] `[A]` Arming matrix test: each precondition violated individually produces exactly the right rejection reason.
- [ ] `[A]` Arm-switch edge test: switch already high at boot cannot arm.
- [ ] `[A]` Disarm-from-every-state test.
- [ ] `[A]` Failsafe policy table test driven by the fault matrix.
- [ ] `[A]` Independent Core 1 staleness re-check test: a frozen Core 0 parser still triggers failsafe.
- [ ] `[A]` Mode-transition guard tests including entry refused on invalid attitude.
- [ ] `[A]` Wi-Fi-off-before-armed ordering test.

**Owner bench checklist**

- [ ] `[M]` A valid sequence arms and the LED/CLI/HTTP all show `ARMED`.
- [ ] `[M]` Each precondition violated in turn is rejected with the correct reason shown on both CLI and HTTP.
- [ ] `[M]` Arm switch already up at power-on → refuses to arm until cycled.
- [ ] `[M]` Armed, then transmitter off → failsafe entry, safe outputs, event logged, within `rc.timeout_ms`.
- [ ] `[M]` Disarm is instant from `ARMED` and from `FAILSAFE`.
- [ ] `[M]` Wi-Fi drops before `ARMED` is reached and cannot be re-enabled while armed.
- [ ] `[M]` Mode and per-axis authority are visible on CLI, HTTP, and handset telemetry simultaneously and agree.
- [ ] `[M]` Config/calibration/flash/servo-test commands are all rejected while armed.

**Exit gate:** the full rejection matrix demonstrated on hardware and logged.

---

## Phase 15 — SD black-box logging *(optional hardware — skippable)*

Skipping this phase does not block Phases 16–19. If skipped, record the decision in the log.

**Hardware allowed:** previous set plus the SD card module on SPI1 (GP12–GP15).

**Steps**

1. Add pinned FatFs as a submodule with its license and manifest entry.
2. Make `LoggerTask` the **sole** filesystem owner. No other task touches SD.
3. Define the fixed binary record format: magic, format version, record type, length, timestamp, CRC.
4. Feed it from a 64 KiB byte ring; producers copy a whole record or drop it and count. Producers never block.
5. One log file per session with a header containing the full configuration and build metadata.
6. Handle card absence, removal mid-flight, and full card without affecting anything else.
7. Write `tools/decode_log.py` with CSV export; document the format in `docs/LOG_FORMAT.md`.
8. Add log list/download over HTTP, disarmed only.

**Automated verification**

- [ ] `[A]` Record encode/decode round-trip for every record type.
- [ ] `[A]` Ring drop-and-count behaviour under producer overrun; no partial records ever written.
- [ ] `[A]` CRC and truncated-file handling in the decoder.
- [ ] `[A]` `tools/decode_log.py` round-trips a golden log fixture in CI.

**Owner bench checklist**

- [ ] `[M]` Logging enabled adds **zero** Core 1 deadline misses — compare timing stats with logging on and off.
- [ ] `[M]` Remove the card mid-run → detected, counted, tolerated; flight domain unaffected.
- [ ] `[M]` Pull power mid-write → next boot is clean, the partial file is handled, the decoder reports the truncation honestly.
- [ ] `[M]` Decoder produces CSV whose values match what the CLI showed at the same moment.
- [ ] `[M]` HTTP log download works disarmed and is refused while armed.

**Exit gate:** timing-neutrality demonstrated with numbers, not assertion.

---

## Phase 16 — Rate assist

**Hardware allowed:** same as Phase 13/14. Motor disconnected, propeller absent.

**Steps**

1. Implement per-axis rate PID for roll and pitch with parameterised gains.
2. Implement anti-windup with saturation feedback from the limiter/mixer, not naive clamping.
3. Implement bumpless MANUAL ↔ RATE transfer: initialise the integrator from the current output.
4. Run rate control at 500–1000 Hz inside the flight loop; re-measure the budget.
5. Log setpoint, measurement, output, and P/I/D contributions for every axis.
6. Start with conservative default gains.

**Automated verification**

- [ ] `[A]` PID step/ramp response tests against reference values.
- [ ] `[A]` Anti-windup test: sustained saturation does not accumulate integrator; recovery has no overshoot burst.
- [ ] `[A]` Bumpless transfer test: output is continuous across the mode switch.
- [ ] `[A]` Gain-bounds and NaN-input rejection tests.

**Owner bench checklist**

- [ ] `[M]` Hand-rotate the airframe about roll → surfaces move to **oppose** the rotation. Correct direction on both axes.
- [ ] `[M]` Same for pitch.
- [ ] `[M]` At default gains, no oscillation when held or gently disturbed.
- [ ] `[M]` Switch MANUAL → RATE → MANUAL repeatedly: no surface jump at either transition.
- [ ] `[M]` Sticks still command normally in RATE.
- [ ] `[M]` Loop timing still in budget with rate control running.

**Exit gate:** correct opposing direction on both axes, demonstrated and recorded.

---

## Phase 17 — Attitude assist (FBWA)

**Hardware allowed:** same as Phase 16.

**Steps**

1. Implement the outer attitude loop: bank/pitch **angle** setpoints from sticks, with configurable max bank and max pitch.
2. Cascade it onto the Phase 16 rate loop, running at 200 Hz initially.
3. Guard mode entry: refuse ATTITUDE_ASSIST unless attitude is valid; exit to RATE on attitude degradation.
4. Define and implement pilot override semantics explicitly.
5. Manage integrators across entry, exit, and saturation.

**Automated verification**

- [ ] `[A]` Cascade unit tests: angle error → rate setpoint → surface command, sign-correct on both axes.
- [ ] `[A]` Max bank/pitch clamping tests.
- [ ] `[A]` Mode-entry refusal test with invalid attitude; automatic downgrade test on attitude loss.
- [ ] `[A]` Integrator management across transitions.

**Owner bench checklist** *(the guide's critical 90-second check)*

- [ ] `[M]` **Nose down → both elevons UP.**
- [ ] `[M]` **Bank right → right elevon DOWN, left elevon UP.**
- [ ] `[M]` **Bank left → the exact reverse.**
- [ ] `[M]` Every axis visibly *fights* the disturbance and returns toward level when released.
- [ ] `[M]` A deliberately reversed axis is loudly and obviously diagnosable — verify by temporarily reversing one sign, then restore it.
- [ ] `[M]` Mode refuses entry while attitude is invalid (cover/disturb the IMU during init).
- [ ] `[M]` Stick inputs command bank/pitch angles, and released sticks return to level.
- [ ] `[M]` Loop timing still in budget.

**Exit gate:** all three direction checks correct. A wrong sign here crashes the aircraft — no exceptions.

---

## Phase 18 — Motor bench test

> **PROP REMOVED. Say it out loud before you start.** (Guide stage 6.)

**Hardware allowed:** previous set **plus the ESC on GP2 and the motor** — securely restrained, **no propeller**.

**Steps**

1. Enable the GP2 ESC output: 50 Hz, 1000–2000 µs, min throttle on boot, disarm, and failsafe.
2. Gate throttle behind the arming state machine; disarm cuts throttle immediately and unconditionally.
3. Add ESC throttle-range calibration if the FLYCOLOR unit requires it, disarmed and maintenance-gated.
4. Add motor-direction verification support (direction is fixed by swapping two phase wires, not in software).
5. Instrument IMU timing, vibration, and battery-rail behaviour during motor runs.

**Automated verification**

- [ ] `[A]` Throttle mapping, min-throttle-on-boot, and arm-gate unit tests.
- [ ] `[A]` Disarm-cuts-throttle test from every armed sub-state.
- [ ] `[A]` Failsafe throttle policy test.

**Owner bench checklist**

- [ ] `[M]` **Propeller is off and out of the room.** Motor is physically restrained.
- [ ] `[M]` On boot and on disarm the ESC sees min throttle and the motor does not twitch.
- [ ] `[M]` ESC arms normally with its usual tones.
- [ ] `[M]` Motor direction is correct; if not, swap two phase wires and re-verify.
- [ ] `[M]` Throttle response is smooth across the range with no stutter or cut-out.
- [ ] `[M]` Disarm at part throttle → **immediate** cut.
- [ ] `[M]` At part throttle: no resets, no brownout, no IMU data loss, no SPI errors, no attitude corruption, no deadline misses. Record the timing stats under vibration.
- [ ] `[M]` Battery rail holds up; record voltage sag under load.
- [ ] `[M]` Status LED still behaves correctly under vibration.
- [ ] `[M]` Transmitter off at part throttle → failsafe cuts throttle.

**Exit gate:** timing stats under motor vibration recorded and compared against the Phase 12 baseline.

---

## Phase 19 — Ground validation → first flight

**Steps** — execute the guide's stages 7–8 and §12 checklist end to end.

1. Full sensor-suite check with everything connected simultaneously.
2. ELRS ground range test with **Wi-Fi off**.
3. CG set per the airframe manufacturer's specification (this value is still outstanding and is required before approval).
4. Failsafe injection tests on the complete assembled aircraft.
5. Watchdog test on the final configuration.
6. Log verification end to end (if Phase 15 was done).
7. Honour the 15-second still window at power-up.
8. Confirm MANUAL is reachable without looking at the transmitter.

**Automated verification**

- [ ] `[A]` Full test suite green on the exact flight candidate commit.
- [ ] `[A]` Release build flashed is bit-identical to the tested candidate.

**Owner ground checklist**

- [ ] `[M]` Every sensor reports healthy simultaneously with everything connected.
- [ ] `[M]` Control surface directions re-verified on the fully assembled aircraft (Phases 13 and 17 checks repeated).
- [ ] `[M]` CG measured and matches the airframe specification. **Record the number.**
- [ ] `[M]` ELRS ground range test passes with Wi-Fi off.
- [ ] `[M]` Failsafe injection: transmitter off at range → correct response.
- [ ] `[M]` Watchdog test passes on the final configuration.
- [ ] `[M]` Battery voltage on the handset matches the meter.
- [ ] `[M]` 15-second still window honoured at power-up; calibration status confirmed before every flight.
- [ ] `[M]` MANUAL mode switch position found by feel, without looking.
- [ ] `[M]` Propeller fitted last, after everything above, with the transmitter on and the aircraft disarmed.
- [ ] `[M]` Range check, then arm, then a hand-launch in **MANUAL only**.

**Exit gate:** first flight in MANUAL only. Assisted modes are unlocked only after a clean manual
flight *and* a log review. Nothing in this repository is flight-ready because it compiles, flashes,
or moves a servo.

---

## Post-19 backlog

`TOOLCHAIN.txt` phases 19–21 (first assisted flight, heading/altitude assistance, autonomous
framework) are out of scope until Phase 19 passes. They are not planned here on purpose — their
requirements depend on measured flight data.
