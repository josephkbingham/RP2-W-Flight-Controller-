# GASB ONE Bring-Up Log

This is the append-only human verification record. A phase pass is valid only when it identifies the exact firmware commit and records every applicable acceptance result.

## 2026-08-02 — Phase 0 architecture candidate

- Baseline prototype/source commit: `3e2bf9f`
- Hardware connected: none
- Firmware flashed: none
- Sources reviewed completely:
  - `docs/GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx`
  - `docs/TOOLCHAIN.txt`
  - `GASB_ONE_Stepwise_Codegen_Plan.md`
- Generated source extraction: Markdown plus three figures under `docs/generated/`
- Architecture package: architecture/task table/13 diagrams, parameters, risk register, and traceability matrix
- Resolved conflict: enforce corrected ELRS AETR with throttle channel 3 and yaw channel 4
- Safety finding: current prototype UART/GPIO wiring conflicts with the approved board map and must not be used on hardware
- Native prototype test: passed before Phase 0; retained as historical evidence only
- Phase architecture candidate: `bf8e875`
- Phase status: **APPROVED**
- Hardware anomalies: not applicable
- Approval evidence/date: owner replied “approval” on 2026-08-02

### Owner approval checklist

- [x] Pin map and split power architecture accepted
- [x] Corrected AETR mapping accepted
- [x] Core/task/IPC/timing architecture accepted
- [x] State, safety, watchdog, HTTP, configuration, and logging policies accepted
- [x] Parameter defaults and measured-later items accepted
- [x] Risk register and verification ownership accepted
- [x] Phase order and exact Phase 1 scope accepted

## 2026-08-02 — Phase 1 firmware candidate

- Firmware candidate: `4364805badf3`
- Candidate build stamp: `4364805badf3 (clean)`
- Target: `pico2_w`, `rp2350-arm-s`, Arm Cortex-M33
- Windows toolchain: CMake 4.2.3, Ninja 1.13.2, Arm GNU 10.3.1
- Pinned Pico SDK: 2.2.0, `a1438dff1d38bd9c65dbd693f0e5db4b9ae91779`
- Pinned FreeRTOS-Kernel: `4269c69a16f924c11adeedbb31591f6fad9f41b2`
- Pinned Catch2: 3.9.1, `644821ce28cb25d7992a4d0375b1d83214392592`
- Debug Windows configure/build: passed, zero project warnings
- Debug memory: text 55,996 B; data 0 B; BSS 15,284 B; text+data 55,996 B
- Release Windows configure/build: passed, zero project warnings
- Release memory: text 46,984 B; data 0 B; BSS 15,284 B; text+data 46,984 B
- Outputs present in both build directories: ELF, UF2, BIN, HEX, disassembly, linker map, and size report
- WSL native CTest with AddressSanitizer/UndefinedBehaviorSanitizer: 3/3 passed
- Prohibited Arduino dependency/symbol scan: passed
- Hardware connected by implementation agent: none
- Firmware flashed by implementation agent: none
- Owner serial evidence: nine consecutive heartbeat samples reported Core 0 on core 0 and Core 1 on core 1; sequences advanced at approximately 1 Hz and 4 Hz respectively
- Owner stack evidence: Core 0 high-water margin stable at 370 words (1,480 B); Core 1 stable at 481 words (1,924 B)
- SWD diagnostic: Debug Probe enumerated successfully as CMSIS-DAPv2 (`VID:PID 2e8a:000c`), but OpenOCD could not read the RP2350 debug-port ID (`cannot read IDR`)
- SWD rate isolation: the same connection failure occurred at 5,000, 1,000, and 100 kHz, ruling out adapter speed; target power, common ground, SWCLK/SWDIO routing, connector selection, and physical continuity remain to be checked
- SWD target isolation: RP2350 OTP reports `DEBUG_DISABLE=0`, `SECURE_DEBUG_DISABLE=0`, and `SECURE_BOOT_ENABLE=0`; connection also failed in BOOTSEL ROM, ruling out GASB ONE/FreeRTOS and target security configuration
- Probe isolation: Windows USB descriptor reports Debug Probe firmware 2.2.3 (`REV_0223`); update to the current official firmware and retest before treating the probe/cable/target SWD hardware as failed
- SWD root cause: the Debug Probe `D` (SWD) and `U` (UART) connectors were reversed; wiring was corrected by the owner
- Probe update: official Debug Probe firmware 2.3.1 installed and confirmed by Windows descriptor `REV_0231`
- Debug connection retest: OpenOCD exposed its GDB/TCL/telnet ports and an Arm GDB client established a session
- GDB owner verification: debugger halted the RP2350, native USB CDC recovered after continue, and eleven consecutive post-resume samples retained correct core affinity/rates with unchanged 370/481-word stack margins
- SWD flash owner verification: OpenOCD read DPIDR `0x4c013477`, examined both RP2350 Cortex-M33 cores, programmed the candidate ELF, reported `Verified OK`, reset the target, and completed cleanly at 5 MHz
- Native USB flash verification: picotool forced BOOTSEL, loaded the candidate UF2 to 100%, verified flash to 100% with `OK`, and rebooted into the application
- Known limitations: Phase 1 provides only USB build diagnostics and two static SMP heartbeat tasks; all I/O, sensors, state/safety services, CLI, networking, and actuators remain unimplemented
- Owner final confirmation: banner matched the candidate/board/platform, only allowed Phase 1 hardware was connected, and no unresolved anomalies remain
- Phase status: **PASSED**

