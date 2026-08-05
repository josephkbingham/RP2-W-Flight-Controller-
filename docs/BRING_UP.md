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
and all anomalies in `BRING_UP_LOG.md`. Do not begin Phase 4 until every Phase 3 item passes.
