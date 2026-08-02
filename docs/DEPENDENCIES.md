# Dependency Manifest

All firmware dependencies are exact Git submodules. Builds must fail rather than silently use an unpinned substitute.

| Component | Repository | Exact commit | License | Purpose | Local modifications |
|---|---|---|---|---|---|
| Pico SDK 2.2.0 | `https://github.com/raspberrypi/pico-sdk.git` | `a1438dff1d38bd9c65dbd693f0e5db4b9ae91779` | BSD-3-Clause plus component licenses | RP2350 hardware/runtime, TinyUSB, build tooling | None |
| FreeRTOS-Kernel | `https://github.com/FreeRTOS/FreeRTOS-Kernel.git` | `4269c69a16f924c11adeedbb31591f6fad9f41b2` | MIT | SMP scheduler/kernel | None |
| FreeRTOS community ports | Kernel recursive submodule | `bae4c7aa19009825ba48071a8fe25dcb8be84880` | Per-port; RP2350 Arm port BSD-3-Clause | RP2350 Arm non-TrustZone SMP port | None |
| FreeRTOS partner ports | Kernel recursive submodule | `abc22103e1e6634b33457d4127bff1ab62f27f90` | Per-port | Kernel-recorded recursive dependency; unused by target | None |
| Catch2 3.9.1 | `https://github.com/catchorg/Catch2.git` | `644821ce28cb25d7992a4d0375b1d83214392592` | Boost Software License 1.0 | Native C++17 test runner/assertions | None |
| CYW43 driver | Pico SDK recursive submodule | `dd7568229f3bf7a37737b9e1ef250c26efe75b23` | BSD-3-Clause | Future Pico 2 W radio support | None |
| lwIP | Pico SDK recursive submodule | `77dcd25a72509eb83f72b033d219b1d40cd8eb95` | BSD-style lwIP license | Future `NO_SYS=0` TCP/IP stack | None |
| TinyUSB | Pico SDK recursive submodule | `86ad6e56c1700e85f1c5678607a762cfe3aa2f47` | MIT | USB CDC console/reset interface | None |
| Mbed TLS | Pico SDK recursive submodule | `107ea89daaefb9867ea9121002fbbdf926780e98` | Apache-2.0 | SDK-recorded networking dependency; not linked in Phase 1 | None |
| Mbed TLS framework | Mbed TLS recursive submodule | `94599c0e3b5036e086446a51a3f79640f70f22f6` | Apache-2.0 | Mbed TLS build/test framework recorded recursively; unused by target | None |
| BTstack | Pico SDK recursive submodule | `501e6d2b86e6c92bfb9c390bcf55709938e25ac1` | See component license | SDK-recorded wireless dependency; Bluetooth unused | None |

## Update procedure

1. Open a dedicated dependency-update change; never update during an unrelated flight feature.
2. Review upstream release notes, licenses, port/submodule changes, and RP2350/Pico 2 W compatibility.
3. Check out proposed exact commits and initialize recursively.
4. Re-run native tests, Debug/Release/Size target builds, dual-core affinity tests, SWD/USB flashing, and all hardware regression gates reached so far.
5. Record binary size/timing changes and the complete recursive `git submodule status --recursive` output.
6. Commit the new gitlinks and this manifest together. No branch name is a dependency version.

FatFs and any AHRS reference are not dependencies yet. They receive their own license/provenance review in the phase that introduces them.
