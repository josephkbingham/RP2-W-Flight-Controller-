# GASB ONE Bench Bring-Up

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
