# GASB ONE Parameter Catalog

Status: Phase 2 implements a small volatile subset (`system.maintenance_timeout_s`, `watchdog.timeout_ms`, `watchdog.core0_heartbeat_max_ms`, and `led.enabled`) using these stable names. It is RAM-only until Phase 5 persistence; all other rows remain planned contracts.

## Registry rules

- Each entry has a stable 16-bit ID, name, type, default, bounds, units, description, introduction version, persistence policy, and armed-change policy.
- Every mutation is validated into a complete candidate configuration before one immutable snapshot is published.
- Phase 5 stores canonical binary values by ID, not serialized names or native struct layout.
- Unknown IDs survive neither downgrade nor migration silently; migrations explicitly consume supported prior format versions.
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
| `0x0201` | `battery.scale` | float | 5.54545 | 4.0–7.0 | V/V | R/P | `pack_voltage_v = adc_voltage_v * scale`; nominal 12.2/2.2 |
| `0x0202` | `battery.cell_count` | u8 | 3 | 2–6 | cells | R/P | Per-cell estimate; aircraft remains 3S initially |
| `0x0203` | `battery.warning_per_cell_v` | float | 3.50 | 3.0–4.1 | V | R/P | Low-battery warning threshold |
| `0x0204` | `battery.critical_per_cell_v` | float | 3.30 | 2.8–warning | V | R/P | Critical-battery threshold |
| `0x0205` | `battery.alarm_hysteresis_v` | float | 0.10 | 0.02–0.30 | V/cell | R/P | Prevent alarm chatter |
| `0x0206` | `battery.filter_hz` | float | 2.0 | 0.2–10.0 | Hz | R/P | Low-pass cutoff after oversampling |
| `0x0210` | `barometer.odr_hz` | u16 | 50 | supported BMP388 rates up to 100 | Hz | B/P | Initial acquisition rate |
| `0x0211` | `barometer.iir_coefficient` | u8 | 3 | supported coefficient enum | — | B/P | Pressure-noise filtering |
| `0x0212` | `barometer.stale_ms` | u16 | 200 | 50–2000 | ms | R/P | Health threshold |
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

## Calibration records

Each record contains magic, record type/version, payload length, monotonic revision, firmware version, sensor identity, timestamp, quality metrics, payload, validity, and CRC. Defined records are gyro bias, accelerometer offset/scale, board rotation, optional magnetometer calibration, RC endpoints/centers, battery scale, barometer reference, and servo mechanical setup. A failed calibration never replaces the newest valid record.
