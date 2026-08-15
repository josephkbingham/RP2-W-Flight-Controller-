# GASB ONE

Native Raspberry Pi Pico 2 W flight-controller firmware for a two-elevon flying wing.

Current status: **Phase 10 MPU-9250 acquisition and the DRDY-driven flight-loop skeleton are an automated implementation candidate awaiting owner hardware tests.** Phases 7 and 8 passed; Phases 3, 4, 5, and 9 exited through explicit owner waivers rather than full passes. Phase 6's real-divider calibration remains deferred despite a successful 2.011 V bench-source telemetry check. This firmware is not flight-ready: RC arm/mode values have no side effects and no servo, ESC, motor, or flight-control output is initialized.

## Safety

- The current bench set permits the RP3 receiver on UART0 GP0/GP1, BMP388 on I2C0 GP20/GP21, NEO-6M on UART1 GP8/GP9, and MPU-9250 on SPI0 GP16–GP19 with DRDY on GP22. Keep IMU leads under 10 cm. The battery monitor may be connected only through the approved 10 kΩ/2.2 kΩ/100 nF divider to GP28/ADC2; a current-limited 0–3.3 V bench source may simulate the divider tap.
- Keep actuator power disconnected. GP2, GP4, GP5, and GP7 are held low with PWM disabled.
- Leave the SD card, servos, ESC, motor, propeller, and every actuator rail disconnected. Never connect pack voltage directly to GP28.
- The propeller must not be fitted.
- UART0 GP0/GP1 is active for CRSF at 420000 8N1; UART1 GP8/GP9 is active for GPS NMEA at 9600 8N1; SPI0 GP16–GP19 and GP22 are dedicated to the IMU. Debug text uses USB CDC only.

See [docs/SAFETY.md](docs/SAFETY.md) and the approved [architecture](docs/ARCHITECTURE.md) before hardware work.

## Build

Clone recursively, or initialize the exact pinned dependencies after cloning:

```sh
git submodule update --init --recursive
```

Windows with the official Raspberry Pi Pico VS Code extension is the target build/debug host. Native tests also run on Linux/WSL:

```sh
cmake --preset native-test
cmake --build --preset native-test
ctest --preset native-test
```

Target builds:

```powershell
cmake --preset debug
cmake --build --preset debug
cmake --preset release
cmake --build --preset release
```

Detailed setup, environment variables, outputs, flash/debug commands, and expected USB output are in [docs/BUILDING.md](docs/BUILDING.md) and [docs/BRING_UP.md](docs/BRING_UP.md).

## Serial console

The GASB ONE CLI is on the Pico 2 W's **own** native USB port (`2E8A:0009`) — currently `COM4`. The
Debug Probe's UART port (`COM3`) is unwired by design and prints nothing. COM numbers move, so resolve
the port by VID:PID:

```powershell
pwsh -File tools/gasb_serial.ps1 -Open
```

Full port, probe, and SWD details are in [docs/BUILDING.md](docs/BUILDING.md#host-ports-and-probe-identity).

## Documentation

Start at [docs/README.md](docs/README.md) — it indexes every document, says which one wins for each
subject, and marks which files must never be hand-edited.

- [docs/PHASE_PLAN.md](docs/PHASE_PLAN.md) — every phase's steps, automated tests, and owner checkboxes, defined ahead of time.
- [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) — the approved design and the resolved source conflicts.
- [docs/BRING_UP_LOG.md](docs/BRING_UP_LOG.md) — the append-only record of verified phases.

## Source authority

`GASB_ONE_Stepwise_Codegen_Plan.md` supplies corrections and the gated phase sequence. The Rev3 DOCX remains the hardware source of truth, and `docs/TOOLCHAIN.txt` supplies the full software-engineering rules. Conflicts are documented in `docs/ARCHITECTURE.md`; they are never silently patched over.
