# GASB ONE

Native Raspberry Pi Pico 2 W flight-controller firmware for a two-elevon flying wing.

Current status: **Phase 2 candidate — disarmed board-health and USB maintenance services only.** It is not flight-ready and does not initialize any receiver, sensor, servo, ESC, or motor output.

## Safety

- For the Phase 2 candidate, an external GP6 status LED through a 330 Ω resistor is also permitted.
- Keep actuator power disconnected. GP2, GP4, GP5, and GP7 are held low with PWM disabled.
- Leave the RP3, GPS, barometer, IMU, servos, ESC, motor, battery, and every actuator rail disconnected.
- The propeller must not be fitted.
- UART0 GP0/GP1 is reserved for future CRSF. UART1 GP8/GP9 is reserved for future GPS. Debug text uses USB CDC only.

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

## Source authority

`GASB_ONE_Stepwise_Codegen_Plan.md` supplies corrections and the gated phase sequence. The Rev3 DOCX remains the hardware source of truth, and `docs/TOOLCHAIN.txt` supplies the full software-engineering rules. Conflicts are documented in `docs/ARCHITECTURE.md`; they are never silently patched over.
