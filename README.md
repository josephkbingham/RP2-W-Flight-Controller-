# Pico 2 W ExpressLRS / CRSF reader

> [!CAUTION]
> This README and the C prototype below describe a preserved **legacy bench prototype**, not the approved GASB ONE wiring or production architecture. Its CRSF connection on GP4/GP5 conflicts with the approved elevon outputs, and its Debug Probe UART connection on GP0/GP1 conflicts with the approved CRSF UART0. **Do not wire or flash this prototype onto the GASB ONE hardware.** The repository is in Phase 0 architecture review; production firmware work starts only after owner approval. See `docs/ARCHITECTURE.md`.

Pico SDK firmware for a Raspberry Pi Pico 2 W that:

- receives RadioMaster RP3 ExpressLRS data on hardware UART1;
- validates CRSF frames with the CRSF CRC-8 (`0xD5` polynomial);
- decodes all 16 packed RC channels and CRSF link statistics;
- prints channel values and health counters through UART0 to a Raspberry Pi
  Debug Probe;
- provides a one-command `picotool` build/verify/flash target over native USB;
  and
- uses a 1 KiB interrupt-driven RX ring so slow debug output does not normally
  drop the 420 kbaud receiver stream.

## Wiring

Power everything down before wiring and make sure all devices share ground.

| RadioMaster RP3 | Pico 2 W | Purpose |
|---|---|---|
| `TX` | physical pin 7 / `GP5` | RP3 CRSF output -> UART1 RX |
| `RX` | physical pin 6 / `GP4` | UART1 TX -> RP3 telemetry input |
| `GND` | any Pico `GND` | common reference |
| `5V` | regulated 5 V supply | RP3 power |

The RP3 is specified for **5 V power**. Do not connect its power pad to the
Pico's `3V3(OUT)` pin. If the Pico is USB powered, physical pin 40 (`VBUS`) is
the USB 5 V rail, but a properly sized shared regulated 5 V rail is the better
choice in a vehicle. The UART signal goes directly to the Pico GPIO; do not put
5 V on any GPIO.

Debug Probe UART wiring:

| Raspberry Pi Debug Probe UART | Pico 2 W |
|---|---|
| Probe `RX` | physical pin 1 / `GP0` (UART0 TX) |
| Probe `TX` | physical pin 2 / `GP1` (UART0 RX, optional here) |
| Probe `GND` | Pico `GND` |

SWD uses the separate three-pin `SWCLK`, `GND`, and `SWDIO` header. The Debug
Probe's UART/SWD connections do not replace a suitable target power supply.

## Receiver and transmitter setup

1. Create/select an ELRS model on the RadioMaster Pocket and leave its internal
   RF protocol set to ExpressLRS.
2. Bind the Pocket and RP3 using the same binding phrase, or use the standard
   ELRS three-power-cycle bind procedure.
3. In the receiver's ExpressLRS Web UI, select normal **CRSF** (not SBUS or
   inverted CRSF) and leave **UART Baud** at its normal `420000` setting.
4. Power the receiver and Pico. Moving the Pocket's sticks should change the
   16 `CH(us)` values in the debug terminal. Nominal center is 1500 us.

The code treats a 250 ms gap in valid RC channel frames as signal loss. That is
an application-side indication only; motor arming and actuator failsafes must
be implemented and tested separately before anything can move.

## Build

Install the current Raspberry Pi Pico C/C++ SDK and initialize its submodules,
then expose it through `PICO_SDK_PATH`. You also need CMake, Ninja, and the Arm
GNU toolchain supported by that SDK.

```sh
export PICO_SDK_PATH=/absolute/path/to/pico-sdk
cmake --preset debug
cmake --build --preset debug
```

Outputs are written to `build/debug/`, including:

- `pico2w_elrs_reader.elf` for SWD debugging;
- `pico2w_elrs_reader.uf2` for BOOTSEL drag-and-drop flashing; and
- `.bin`, `.hex`, and map/debug files from the Pico SDK.

