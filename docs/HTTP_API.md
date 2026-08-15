# GASB ONE HTTP Maintenance API

Phase 10 retains the local, AP-only diagnostics interface at `http://192.168.4.1`, report-only
CRSF input, read-only persistence health, battery/BMP388/GPS monitoring, and a downsampled
MPU-9250 flight-loop view. It is available only
while the system is `DISARMED` or `MAINTENANCE`; an arm transition must first shut the AP down.
HTTP is never a flight-control link and there are no HTTP mutation routes.

## Network and access

- AP address/netmask: `192.168.4.1/24`; the local DHCP server leases at most two clients.
- Default SSID: `GASB-ONE-SETUP`; channel 6; WPA2 AES-PSK.
- Default WPA2 password: `gasb-one-setup`.
- The dashboard, API endpoints, and event stream do not require a web username or password.
- The WPA2 password is persisted by `config save`. Change it in `MAINTENANCE`, save it, then reboot
  or cycle `wifi off` / `wifi on`. `wifi.ap_password` is always rendered as `<redacted>` by the CLI
  and never appears in API output or logs.

Set the Wi-Fi password before exposing the AP outside a controlled workspace:

```text
maintenance on
config set wifi.ap_ssid_suffix <1-16-printable-characters>
config set wifi.ap_password <8-63-printable-characters>
wifi off
wifi on
```

## Bounds and common behavior

The server has two fixed client slots, a 1024-byte request buffer per client, a 3584-byte response
workspace per client, and a configurable 250–5000 ms request deadline (default 2000 ms). Request
methods and paths are allowlisted. Paths containing traversal forms such as `..`, backslashes, or
percent-encoded dots are rejected. Responses use `Cache-Control: no-store` and close ordinary HTTP
connections. The SSE connection stays open and is dropped immediately if its consumer is slow.

| Status | Meaning |
|---:|---|
| `200` | Successful response or event stream established |
| `400` | Malformed request or unsafe path |
| `404` | Path is not in the route table |
| `405` | Method is not supported |
| `408` | Header terminator was not received before the request deadline |
| `413` | Request reached the fixed 1024-byte capacity |
| `429` | Both client slots are occupied |
Errors have the form `{"error":"machine_readable_reason"}`. No endpoint silently truncates JSON.

## Endpoints

### `GET /api/v1/status`

Returns one immutable health-task publication, not live reads from flight or producer state.

```json
{
  "state": "DISARMED",
  "state_sequence": 2,
  "uptime_ms": 5320,
  "reset": "POWER_ON",
  "build": "0123456789ab",
  "wifi_active": true,
  "wifi_healthy": true,
  "outputs_safe": true,
  "core0_max_gap_us": 100042,
  "http_requests": 4,
  "http_max_request_us": 870,
  "configuration_dirty": false,
  "configuration_fault": false,
  "configuration_arming_blocked": false,
  "configuration_revision": 3
}
```

`core0_max_gap_us` is the largest observed interval between the 10 Hz Core 0 service heartbeats;
compare it before and during sustained HTTP/SSE load. `http_max_request_us` is CPU/request service
time, not Wi-Fi airtime. `configuration_fault` is true when redundancy is degraded or both slots
are invalid. `configuration_arming_blocked` specifically identifies the unacknowledged safe-default
fallback after both slots fail.

### `GET /api/v1/health`

```json
{
  "timestamp_ms": 5320,
  "health": [
    {"component":"wifi","state":"OK","sequence":1,"age_ms":20,"faults":0}
  ]
}
```

Every compiled health component is present. States are `INITIALIZING`, `OK`, `DEGRADED`, `FAILED`,
`STALE`, or `NOT_PRESENT`.

### `GET /api/v1/tasks`

```json
{
  "timestamp_ms": 5320,
  "tasks": [
    {"name":"Http","expected_mask":1,"actual_mask":1,"core":0,"priority":5,"stack_free_words":1600}
  ]
}
```

The list includes the application tasks plus `Cyw43Worker` (priority 13) and `LwipTcpip`
(priority 12) after networking initializes. All network tasks must report Core 0 / mask `0x1`.

### `GET /api/v1/rc`

Returns the latest complete CRC-valid 16-channel CRSF snapshot. It includes raw 11-bit ticks,
converted microseconds, normalized values, the configured AETR mapping, reported arm/mode switch
states, link statistics, frame age/link-loss state, and parser/ring counters. An invalid or stale
snapshot is reported explicitly; HTTP never reads UART hardware directly.

```json
{
  "valid": true,
  "sequence": 42,
  "frame_age_ms": 8,
  "link_lost": false,
  "ticks": [992, 992, 172, 992],
  "microseconds": [1500, 1500, 987, 1500],
  "normalized": [0.000, 0.000, -1.000, 0.000],
  "mapped": {"roll":0.000,"pitch":0.000,"throttle":-1.000,"yaw":0.000,"arm_high":false,"mode":"LOW"},
  "link": {"valid":true,"rssi_ant1_dbm":-70,"lq_pct":98,"snr_db":-7},
  "counters": {"frames_ok":100,"crc_errors":0,"length_errors":0,"resyncs":0,"ring_overflows":0}
}
```

Arrays contain 16 entries in actual responses; the example is shortened for readability.

### `GET /api/v1/telemetry`

Returns the CRSF telemetry source validity, configured rates, UART transport state, scheduler
budget, and transmit/error counters. It never reads UART hardware synchronously and never includes
stale battery or GPS data as valid.

