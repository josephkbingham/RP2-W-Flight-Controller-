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
