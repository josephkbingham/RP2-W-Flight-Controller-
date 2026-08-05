# Building GASB ONE

## Supported workflow

Windows 10/11 with the official Raspberry Pi Pico VS Code extension is authoritative for firmware build, flash, and debug. Linux/WSL is supported for native tests. CMake configuration is portable and contains no developer-specific absolute path.

Required tools are CMake 3.22 or later, Ninja, Git, an Arm GNU Embedded toolchain supported by Pico SDK 2.2.0, picotool, OpenOCD with `target/rp2350.cfg`, GDB, and Python/pyserial for the serial-monitor task.

Initialize dependencies once:

```sh
git submodule update --init --recursive
git submodule status --recursive
```

The project always imports `third_party/pico-sdk` and `third_party/FreeRTOS-Kernel`. An extension-managed SDK cannot silently replace them.

## Local environment

Put Ninja and CMake on `PATH`. Set these outside the repository or in an ignored `CMakeUserPresets.json`:

- `PICO_TOOLCHAIN_PATH`: directory containing `arm-none-eabi-gcc` and `arm-none-eabi-gdb`.
- `PICO_OPENOCD_PATH`: OpenOCD installation root or its executable directory.
- `picotool_DIR`: directory containing the installed picotool CMake package when Pico SDK cannot discover it.
- `pioasm_DIR`: optional directory containing the Pico SDK 2.2.0 `pioasmConfig.cmake` and executable;
  needed for the first CYW43 build when no Windows host C++ compiler is installed. The official
  Pico extension / `pico-sdk-tools` package supplies it.
- `GASB_DEBUG_PROBE_SERIAL`: optional probe serial when more than one CMSIS-DAP probe is connected.
- `GASB_SERIAL_PORT`: optional documentation/convenience value; VS Code prompts for the actual USB CDC port.

Example ignored user preset shape:

```json
{
  "version": 3,
  "configurePresets": [
    {
      "name": "local-debug",
      "inherits": "debug",
      "environment": {
        "PICO_TOOLCHAIN_PATH": "C:/path/to/arm-toolchain/bin",
        "PICO_OPENOCD_PATH": "C:/path/to/openocd",
        "GASB_DEBUG_PROBE_SERIAL": ""
      },
      "cacheVariables": {
        "picotool_DIR": "C:/path/to/picotool-package"
      }
    }
  ]
}
```

## Host ports and probe identity

Two Raspberry Pi USB devices are present on this bench, and each exposes a COM port. **Only one of
them is the GASB ONE console.** Picking the wrong one produces a port that opens successfully and
never prints anything.

| Device | USB VID:PID | Windows COM | Use |
|---|---|---|---|
| Pico 2 W native USB CDC (`pico_stdio_usb`) | `2E8A:0009` interface 0 | **COM4** | **The GASB ONE CLI and boot banner.** This is the serial port for all bench work. |
| Pico 2 W BOOTSEL mass storage | `2E8A:0003` | *(no COM)* | UF2 drag-and-drop recovery. |
| Debug Probe CMSIS-DAP v2 | `2E8A:000C` interface 0 | *(no COM)* | **SWD.** OpenOCD/GDB flash and debug. Not a serial port. |
| Debug Probe "U" UART bridge | `2E8A:000C` interface 1 | COM3 | **Unused by design — leave unwired.** Both RP2350 UARTs are allocated (UART0 = CRSF, UART1 = GPS), so no debug UART exists. Opening COM3 will show nothing forever. |

Observed serial numbers on this bench (informational; nothing is hard-coded from them):

- Debug Probe: `E6647C74037FB130`
- Pico 2 W: `903AD22B0A0F5D8D`

**COM numbers are not stable.** Windows reassigns them when a device enumerates on a different port.
Resolve the console by VID:PID instead of trusting COM4:

```powershell
pwsh -File tools/gasb_serial.ps1          # print the resolved port
pwsh -File tools/gasb_serial.ps1 -Open    # resolve and open a 115200 monitor
```

The same helper backs the `GASB: Serial Monitor` VS Code task, which needs no port argument. Use
`GASB: Serial Monitor (choose port)` only when the automatic resolution cannot decide.

### SWD is not a serial port

SWD runs over the probe's CMSIS-DAP interface, not over a COM port. Its wiring is the Pico's 3-pin
JST-SH edge connector — **SWCLK — GND — SWDIO** — into the probe's **"D"** port. With the jumper
breakout: orange = SWCLK, black = GND, yellow = SWDIO. Reversing the probe's "D" and "U" connectors
produces OpenOCD's `cannot read IDR`; that exact mistake cost a debugging session during Phase 1 and
is recorded in `docs/BRING_UP_LOG.md`.

OpenOCD listens on its standard host ports while a debug session is live: GDB `3333`, telnet `4444`,
TCL `6666`. Cortex-Debug drives these for you through the `GASB: Debug RP2350 with Debug Probe`
launch configuration.

Set `GASB_DEBUG_PROBE_SERIAL` only if a second CMSIS-DAP probe is ever connected; with one probe
attached OpenOCD selects it unambiguously. List connected probes with:

```powershell
Get-CimInstance Win32_PnPEntity | Where-Object { $_.DeviceID -match 'VID_2E8A' } |
  Select-Object Name, DeviceID
```

Baud rate is irrelevant on a USB CDC port — the Pico ignores it — but tools require a value, so the
project uses `115200` everywhere for consistency.

## Presets and commands

```sh
cmake --preset debug
cmake --build --preset debug

cmake --preset release
cmake --build --preset release

cmake --preset size
cmake --build --preset size

cmake --preset native-test
cmake --build --preset native-test
ctest --preset native-test
```

Optional `hardware-debug` and `logging-instrumented` presets create isolated build directories for later phase instrumentation.

Project code compiles with warnings as errors: `-Wall -Wextra -Wpedantic -Wconversion -Wshadow -Wdouble-promotion -Wformat=2 -Wundef`. C++ firmware also uses `-fno-exceptions -fno-rtti`. Third-party targets do not inherit the project warning policy.

## Firmware outputs

The selected firmware build directory contains:

- `gasb_one.elf` for GDB/SWD.
- `gasb_one.uf2` for BOOTSEL drag-and-drop.
- `gasb_one.bin` and `gasb_one.hex`.
- `gasb_one.dis` disassembly.
- `gasb_one.elf.map` linker map.
- `gasb_one.size.txt` Berkeley size report.
- `compile_commands.json`.

## Flash and debug

```sh
cmake --build --preset flash-usb   # picotool through native USB
cmake --build --preset flash-swd   # OpenOCD through Debug Probe SWD
cmake --build --preset flash       # try USB, then SWD
```

The SWD target uses `interface/cmsis-dap.cfg`, `target/rp2350.cfg`, and 5000 kHz by default. Override `GASB_OPENOCD_ADAPTER_SPEED` at configure time if wiring requires it. Probe selection is optional and parameterized; no serial is committed.

The `GASB: Debug RP2350 with Debug Probe` VS Code launch configuration obtains GDB and OpenOCD from the official Raspberry Pi Pico extension. It does not require `PICO_TOOLCHAIN_PATH` or `PICO_OPENOCD_PATH` to be inherited by the VS Code process. Build the Debug preset first, select that launch configuration in Run and Debug, and press F5.

UF2 remains the recovery path: build Debug, hold BOOTSEL while connecting native USB, and copy `build/debug/gasb_one.uf2` to the `RPI-RP2` volume.
