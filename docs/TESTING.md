# GASB ONE Testing

This document covers **how** tests are run and what counts as evidence. **What** is tested in each
phase — and which checks are automated (`[A]`), semi-automated (`[S]`), or manual bench observation
(`[M]`) — is defined ahead of time in [`PHASE_PLAN.md`](PHASE_PLAN.md).

Only `[A]` items run headless with no hardware and no human judgement. Everything else needs the
owner and the bench, and no amount of green `[A]` results substitutes for them.

## Native tests

```sh
cmake --preset native-test
cmake --build --preset native-test
ctest --preset native-test
```

GCC/Clang native tests use AddressSanitizer and UndefinedBehaviorSanitizer. Catch2 tests project-owned hardware-independent contracts and, in later phases, parsers, calibration, state machines, mixer, controllers, AHRS replay, and log codecs.

The `no_arduino_dependencies` CTest scans project source/configuration for prohibited Arduino includes, `.ino` references, Arduino-style GPIO calls, and `setup()`/`loop()` entry points. Documentation and pinned third-party sources are intentionally outside that scan.

## Firmware validation

Every phase requires Debug and Release target builds with project warnings as errors, generated output/size reports, and phase-specific embedded checks. Hardware-independent behavior is not accepted solely from target execution when it can be exercised natively.

## Evidence policy

Report actual commands, pass/fail counts, compiler warnings, output sizes, stack high-water marks once available, timing data once the flight loop exists, and known limitations. Hardware checks are owner-run and recorded against the exact clean firmware commit before a phase pass tag is created.
