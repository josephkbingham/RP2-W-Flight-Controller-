# GASB ONE Parameter Catalog

Status: Phase 10 persists the implemented system, safety, watchdog, LED, Wi-Fi, HTTP, radio input,
all 16 channel-calibration values, battery-monitor values, BMP388 settings, GPS settings, and CRSF
telemetry rates plus the qualified MPU-9250 acquisition profile. Radio input remains report-only.
Rows for later phases remain planned contracts.

## Registry rules

- Each entry has a stable 16-bit ID, name, type, default, bounds, units, description, introduction version, persistence policy, and armed-change policy.
- Every mutation is validated into a complete candidate configuration before one immutable snapshot is published.
- Phase 5 and later store canonical binary values by ID, not serialized names or native struct layout.
- Unknown IDs are counted, reported as a pending migration, and removed only by an explicit subsequent save. Missing fields in a supported older record receive current safe defaults.
- All configuration writes are rejected while armed in the first flight-capable version.
- Secrets use write-only commands and are redacted from list/get/API/log output.
- Calibration results are versioned records with sensor identity and quality, not ordinary user parameters.

Policy abbreviations: `R` means runtime-publishable while disarmed; `B` means applied at the next boot/driver restart; `P` means persistent; `V` means volatile/read-only derived data.

## System, safety, and watchdog

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0001` | `system.airframe` | enum | `FLYING_WING` | fixed | — | B/P | Prevent loading an incompatible mixer configuration |
| `0x0002` | `system.body_frame` | enum | `NED_X_FWD_Y_RIGHT_Z_DOWN` | fixed | — | B/P | Declare the internal frame convention |
| `0x0003` | `system.maintenance_timeout_s` | u16 | 900 | 30–3600 | s | R/P | Exit unattended maintenance/test state |
| `0x0004` | `led.enabled` | bool | true | false/true | — | R/P | Permit the GP6 diagnostic status pattern |
| `0x0010` | `watchdog.timeout_ms` | u16 | 1000 | 250–2000 | ms | B/P | Hardware watchdog period |
| `0x0011` | `watchdog.flight_heartbeat_max_ms` | u16 | 20 | 2–100 | ms | R/P | Maximum FlightLoop heartbeat age |
| `0x0012` | `watchdog.core0_heartbeat_max_ms` | u16 | 500 | 50–1000 | ms | R/P | Maximum critical Core 0 service age |
| `0x0013` | `safety.acknowledge_default_config` | bool | false | false/true | — | R/P | Explicit acknowledgement required after dual-slot corruption; cleared by a later corruption event |

## Radio input

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0100` | `rc.protocol` | enum | `CRSF` | fixed initially | — | B/P | Compile-time driver and stored compatibility check |
| `0x0101` | `rc.timeout_ms` | u16 | 300 | 100–1000 | ms | R/P | Frame-age failsafe threshold |
| `0x0102` | `rc.map.roll` | u8 | 1 | 1–16, unique among primary axes | channel | R/P | Corrected AETR roll mapping |
| `0x0103` | `rc.map.pitch` | u8 | 2 | 1–16, unique among primary axes | channel | R/P | Corrected AETR pitch mapping |
| `0x0104` | `rc.map.throttle` | u8 | 3 | 1–16, unique among primary axes | channel | R/P | Corrected AETR throttle mapping |
| `0x0105` | `rc.map.yaw` | u8 | 4 | 1–16, unique among primary axes | channel | R/P | Architectural yaw axis; unused on initial wing |
| `0x0106` | `rc.map.arm` | u8 | 5 | 1–16 | channel | R/P | Two-position arm switch |
| `0x0107` | `rc.map.mode` | u8 | 6 | 1–16 | channel | R/P | Three-position mode switch |
| `0x0108` | `rc.arm_high_us` | u16 | 1600 | 1200–2100 | us | R/P | Arm-switch high threshold with hysteresis |
| `0x0109` | `rc.arm_low_us` | u16 | 1400 | 900–1800, below high | us | R/P | Arm-switch low threshold |
| `0x010A` | `rc.mode_low_us` | u16 | 1300 | 900–1600 | us | R/P | MANUAL/middle boundary |
| `0x010B` | `rc.mode_high_us` | u16 | 1700 | 1400–2100, above low | us | R/P | Middle/high mode boundary |
| `0x0110+n` | `rc.channel.[1..16].min_us` | u16 | 1000 | 800–1500, less than center | us | R/P | Per-channel endpoint calibration |
| `0x0130+n` | `rc.channel.[1..16].center_us` | u16 | 1500 | 1000–2000 | us | R/P | Per-channel center calibration |
| `0x0150+n` | `rc.channel.[1..16].max_us` | u16 | 2000 | 1500–2200, greater than center | us | R/P | Per-channel endpoint calibration |
| `0x0170+n` | `rc.channel.[1..16].reversed` | bool | false | false/true | — | R/P | Channel reversal before normalization |
| `0x0190+n` | `rc.channel.[1..16].deadband_us` | u8 | 0 | 0–100 | us | R/P | Zero by default for serial RC |
| `0x01B0+n` | `rc.channel.[1..16].expo` | float | 0.0 | 0.0–0.8 | ratio | R/P | Optional FC-side expo; off by default |

