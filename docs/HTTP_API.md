# GASB ONE HTTP Maintenance API

Phase 3 exposes a local, AP-only diagnostics interface at `http://192.168.4.1`. It is available only
while the system is `DISARMED` or `MAINTENANCE`; an arm transition must first shut the AP down.
HTTP is never a flight-control link and Phase 3 has no HTTP mutation routes.

## Network and access

- AP address/netmask: `192.168.4.1/24`; the local DHCP server leases at most two clients.
- Default SSID: `GASB-ONE-SETUP`; channel 6; WPA2 AES-PSK.
- Default WPA2 password: `gasb-one-setup`.
- The dashboard, API endpoints, and event stream do not require a web username or password.
- The WPA2 password is RAM-only until Phase 5. Change it in `MAINTENANCE`, then reboot or cycle
  `wifi off` / `wifi on`. `wifi.ap_password` is always rendered as `<redacted>` by the CLI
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

The server has two fixed client slots, a 1024-byte request buffer per client, a 2048-byte response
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
  "http_max_request_us": 870
}
```

`core0_max_gap_us` is the largest observed interval between the 10 Hz Core 0 service heartbeats;
compare it before and during sustained HTTP/SSE load. `http_max_request_us` is CPU/request service
time, not Wi-Fi airtime.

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

### `GET /api/v1/events`

Starts a `text/event-stream`. Each event is one `data: <json>` record containing `status` and
`health`, emitted at `http.sse_hz` (default and maximum 5 Hz). Task data is intentionally fetched
from `/api/v1/tasks` every five seconds so one SSE record always fits the response workspace.

## Static routes

`GET /`, `/app.css`, and `/app.js` serve immutable assets compiled into firmware from `web/`.
They contain no CDN, analytics, cloud, font, or other external reference and operate without an
internet connection.