### Automated acceptance

- [x] Recursive dependency pins match `docs/DEPENDENCIES.md`
- [x] Debug and Release configure/build pass for `pico2_w` / `rp2350-arm-s`
- [x] Required firmware artifacts and size reports are generated
- [x] Native tests and prohibited-Arduino scan pass
- [x] Firmware banner embeds the exact clean candidate commit and dependency/build metadata
- [x] UART stdio is disabled; application GPIO and actuator initialization is absent

### Owner hardware acceptance

- [x] UF2/native-USB picotool load, verify, and application reboot succeeds
- [x] OpenOCD SWD program/verify/reset succeeds with both cores examined and image verified
- [x] GDB stops at `main` and resumes; USB CDC and both heartbeat tasks recover after continue
- [x] USB CDC banner fields match candidate `4364805badf3 (clean)`, `pico2_w`, and `rp2350-arm-s`
- [x] Heartbeat reports Core 0 actual 0 and Core 1 actual 1 repeatedly
- [x] Both reported stack high-water values remain nonzero and stable: 370 and 481 words respectively
- [x] Only the Pico 2 W, native USB, and optional SWD probe were connected; all external modules, actuator power, motor, and propeller remained disconnected
- [x] Anomalies and measured stack values are reported; reversed D/U wiring was corrected and no unresolved anomaly remains

## 2026-08-03 — Phase 2 board health and maintenance mode

- Initial Phase 2 firmware candidate: `3f1f14786f61`; CLI, LED, protected RAM-parameter, watchdog, and safe-output checks were owner-run.
- Final candidate: `ca6ea5ab4b7f (clean)`; includes the verified automatic maintenance-expiry correction from `50f9863` and the Phase 2 serial/documentation assets.
- Target: `pico2_w`, `rp2350-arm-s`, Arm Cortex-M33; USB CDC only.
- Windows Debug and Release builds: passed with zero project warnings; all required ELF, UF2, BIN, HEX, disassembly, linker-map, and size outputs were generated.
- Debug memory: text 66,760 B; data 0 B; BSS 35,580 B; text+data 66,760 B.
- Release memory: text 56,752 B; data 0 B; BSS 35,580 B; text+data 56,752 B.
- WSL native CTest with AddressSanitizer/UndefinedBehaviorSanitizer: 8/8 passed, including the maintenance-expiry boundary and wrapping-timestamp test.
- Console identification: Pico native USB CDC `VID:PID 2E8A:0009` on COM4; Debug Probe UART `VID:PID 2E8A:000C` on COM3 remains unwired by design.
- Owner CLI evidence: `version`, `status`, `health`, `tasks`, and `help` responded on COM4; state was `DISARMED`, all outputs were reported `GPIO_LOW pwm=DISABLED`, and no Wi-Fi/actuator path was active.
- LED owner evidence: GP6 showed the disarmed pulse, the repeated maintenance triple-pulse, and the bounded five-second fast LED test.
- Parameter owner evidence: `watchdog.timeout_ms` was rejected outside maintenance, accepted as 1500 ms inside maintenance, and reported `persistence=RAM_ONLY`.
- Watchdog owner confirmation: enable/disable, intentional watchdog reset, and post-reset `WATCHDOG_TIMEOUT` / `DISARMED` observation passed; no actuator or external power was connected.
- Maintenance-expiry owner evidence on the final candidate: `system.maintenance_timeout_s=30`, followed by `maintenance on`, emitted `notice: maintenance timeout expired; state=DISARMED`; final `status` reported `state=DISARMED`, `state_seq=4`, and `build=ca6ea5ab4b7f`.
- Final task/stack evidence on `ca6ea5ab4b7f`: Core0Startup `0x1` / core 0 / 1,445 words; Core1Service `0x2` / core 1 / 737 words; Watchdog 730 words; Health 912 words; Command 606 words; CLI 799 words. Every reported affinity matched its expected mask and every high-water margin was nonzero.
- Known limitations: no receiver, sensor, network, actuator PWM, persistence, battery, motor, or flight-control function is implemented; this firmware is not flight-ready.
- Phase status: **PASSED**

### Automated acceptance

- [x] Debug and Release target builds pass with warnings as errors and required output artifacts.
- [x] Native ASan/UBSan CTest passes 8/8, including Phase 2 board/state/parameter/command/maintenance tests.
- [x] Final firmware banner embeds `ca6ea5ab4b7f (clean)`.

### Owner hardware acceptance