The presets explicitly select `PICO_BOARD=pico2_w`.

## Build and flash

Flashing needs one of two **separate** cables, and they are not
interchangeable:

| Transport | Cable | Needs BOOTSEL? | Powers the Pico? |
|---|---|---|---|
| picotool | Pico's own Micro-USB port | first time only | yes |
| OpenOCD | Debug Probe SWD header | no | **no** |

`cmake --build --preset flash` builds the debug firmware and then tries
picotool first, falling back to the Debug Probe if no Pico is on native USB. To
force one transport, use the `flash-usb` or `flash-swd` presets. The same three
options are available in VS Code under `Ctrl+Shift+P` -> **Tasks: Run Task**.

```sh
cmake --build --preset flash       # native USB, then SWD
cmake --build --preset flash-usb   # picotool only
cmake --build --preset flash-swd   # Debug Probe only
```

### picotool over native USB

Connect the Pico 2 W's **native Micro-USB port** to the computer; the Debug
Probe's own USB port is not a substitute. The target tells a running compatible
Pico SDK USB application to enter BOOTSEL, writes and verifies the UF2, then
executes it. If the currently installed application does not expose the Pico
SDK USB reset interface, hold **BOOTSEL** while connecting the Pico once;
subsequent builds of this project support `picotool -f` without pressing
BOOTSEL.

`No accessible RP-series devices in BOOTSEL mode were found` means no Pico is
on native USB. A Debug Probe alone enumerates as `VID_2E8A&PID_000C` and is not
a flash target for picotool.

### OpenOCD over the Debug Probe

This path needs no BOOTSEL and no native USB cable, but the **Debug Probe does
not power the target**. The Pico 2 W must have its own supply on USB or `VSYS`,
and all three SWD pins (`SWCLK`, `GND`, `SWDIO`) must be connected.

OpenOCD is located automatically from `~/.pico-sdk/openocd/<version>`, or from
`PATH`. Override with `-DOPENOCD_EXECUTABLE=` and `-DOPENOCD_SCRIPTS_DIR=` at
configure time. If long jumper wires cause intermittent SWD errors, lower
`-DOPENOCD_ADAPTER_SPEED=` from its 5000 kHz default.

OpenOCD's `Error connecting DP: cannot read IDR` means the probe itself is
working but the target is not answering: it is unpowered, miswired, or has no
common ground with the probe.

## Flash and debug with the Debug Probe

The included `.vscode/launch.json` is ready for the Cortex-Debug extension and
a Raspberry Pi/OpenOCD build that contains the RP2350 target configuration.
Build the `debug` preset, choose **Pico 2 W: Debug Probe (SWD)**, and start a
debug session.

To view UART0 output, open the Debug Probe serial port at **115200 8N1**. On
Linux it is often `/dev/ttyACM0` or `/dev/ttyACM1`; identify it rather than
assuming the number. For example:

```sh
python3 -m serial.tools.miniterm /dev/ttyACM0 115200
```

Expected startup output begins with:

```text
Pico 2 W ELRS/CRSF reader
UART0 debug: GP0 TX, GP1 RX, 115200 8N1
UART1 ELRS:  GP4 TX, GP5 RX, 420000 8N1
Waiting for CRSF frames...
```

## Host parser test

The CRSF parser has no Pico dependencies, so its packing, CRC rejection, and
channel conversion can be sanity-checked with the host compiler:

```sh
cc -std=c11 -Wall -Wextra -Wpedantic -Isrc tests/test_crsf.c src/crsf.c \
  -o /tmp/test_crsf
/tmp/test_crsf
```

## Pin or behavior changes

UART1 constants, print intervals, and the signal timeout are at the top of
`src/main.c`. Valid UART1 alternatives exist on the RP2350, but both TX and RX
constants and wiring must be changed together.