```json
{
  "battery_valid": true,
  "gps_valid": true,
  "attitude_valid": false,
  "flight_mode": "DISARMED",
  "rates_hz": {"battery":2,"gps":2,"flight_mode":1,"attitude":0},
  "transport": {"tx_bytes_sent":430,"ring_pending":0,"ring_overflows":0,
                 "budget_bytes_per_second":1000,"budget_window_used":82},
  "counters": {"frames_queued":25,"queue_full":0,"budget_deferrals":0,"encoding_errors":0}
}
```

`invalid_source_skips` is expected to advance when the battery divider is disconnected, GPS has no
fresh fix, or a nonzero attitude rate is configured before Phase 12. `queue_full`,
`ring_overflows`, `budget_deferrals`, and `encoding_errors` should remain zero with default rates.

### `GET /api/v1/battery`

Returns the latest 25 Hz GP28/ADC2 battery publication. Voltages are JSON numbers in volts; raw
counts and explicit alarm/fault strings remain available for wiring and calibration diagnosis.

```json
{
  "valid": true,
  "sequence": 42,
  "age_ms": 15,
  "raw_counts": 2700,
  "adc_voltage_v": 2.176,
  "pack_voltage_v": 12.066,
  "per_cell_v": 4.022,
  "cell_count": 3,
  "alarm": "NORMAL",
  "fault": "NONE"
}
```

Faults are `NONE`, `DISCONNECTED`, `OVER_RANGE`, or `STUCK`. Alarms are `NORMAL`, `WARNING`,
`CRITICAL`, or `INVALID`. A hardware fault or critical alarm makes Battery health `FAILED`; a
warning makes it `DEGRADED`.

### `GET /api/v1/barometer`

Returns the latest compensated BMP388 sample plus driver, noise-window, and recovery diagnostics.
Pressure is in pascals, temperature in degrees Celsius, and altitude is relative to the automatic
first-sample reference or the most recent `baro zero` command.

```json
{
  "present": true,
  "valid": true,
  "state": "READY",
  "address": 118,
  "chip_id": 80,
  "sequence": 250,
  "age_ms": 8,
  "pressure_pa": 101325.25,
  "temperature_c": 24.125,
  "relative_altitude_m": 0.000,
  "noise_pa_rms": 2.80,
  "noise_samples": 250,
  "raw_pressure": 8421504,
  "raw_temperature": 7405568,
  "counters": {"samples_ok":250,"timeouts":0,"jump_rejections":0,"recoveries":0}
}
```

The address is decimal JSON (`118` = `0x76`, `119` = `0x77`). Driver states are `NOT_PRESENT`,
`INITIALIZING`, `READY`, `DEGRADED`, `FAILED`, or `UNRECOGNIZED`. Every I2C transaction has a 5 ms
deadline; timeout/recovery activity remains visible in the counters.

### `GET /api/v1/gps`

Returns the latest checksum-valid RMC/GGA fix plus bounded parser and UART-ring diagnostics. A
receiver producing valid NMEA without a position reports `present:true, valid:false`; silence after
the configured stale interval reports not present/stale rather than reusing an old fix as current.

```json
{
  "present": true,
  "valid": true,
  "sequence": 42,
  "fix_age_ms": 180,
  "sentence_age_ms": 80,
  "sentence": "GGA",
  "latitude_deg": 48.1173000,
  "longitude_deg": 11.5166667,
  "ground_speed_m_s": 0.250,
  "course_deg": 84.400,
  "utc_time_ms": 45320500,
  "altitude_m": 545.400,
  "fix_quality": 1,
  "satellites": 8,
  "hdop": 0.900,
  "counters": {"sentences_ok":100,"checksum_errors":0,"malformed":0,"ring_overflows":0}
}
```

GPS health is `NOT_PRESENT` before the first checksum-valid sentence, `DEGRADED` for current NMEA
without an active fix, `OK` for a fresh fix, and `STALE` after receiver data stops.

### `GET /api/v1/imu`

Returns the latest downsampled, lock-free Core 1 IMU snapshot. The flight loop never runs HTTP or
waits for a reader. Acceleration and angular rate are in SI units; values are sensor-frame values
until Phase 11 measures and applies the board-to-airframe rotation.

```json
{
  "present": true,
  "valid": true,
  "state": "READY",
  "who_am_i": 113,
  "model": "MPU-9250",
  "sequence": 123456,
  "age_us": 420,
  "accel_m_s2": [0.012, -0.031, 9.801],
  "gyro_rad_s": [0.000321, -0.000145, 0.000087],
  "temperature_c": 27.125,
  "magnetometer": {
    "state": "READY",
    "who_am_i": 72,
    "heading_available": true,
    "valid": true,
    "field_u_t": [22.350, -4.800, 41.100]
  },
  "counters": {"samples_ok":123456,"spi_errors":0,"timeouts":0,"sample_rejections":0},
  "timing": {"irq_count":123456,"sample_count":123456,"deadline_misses":0,"execution_max_us":145}
}
```

An accepted MPU-6500 identity with no working AK8963 reports the IMU as usable while
`magnetometer.state` is `NOT_PRESENT` and `heading_available` is false. It never emits fabricated
heading data.

### `GET /api/v1/events`

Starts a `text/event-stream`. Each event is one `data: <json>` record containing `status`, `health`,
the bounded RC summary, battery snapshot, compact barometer/GPS data, and compact IMU sample used by the dashboard cards, emitted at
`http.sse_hz` (default and
maximum 5 Hz). Task data is intentionally fetched
from `/api/v1/tasks` every five seconds so one SSE record always fits the response workspace.

## Static routes

`GET /`, `/app.css`, and `/app.js` serve immutable assets compiled into firmware from `web/`.
They contain no CDN, analytics, cloud, font, or other external reference and operate without an
internet connection.