- [x] Pico native USB CDC console identified separately from the unwired Debug Probe UART.
- [x] Core affinity and all static-task stack high-water values observed on the final candidate.
- [x] Disarmed, maintenance, and LED-test patterns observed on GP6 only.
- [x] Protected RAM-parameter policy, watchdog enable/disable/reset, and maintenance auto-expiry verified.
- [x] No receiver, sensor, battery, actuator rail, ESC, servo, motor, or propeller was connected; output pins remained inhibited.

## 2026-08-03 — Phase 3 HTTP maintenance implementation candidate

- Candidate state: implementation working tree; clean candidate commit will be recorded after review.
- Target: `pico2_w`, `rp2350-arm-s`, native Pico SDK 2.2.0, FreeRTOS SMP, lwIP `NO_SYS=0`.
- Implemented: Core 0 CYW43/lwIP startup and affinity, WPA2 AP at `192.168.4.1`, bounded two-lease DHCP, two-client read-only HTTP server without a second web login, fixed request/response workspaces, parser limits, immutable maintenance snapshots, 5 Hz SSE, compiled offline dashboard, CLI Wi-Fi lifecycle, redacted RAM-only credentials, heap/HTTP/Core 0 timing telemetry, and `docs/HTTP_API.md`.
- Windows Debug build: passed with zero project warnings; ELF/UF2/BIN/HEX/disassembly/MAP/size report generated.
- Debug memory after the dashboard startup correction: text 409,636 B; data 0 B; BSS 149,180 B; text+data 409,636 B.
- Windows Release build: passed with zero project warnings; all required artifacts generated.
- Release memory after the dashboard startup correction: text 413,496 B; data 0 B; BSS 149,184 B; text+data 413,496 B.
- Native ASan/UBSan CTest: 15/15 passed, including dashboard task-before-SSE ordering, JSON escaping/numeric/exhaustion, HTTP request traversal/limits, route safety, Wi-Fi armed-transition policy, secret string policy, and all Phase 2 regression contracts.
- Prohibited Arduino dependency/symbol scan: passed as part of native CTest.
- Build-host note: the first wireless build used the official Raspberry Pi `pico-sdk-tools` 2.2.0 Windows `pioasm` package because this host has no Windows C++ compiler; firmware still uses the repository-pinned SDK and Arm toolchain.
- Hardware connected by implementation agent: none.
- Firmware flashed by implementation agent: no.
- Owner network evidence: two devices received DHCP leases `192.168.4.16` and `192.168.4.17`; DHCP requests were acknowledged without an observed delay. The dashboard, API, CLI comparison, task affinity, and 5 Hz event display were reported good on phone and PC.
- Owner latency evidence: four direct dashboard requests completed in 45.089, 34.233, 19.522, and 20.632 ms. The initial multi-device dashboard delay was traced to task-fetch/SSE slot ordering; the corrected task-before-SSE build was flashed and reported working well.
- Owner parser/client-limit evidence: `400`, `405`, `408`, `413`, and `429` responses were reported with the expected behavior. Captured `400` and `405` bodies were `bad_request` and `method_not_allowed` respectively.
- Owner load/lifecycle evidence: a five-minute two-client load test and `wifi off`, `wifi on`, and `wifi arm-test` were reported passing. Numeric timing, heap, and stack results from that run were not supplied for this record.
- Waiver: on 2026-08-04 the owner explicitly waived every remaining Phase 3 check and directed work to continue to Phase 4. Credential-redaction evidence, SSE disconnect/reconnect evidence, output-pin measurements, exact load maxima, and a clean post-commit firmware-banner observation therefore remain unverified.
- Known limitations: bootstrap credentials are RAM-only and return after reboot until Phase 5 persistence exists. Phase 3 deliberately has no HTTP mutation or flight-control route.
- Phase status: **OWNER-WAIVED EXIT — NOT A FULL PHASE PASS**.

### Automated acceptance

- [x] Debug and Release target builds pass with warnings as errors and all required artifacts.
- [x] Native ASan/UBSan suite and no-Arduino scan pass.
- [x] JSON writer reports exhaustion; parser corpus covers request-line/header capacity, terminator, method, and traversal failures.
- [x] Route and state-policy invariants compile and pass natively.
- [x] Password parameters are maintenance-gated and programmatic reads distinguish strings from numeric values; all render paths redact secrets.

### Owner hardware acceptance

- [x] AP WPA2 association and two-client DHCP leases owner-verified.
- [x] Offline dashboard, API, and 5 Hz SSE display owner-verified against CLI snapshots.
- [x] `400/405/408/413/429` limit responses owner-reported passing.
- [x] Network task affinities/priorities and nonzero stack margins owner-reported good; exact values were not supplied.
- [x] Five-minute two-client load owner-reported stable; maxima were not supplied.
- [x] `wifi off`, `wifi on`, and `wifi arm-test` lifecycle owner-reported passing.
- [ ] Wi-Fi secret absence from config/API/serial output — **owner-waived**.
- [ ] SSE disconnect/reconnect behavior — **owner-waived**.
- [ ] Only approved hardware connected and GP2/GP4/GP5/GP7 measured low — **owner-waived**.