Here `n` is zero through fifteen. A frame is rejected before calibration if any decoded channel is outside the equivalent 800–2200 us validation range.

## Sensors and estimation

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0201` | `battery.scale` | fixed milli | 5.545 | 4.000–7.000 | V/V | R/P | `pack_voltage_v = adc_voltage_v * scale`; nominal 12.2/2.2, stored as integer thousandths |
| `0x0202` | `battery.cell_count` | u8 | 3 | 2–6 | cells | R/P | Per-cell estimate; aircraft remains 3S initially |
| `0x0203` | `battery.warning_per_cell_v` | fixed milli | 3.500 | 3.000–4.100 | V | R/P | Low-battery warning threshold |
| `0x0204` | `battery.critical_per_cell_v` | fixed milli | 3.300 | 2.800–warning | V | R/P | Critical-battery threshold |
| `0x0205` | `battery.alarm_hysteresis_v` | fixed milli | 0.100 | 0.020–0.300 | V/cell | R/P | Prevent alarm chatter |
| `0x0206` | `battery.filter_hz` | fixed milli | 2.000 | 0.200–10.000 | Hz | R/P | Low-pass cutoff after oversampling |
| `0x0210` | `barometer.odr_hz` | u16 | 50 | 25/50/100 | Hz | B/P | Initial acquisition rate |
| `0x0211` | `barometer.iir_coefficient` | u8 | 3 | 0/1/3/7/15/31/63/127 | — | B/P | Pressure-noise filtering |
| `0x0212` | `barometer.stale_ms` | u16 | 200 | 50–2000 | ms | R/P | Health threshold |
| `0x0213` | `barometer.pressure_oversampling` | u8 | 4 | 1/2/4/8/16/32, constrained by ODR timing | samples | B/P | Pressure conversion oversampling |
| `0x0214` | `barometer.temperature_oversampling` | u8 | 1 | 1/2/4/8/16/32, constrained by ODR timing | samples | B/P | Temperature conversion oversampling |
| `0x0220` | `gps.baud` | u32 | 9600 | 9600–115200 | baud | B/P | NEO-6M initial link rate |
| `0x0221` | `gps.stale_ms` | u16 | 3000 | 1000–10000 | ms | R/P | Data-stale threshold at 1 Hz |
| `0x0230` | `imu.sample_rate_hz` | u16 | 1000 | fixed at 1000 initially | Hz | B/P | DRDY/flight-loop rate |
| `0x0231` | `imu.gyro_range_dps` | u16 | 2000 | 250/500/1000/2000 | deg/s | B/P | Avoid clipping during launch/disturbance |
| `0x0232` | `imu.accel_range_g` | u8 | 8 | 2/4/8/16 | g | B/P | Initial accelerometer range |
| `0x0233` | `imu.dlpf_hz` | u16 | 92 | supported MPU-9250 settings | Hz | B/P | Initial vibration/noise tradeoff |
| `0x0234` | `imu.stale_us` | u16 | 2500 | 1200–10000 | us | R/P | Critical missing-sample threshold |
| `0x0235` | `imu.startup_gyro_calibration` | bool | true | false/true | — | B/P | Permit conditional 15-second bias calibration |
| `0x0236` | `imu.startup_calibration_s` | u8 | 15 | 5–30 | s | B/P | Observation duration when stationary |
| `0x0237` | `imu.stationary_gyro_max_rad_s` | float | 0.05 | 0.01–0.20 | rad/s | B/P | Stationary detector magnitude limit |
| `0x0238` | `imu.stationary_accel_tolerance_m_s2` | float | 0.75 | 0.2–2.0 | m/s^2 | B/P | Gravity-magnitude tolerance |
| `0x0240` | `imu.board_rotation` | enum | `UNMEASURED` | enumerated orthogonal rotations | — | B/P | Blocks attitude-dependent arming until Phase 11 measurement |
| `0x0250` | `ahrs.kp` | float | 1.0 | 0.0–10.0 | — | R/P | Mahony proportional correction |
| `0x0251` | `ahrs.ki` | float | 0.05 | 0.0–1.0 | 1/s | R/P | Mahony bias correction |
| `0x0252` | `ahrs.accel_gate_min_g` | float | 0.75 | 0.5–0.95 | g | R/P | Reject non-gravity acceleration below threshold |
| `0x0253` | `ahrs.accel_gate_max_g` | float | 1.25 | 1.05–2.0 | g | R/P | Reject non-gravity acceleration above threshold |

## Telemetry

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0501` | `telemetry.battery_hz` | u8 | 2 | 0–10 | Hz | R/P | CRSF `0x08` battery rate; zero disables |
| `0x0502` | `telemetry.gps_hz` | u8 | 2 | 0–10 | Hz | R/P | CRSF `0x02` GPS rate; zero disables |
| `0x0503` | `telemetry.flight_mode_hz` | u8 | 1 | 0–10 | Hz | R/P | CRSF `0x21` system/flight-mode string rate; zero disables |
| `0x0504` | `telemetry.attitude_hz` | u8 | 0 | 0–10 | Hz | R/P | Reserved CRSF `0x1E` rate; remains zero until Phase 12 provides valid attitude |

The compiled scheduler permits at most 1000 telemetry bytes/s and queues no more than one frame per
RC-task iteration. Invalid battery/GPS sources are suppressed. The Phase 9 battery frame reports
voltage and a voltage-derived remaining estimate; current and used capacity remain zero until the
future GP27 current-sensor hardware is implemented.

## Actuators, mixer, and control

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0301` | `servo.left.min_us` | u16 | 1000 | 900–1500, below center | us | R/P | Conservative left travel limit |
| `0x0302` | `servo.left.center_us` | u16 | 1500 | 1200–1800 | us | R/P | Mechanical neutral |
| `0x0303` | `servo.left.max_us` | u16 | 2000 | 1500–2100, above center | us | R/P | Conservative left travel limit |
| `0x0304` | `servo.left.reversed` | bool | false | false/true | — | R/P | Output reversal after mixing |
| `0x0311` | `servo.right.min_us` | u16 | 1000 | 900–1500, below center | us | R/P | Conservative right travel limit |
| `0x0312` | `servo.right.center_us` | u16 | 1500 | 1200–1800 | us | R/P | Mechanical neutral |
| `0x0313` | `servo.right.max_us` | u16 | 2000 | 1500–2100, above center | us | R/P | Conservative right travel limit |
| `0x0314` | `servo.right.reversed` | bool | false | false/true | — | R/P | Output reversal after mixing |
| `0x0320` | `servo.rate_hz` | u16 | 50 | fixed at 50 initially | Hz | B/P | Shared GP4/GP5 PWM base |
| `0x0321` | `servo.slew_us_per_s` | u16 | 4000 | 100–20000 | us/s | R/P | Optional movement-rate bound; maintenance tests use a lower command limit |
| `0x0330` | `esc.min_us` | u16 | 1000 | 900–1200 | us | R/P | Boot/disarm/failsafe pulse |
| `0x0331` | `esc.max_us` | u16 | 2000 | 1800–2100 | us | R/P | Maximum standard PWM pulse |
| `0x0332` | `esc.rate_hz` | u16 | 50 | fixed at 50 initially | Hz | B/P | GP2 PWM base independent of servos |
| `0x0340` | `mixer.pitch_gain` | float | 0.5 | 0.0–1.0 | ratio | R/P | Conservative first-flight collective authority |
| `0x0341` | `mixer.roll_gain` | float | 0.5 | 0.0–1.0 | ratio | R/P | Conservative first-flight differential authority |
| `0x0342` | `mixer.pitch_sign` | i8 | 1 | -1/+1 | — | R/P | Airframe convention adjustment |
| `0x0343` | `mixer.roll_sign` | i8 | 1 | -1/+1 | — | R/P | Airframe convention adjustment |
| `0x0344` | `mixer.left_sign` | i8 | 1 | -1/+1 | — | R/P | Left linkage adjustment determined in Phase 13 |
| `0x0345` | `mixer.right_sign` | i8 | 1 | -1/+1 | — | R/P | Right linkage adjustment determined in Phase 13 |
| `0x0350` | `control.assistance_percent` | u8 | 0 | 0–100 | percent | R/P | Authority only within the selected compatible mode |
| `0x0351` | `control.max_bank_deg` | float | 35.0 | 5–60 | deg | R/P | FBWA bank limit |
| `0x0352` | `control.max_pitch_deg` | float | 20.0 | 5–35 | deg | R/P | FBWA pitch limit |
| `0x0353` | `control.max_roll_rate_deg_s` | float | 120.0 | 20–300 | deg/s | R/P | Rate-mode roll setpoint limit |
| `0x0354` | `control.max_pitch_rate_deg_s` | float | 90.0 | 20–250 | deg/s | R/P | Rate-mode pitch setpoint limit |
| `0x0360..0x0365` | `control.rate.[roll|pitch].[kp|ki|kd]` | float | 0.0 | phase-defined bounded ranges | SI-derived | R/P | Zero until Phase 16 bench tuning deliberately enables the loop |
| `0x0370..0x0373` | `control.attitude.[roll|pitch].[kp|ki]` | float | 0.0 | phase-defined bounded ranges | SI-derived | R/P | Zero until Phase 17 validation |

PID ranges are frozen with the controller implementation because their dimensional meaning depends on the exact controller equations. A nonzero gain is never introduced by storage migration.

## Network, UI, and logging

| ID | Name | Type | Default | Range/values | Units | Policy | Purpose |
|---:|---|---|---:|---|---|---|---|
| `0x0401` | `wifi.ap_enabled` | bool | true | false/true | — | R/P | Request local AP automatically at safe-state startup |
| `0x0402` | `wifi.ap_channel` | u8 | 6 | 1–11 | channel | B/P | Fixed 2.4 GHz AP channel; maintenance-gated |
| `0x0403` | `wifi.ap_ssid_suffix` | fixed string[16] | `SETUP` | 1–16 printable, no spaces | — | B/P | Appended to `GASB-ONE-` |
| `0x0404` | `wifi.ap_password` | secret string[64] | `gasb-one-setup` | WPA2 length 8–63 | — | B/P, redacted | WPA2 credential; replace during bench setup |
| `0x0406` | `http.sse_hz` | u8 | 5 | 1–5 | Hz | R/P | Bounded dashboard event rate |
| `0x0407` | `http.request_timeout_ms` | u16 | 2000 | 250–5000 | ms | R/P | Incomplete request deadline |
| — | HTTP client limit | compile-time | 2 | fixed at 2 | clients | compile-time | Bound request/response memory and CPU |
| `0x0410` | `logging.enabled` | bool | false | false/true | — | R/P | False until optional Phase 15 hardware passes |
| `0x0411` | `logging.flush_interval_ms` | u16 | 1000 | 100–5000 | ms | R/P | Bounded periodic flush |
| `0x0412` | `logging.session_on_arm` | bool | true | false/true | — | R/P | New black-box session per arming event |

`wifi.enabled_in_flight` is intentionally not configurable: Wi-Fi-off-while-armed is a safety policy, not a user preference.

## Phase 5 flash record and migration

The Pico 2 W has 4 MiB of XIP flash. Phase 5 fixes this layout, expressed as offsets from
`0x10000000`:

| Region | Offset range | XIP range | Size |
|---|---:|---:|---:|
| Active firmware | `0x000000–0x1FFFFF` | `0x10000000–0x101FFFFF` | 2 MiB |
| Future OTA staging | `0x200000–0x3FDFFF` | `0x10200000–0x103FDFFF` | 2 MiB minus 8 KiB |
| Configuration slot A | `0x3FE000–0x3FEFFF` | `0x103FE000–0x103FEFFF` | 4 KiB |
| Configuration slot B | `0x3FF000–0x3FFFFF` | `0x103FF000–0x103FFFFF` | 4 KiB |

The linker fails if the active binary crosses `0x10200000`. Each configuration slot is one physical
erase sector and contains a 24-byte little-endian header followed by a bounded canonical TLV
payload. The header is magic `G1CF`, format version, header length, payload length, revision,
bitwise-complemented revision, and CRC-32 of the payload. Numeric payloads use explicit little-endian
`u32` or `u16`; booleans use one byte; strings carry bytes and a length. Native C++ structures,
pointers, padding, floats, and parameter names are never written.

At boot, both records are validated through the header, CRC, canonical schema, and complete-image
constraints. The newest valid revision wins using wrap-safe serial arithmetic. A save erases and
programs the non-active slot through the Pico SDK's FreeRTOS-SMP-safe flash procedure, then reads it
back and validates it before publishing success. The older slot therefore remains recoverable if
power is lost during a save. All erase/program operations are owned by the Core 0
`ConfigurationTask` and rejected outside `DISARMED` or its non-armed `MAINTENANCE` substate.

Format versions 1 through 7 are accepted. Older versions are decoded with the same stable-ID TLV
rules; missing IDs receive current defaults, unknown IDs increment `unknown_ids`, and either
condition is reported as `migration_pending` until `config save` writes a complete version-7
record. Version 3 adds the six Phase 6 battery fields as canonical integer-thousandths; version 4
adds `gps.baud` and `gps.stale_ms`; version 5 adds the five BMP388 fields above; version 6 adds the
four CRSF telemetry-rate fields; version 7 adds `imu.sample_rate_hz`, `imu.gyro_range_dps`,
`imu.accel_range_g`, `imu.dlpf_hz`, and `imu.stale_us`. Duplicate
known IDs, wrong canonical types, malformed lengths, invalid field relationships, and unsupported
versions reject the whole slot.

If neither slot is valid, safe defaults load, configuration health becomes `FAILED`, and the arming
interlock remains set. The operator must deliberately run
`config set safety.acknowledge_default_config 1` before the defaults may be saved; the destructive
test hooks clear this acknowledgement by reloading defaults. One valid slot is recoverable but
reports degraded redundancy; save again to restore both slots.

## Calibration records

Each record contains magic, record type/version, payload length, monotonic revision, firmware version, sensor identity, timestamp, quality metrics, payload, validity, and CRC. Defined records are gyro bias, accelerometer offset/scale, board rotation, optional magnetometer calibration, RC endpoints/centers, battery scale, barometer reference, and servo mechanical setup. A failed calibration never replaces the newest valid record.
