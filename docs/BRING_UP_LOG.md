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

## 2026-08-04 — Phase 4 CRSF input implementation candidate

- Base: Phase 3 implementation commit `106832334b7a`; Phase 3 owner-waived evidence remains identified above.
- Candidate state: Phase 4 working tree; no owner hardware result or phase pass is claimed.
- Implemented: UART0 GP1 RX / GP0 TX at 420000 baud, 8N1, non-inverted full duplex; fixed 1024-byte drop-newest SPSC ISR ring; Core 0 priority-13 `RcInput` task; sliding CRSF resynchronizer; CRC-8/DVB-S2 validation; packed 16-channel and link-statistics decoding; timestamped whole-snapshot publication; 300 ms frame-age link-loss; configurable AETR map, arm hysteresis/mode thresholds, and RAM-only per-channel calibration; CLI/API/SSE/dashboard diagnostics; synthetic/corrupt-frame sender and corpus.
- Safety boundary: decoded ch5 arm and ch6 mode are report-only. Every arm request remains rejected and no PWM, servo, ESC, motor, sensor, or flight-control path is enabled.
- Native ASan/UBSan CTest: 27/27 passed, including CRC vector, channel endpoint/alternating patterns, conversion boundaries, complete-only publication, corrupt/truncated/garbage/back-to-back/split framing, link decoding, mapping/calibration/deadband/reversal/expo, range rejection, exact timeout boundary, ring overflow/order, JSON fixed-point output, route/dashboard contracts, and Phase 2/3 regressions.
- Owner load evidence reduced the original 2048-word HTTP task to a 71–75 word minimum margin. The candidate therefore increases only that static task allocation to 2560 words; the two-client load and `tasks` check must be repeated on the rebuilt image.
- Windows Debug build: passed with project warnings as errors; text 425,344 B, data 0 B, BSS 157,488 B.
- Windows Release build: passed with project warnings as errors; text 431,936 B, data 0 B, BSS 157,492 B.
- Required ELF/UF2/BIN/HEX/disassembly/MAP/size artifacts were generated in both target build directories.
- `tools/send_test_crsf.py --dry-run` produced the committed centered-channel, link-statistics, and corrupt-CRC vectors.
- Hardware connected by implementation agent: none. Firmware flashed by implementation agent: no.
- Known limitations at candidate build time: live RP3 UART electrical behavior, task stack margin, real receiver frame rate/counters, transmitter-off timeout/recovery, live LQ/RSSI values, dashboard/API/CLI agreement, corrupt-frame adapter injection, and the ten-minute overflow/resync run required owner bench verification; partial owner results are recorded below. CRSF telemetry TX remains reserved for Phase 9.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER BENCH CHECKLIST PENDING**.

## 2026-08-08 — Phase 6/7 deferral and GPS progression

- Owner deferred the remaining Phase 6 battery hardware checks while building the divider circuit.
  They remain open and are neither waived nor passed.
- Owner directed progression to GPS. Phase 7 BMP388 work is therefore deferred with no
  implementation or acceptance claim.
- Phase 8 GPS implementation may proceed without GPS hardware connected; hardware evidence will be
  collected later against the resulting candidate.

### 2026-08-05 — Phase 4 owner bench evidence (partial)

- RP3 connected over CRSF at 420000 baud; valid channel and link-statistics snapshots were observed with 0–3 ms frame age and 100% LQ at close range.
- Corrected AETR routing was observed: roll ch1, pitch ch2, throttle ch3, yaw ch4. Primary endpoints were approximately 989–2010 us; throttle low was 1031 us.
- Arm switch passed: ch5 999 us reported `arm_high=NO`; ch5 2000 us reported `arm_high=YES`. It remained report-only with no arming or output action.
- Three-position mode switch passed: ch6 reported `LOW`, `MIDDLE` at 1508 us, and `HIGH` at 2000 us.
- Transmitter-off test passed: `link_lost=YES` at 9267 ms frame age. Recovery passed without reboot: `link_lost=NO` with 0–3 ms age and an advancing sequence.
- Sustained receiver evidence reached 408194 valid RC frames with one cumulative CRC error, zero length errors, zero range rejections, zero ring overflows, and a stable resync count of 2789 during the final connected interval.
- The original 2048-word HTTP stack reproduced a 75-word minimum margin under two-device HTTP load. After increasing it to 2560 words and rebuilding, the same owner-reported two-device load left 583 words (2332 bytes). Other task margins remained nonzero; no further stack increase is indicated.
- Waiver: on 2026-08-05 the owner explicitly waived every remaining Phase 4 check and authorized progression. The unmixed-axis isolation capture, RSSI/LQ distance trend, dashboard/API/CLI agreement, corrupt-frame adapter injection, and ten-minute counter run on the final rebuilt image therefore remain unverified.
- Phase status: **OWNER-WAIVED EXIT — NOT A FULL PHASE PASS**.

## 2026-08-05 — Phase 5 parameter-persistence implementation candidate

- Base: Phase 4 owner-waived working tree; the earlier waived evidence remains identified above.
- Candidate state: Phase 5 working tree; no owner hardware result or phase pass is claimed.
- Implemented: fixed 4 MiB flash map with a 2 MiB active-image linker ceiling, future OTA reserve,
  two final 4 KiB configuration sectors, canonical stable-ID TLV payload, versioned/length-bounded
  header, revision and complement, CRC-32, wrap-safe newest-valid selection, supported-version
  migration, unknown-ID accounting, safe-default fallback, explicit acknowledgement interlock,
  pending-save labels, SDK FreeRTOS-SMP-safe non-active-slot writes centralized in
  `ConfigurationTask`, read-back validation, and Debug-only A/B/both corruption hooks.
- Native ASan/UBSan CTest: 35/35 passed. Phase 5 coverage includes every canonical value type and
  RC calibration field, CRC vector, record/header corruption, malformed/duplicate/wrong-type TLVs,
  old-version default migration, unknown IDs, revision wrap, stable-ID uniqueness, exact flash
  offsets, and armed/default-fault save policies.
- Windows Debug and Release builds passed with project warnings as errors and the Phase 5 linker
  assertions. After the first-save stack correction, Debug: text 449,256 B, data 0 B, BSS
  161,060 B. Release: text 452,704 B, data 0 B, BSS 161,064 B. Required ELF/UF2 and size artifacts
  were generated.
- Hardware connected or flashed by implementation agent: none.
- Owner bench checks pending: persistence across power cycle, simulated armed-save rejection,
  single- and dual-slot corruption recovery, explicit acknowledgement behavior, five interrupted
  saves, complete persistence labels, and task stack margin.
- First owner save attempt: blank slots and the acknowledgement behaved as expected, but the board
  disappeared from COM4 before reporting save completion. Review found that the write path could
  hold multiple approximately 1.7 KiB complete configuration images on the 1,280-word task stack.
  The candidate was corrected to use one backend-owned static scratch image, sequential slot
  validation, and a 1,536-word Configuration task stack. The corrected candidate passed 35/35
  native tests plus Debug and Release target builds; repeat owner flash/save evidence is pending.
- Corrected-candidate owner evidence: the interrupted first attempt had produced a complete valid
  slot A at revision 1. After flashing the corrected candidate, it selected A with no defaults fault
  or arming interlock. One further `config save` produced valid slots A and B, selected B at revision
  2, and reported no dirty/default/migration state. The Configuration task retained 1,219 free
  stack words after the real write; every reported task affinity matched and every task margin was
  nonzero.
- Persistence owner evidence: `http.sse_hz` changed from its saved value to 4 and reported
  `PENDING_SAVE`; `config save` wrote slot A revision 3 with full redundancy. After a commanded
  reboot and COM4 re-enumeration, the value returned as `http.sse_hz=4 persistence=SAVED`; both
  slots remained valid, A revision 3 was selected, and dirty/default/migration/arming-block states
  were all clear.
- 2026-08-06 automated-over-COM4 owner-hardware session: native Windows pyserial drove the Debug
  firmware CLI while checking every expected response before advancing. The simulated ARMED-save
  policy rejected the operation and left both slots at revision 3, proving the flash backend was not
  invoked.
- Slot A recovery passed: after synchronizing both copies at `http.sse_hz=4`, slot B revision 4 was
  active; the Debug corruption hook invalidated A with `MAGIC`. B remained valid and selected, the
  value remained `SAVED`, and configuration health reported `DEGRADED`, both immediately and after
  a commanded reboot.
- Slot B recovery passed: a save restored A at revision 5, then the Debug hook invalidated B with
  `MAGIC`. A remained valid and selected, the value remained `SAVED`, and configuration health
  reported `DEGRADED`, both immediately and after reboot.
- Dual corruption passed: redundancy was first restored through B revision 6. Corrupting both slots
  produced `active=NONE`, safe default `http.sse_hz=5 persistence=DEFAULT_FAULT`,
  `arming_blocked=YES`, and configuration health `FAILED`. `config save` was rejected before
  acknowledgement both immediately and after reboot. After explicitly acknowledging defaults and
  restoring `http.sse_hz=4`, two saves rebuilt A revision 1 and B revision 2; health returned to
  `OK` with full redundancy and no dirty/default/migration/arming-block state.
- Full persistence-label check passed: `config list` returned exactly 118 implemented parameter and
  RC-calibration lines; all 118 ended in `persistence=SAVED`. The Wi-Fi password appeared only as
  `<redacted>` and its default plaintext was absent. Final Configuration stack margin remained
  1,219 words; every reported task stack margin was nonzero.
- Power-interruption attempts reached clean boots with both slots valid (latest observed active A,
  revision 7), showing that each flash write had completed before USB power was removed. These do
  not count as interrupted writes.
- Waiver: on 2026-08-07 the owner stated that the five physical USB power removals during the active
  flash-write window could not be performed and explicitly directed progression to Phase 6. This
  required test therefore remains unverified and is waived rather than marked as passed.
- Phase status: **OWNER-WAIVED EXIT — NOT A FULL PHASE PASS**.

## 2026-08-07 — Phase 6 battery-monitor implementation candidate

- Base: Phase 5 owner-waived exit; the unverified physical save-interruption test remains recorded
  above and is not retroactively claimed as passed.
- Implemented: `BatteryTask` pinned to Core 0 at priority 9 and 25 Hz, GP28/ADC2 acquisition with
  16-sample oversampling, configurable first-order low-pass filtering, calibrated pack voltage,
  per-cell voltage, warning/critical hysteresis, and explicit disconnected, over-range, and stuck
  faults behind `IBatteryMonitor`.
- Added six stable-ID battery parameters. Decimal values are represented canonically as integer
  thousandths, and flash format version 3 migrates existing Phase 5 version-2 records by supplying
  battery defaults and reporting `migration_pending` until they are saved.
- Added CLI `battery` and `cal battery <multimeter_voltage_v>`, read-only
  `GET /api/v1/battery`, SSE battery publication, dashboard battery card, Battery health, and task
  diagnostics. Calibration is rejected for an invalid ADC reading or a solved scale outside
  4.000–7.000.
- Native ASan/UBSan verification: 39/39 tests passed, including scale/per-cell math, calibration
  solving, filter settling, warning/critical hysteresis, disconnected, over-range, stuck,
  noisy-valid classification, and Phase 5 version-2 migration.
- RP2350 Debug and Release target builds passed with project warnings as errors. Debug size: text
  502,660 B, data 0 B, BSS 164,792 B. Release size: text 459,088 B, data 0 B, BSS 164,752 B. The
  2 MiB active-image linker ceiling remains satisfied.
- Hardware connected or flashed by implementation agent: none. Every Phase 6 owner bench item
  remains pending; no voltage-accuracy or hardware-fault claim is made.
- First owner no-divider observation: a physically floating GP28 produced approximately 800 counts
  / 0.622 V at the ADC and was initially reported as a valid 3.449 V pack. The classifier was
  tightened so any reading below 2.5 V/cell is `DISCONNECTED`; this range is already below every
  supported critical threshold. The owner disconnect test now keeps R2 attached so GP28 cannot
  float.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER BENCH CHECKLIST PENDING**.

## 2026-08-08 — Phase 8 GPS implementation candidate

- Phase 6 owner battery checks remain deferred and Phase 7 BMP388 remains deferred; neither is
  claimed as passed or waived by this progression.
- Implemented UART1 GP9 RX/GP8 TX at persisted 9600 baud by default, a 512-byte ISR-to-task SPSC
  ring, bounded 96-byte NMEA assembly, mandatory XOR checksum, `$` resynchronization, and RMC/GGA
  extraction behind `IGps`. GSA/GSV/VTG and other sentences are counted and skipped.
- Added a Core 0 priority-9 `Gps` task, timestamped fix publication, present/no-fix/stale health,
  CLI `gps`, read-only `GET /api/v1/gps`, compact SSE GPS data, and a phone dashboard GPS card.
- Added `gps.baud` and `gps.stale_ms`; flash format version 4 accepts/migrates the owner’s existing
  version-3 slots with safe GPS defaults until two later saves restore canonical redundancy.
- Native ASan/UBSan CTest passed 46/46. GPS coverage includes valid/bad checksums, RMC/GGA values,
  empty/no-fix fields, southern/western coordinates, negative altitude, line overflow, split input,
  garbage resync, skipped sentences, mutation/random-byte recovery, stale timing, route registration,
  dashboard presence, and version-3 migration.
- RP2350 Debug and Release target builds passed with warnings as errors. Debug: text 511,384 B,
  data 0 B, BSS 171,872 B. Release: text 463,504 B, data 0 B, BSS 171,832 B. The active-image
  2 MiB ceiling remains satisfied. Debug UF2: `build/debug/gasb_one.uf2`.
- No firmware was flashed and no GPS hardware result is claimed. All Phase 8 owner bench items,
  including absent-at-boot, indoor no-fix, outdoor fix, walk, unplug/replug, and CLI/API/UI agreement,
  remain pending.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER GPS BENCH CHECKLIST PENDING**.

## 2026-08-09 — Phase 8 owner GPS evidence (partial)

- UART1 received sustained checksum-valid NMEA with no parser or transport faults. The supplied
  captures reached 32,375,174 bytes and 567,528 complete lines with zero checksum errors, malformed
  sentences, line overflows, resynchronizations, or UART-ring overflows.
- The receiver first demonstrated an honest present/no-fix state: RMC/GGA counters advanced while
  `valid=NO`, `sequence=0`, and no coordinates were published.
- A subsequent fresh fix reported `valid=YES`, approximately 0.5 s fix age, five satellites,
  HDOP 3.040, positive altitude, and decoded ground speed/time. The owner confirmed that the
  coordinates matched the actual location. Exact coordinates are intentionally omitted from this
  potentially public repository.
- The owner reported that the movement response, unplug-to-stale and replug recovery, and agreement
  among CLI `gps`, `/api/v1/gps`, and the phone dashboard all passed.
- The owner removed GPS power and reported a short reacquisition. The subsequent capture contained
  20 RMC and 20 GGA epochs with 24 valid-fix publications, six satellites, HDOP 1.410, and an 82 ms
  current-fix age. At the default 1 Hz navigation rate, those counters imply an estimated warm-start
  time-to-first-fix of approximately 8–20 seconds; this was not stopwatch-timed and is recorded as
  an estimate.
- Remaining formal evidence: boot once with the GPS entirely disconnected and verify clean
  `NOT_PRESENT` with no boot delay.
- Phase status: **OWNER HARDWARE PARTIAL PASS — ABSENT-AT-BOOT CHECK PENDING**.

## 2026-08-09 — Phase 8 final owner exit

- The board booted normally with the GPS entirely disconnected. CLI `gps` reported
  `present=NO`, `valid=NO`, `sentence=NONE`, sequence zero, and zero byte, sentence, checksum,
  parser, line-overflow, resynchronization, and UART-ring counters.
- Health reported GPS `NOT_PRESENT` with zero GPS faults. Board, both cores, CLI, watchdog, output,
  Wi-Fi, and HTTP remained healthy. RC `STALE` and Battery `FAILED` reflect intentionally absent
  deferred hardware; Configuration `DEGRADED` reflects the expected version-3 to version-4
  migration/redundancy state. None was caused by GPS absence.
- All Phase 8 automated and owner items are complete. Coordinates were owner-confirmed but are not
  retained in this potentially public repository. Warm-start TTFF is recorded as an estimated
  8–20 seconds rather than a stopwatch measurement.
- Phase status: **PHASE 8 PASSED — PROCEED TO PHASE 9 CRSF TELEMETRY**.

## 2026-08-09 — Phase 7 BMP388 retrofit implementation candidate

- The owner resumed the previously deferred Phase 7 and will install a BMP388 breakout. Phase 8
  GPS remains passed; the retrofit does not remove or weaken its implementation or evidence.
- Added a Core 0 priority-10 `Barometer` task at 50 Hz, I2C0 GP20/GP21 at 400 kHz, probing at
  `0x76` and `0x77`, chip-ID `0x50` enforcement, 21-byte factory-calibration decoding, Bosch
  floating-point compensation, configurable oversampling/ODR/IIR, pressure/temperature, explicit
  relative-altitude zero, a 250-sample pressure-noise window, plausibility/jump rejection, 5 ms
  transaction limits, bounded bus recovery, reconnect retry, and diagnostic counters.
- Added CLI `baro` and `baro zero`, Barometer health/task reporting, read-only
  `GET /api/v1/barometer`, compact SSE data, and a phone dashboard card. HTTP task and response
  capacities increased from 3072 to 3584 words/bytes respectively to retain diagnostic margin.
- Added five stable BMP388 parameters. Flash format version 5 safely migrates versions 1–4 with
  BMP388 defaults; two later saves restore full canonical redundancy.
- Native ASan/UBSan CTest passed 54/54. Coverage includes Bosch compensation, altitude direction
  and zeroing, noise accumulation, wrong/absent chip, plausibility/jump rejection, stale timing,
  timeout → recovery → `DEGRADED` → `FAILED` → reconnect recovery, routes/dashboard, and version-4
  migration. The Windows RP2350 Debug target build passed with warnings as errors: text 527,504 B,
  data 0 B, BSS 179,884 B. Debug UF2: `build/debug/gasb_one.uf2`.
- No hardware result is claimed yet. The owner must record measured noise, actual address, pull-up
  arrangement, pressure sanity, altitude direction/zero, unplug behavior, and replug recovery.
- Initial owner hardware evidence found a healthy device at `0x77` with chip ID `0x50`, successful
  calibration/configuration transactions, zero bus errors/timeouts, Barometer stack margin 881
  words, and HTTP margin 1059 words. It also exposed an invalid initial default: 50 Hz with 8×
  pressure/2× temperature oversampling exceeded the 20 ms conversion period, producing no
  data-ready samples. Defaults were corrected to 4×/1× and cross-field timing validation was added;
  owner measurement evidence remains pending a corrected-configuration reboot.
- The 4×/1× hardware retry then produced one valid compensated sample (100867.53 Pa, 26.150 °C)
  before remaining not-ready, with no bus errors, timeouts, bad IDs, or rejected samples. This
  proves the wiring, calibration read, raw-data burst, and compensation path but does not pass
  continuous sampling. The next candidate now follows Bosch's initialization sequence by checking
  command-ready, issuing soft reset, waiting 2 ms, then loading calibration/settings. It verifies
  masked OSR/ODR/IIR/PWR_CTRL readbacks and reports live status/error/config registers through CLI
  and HTTP; stalled sampling refreshes these diagnostics about once per second. Native ASan/UBSan
  remains 54/54, and fresh Debug and Release RP2350 builds pass. Continuous hardware sampling is
  still pending owner retest and is not claimed as fixed until that evidence arrives.
- Corrected-candidate owner evidence passes continuous sampling. Two captures advanced from
  sequence/sample 11,590 to 12,397 with 13–19 ms age, while pressure remained plausible at
  100913.76–100915.08 Pa and temperature at 26.599–26.602 °C. The 250-sample noise window measured
  1.18–1.19 Pa RMS. There were zero bus errors, timeouts, bad IDs, configuration errors,
  plausibility rejections, jump rejections, or recoveries. The sensor remained `READY`/valid at
  address `0x77`; live readback was exactly status `0x70`, error `0x00`, PWR_CTRL `0x33`, OSR
  `0x02`, ODR `0x02`, and CONFIG `0x04`.
- Health reports Barometer `OK`. Its `faults=1` value is the intentionally cumulative count of one
  earlier startup `STALE` transition, not a current fault. All task margins remain positive;
  Barometer retained 863 free words and HTTP retained 711 free words in this capture. Phase 7
  remains open only for pressure/altitude/zero, unplug/replug, API/dashboard agreement, and the
  breakout pull-up finding.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER PHASE 7 BENCH CHECKLIST PENDING**.

## 2026-08-09 — Phase 7 final owner exit

- The owner confirmed that every remaining Phase 7 bench check passed: local pressure sanity,
  `baro zero`, approximately one-metre lift direction/magnitude, mid-run unplug isolation,
  no-reboot replug recovery, and agreement among CLI, HTTP API, and phone dashboard.
- The stationary 250-sample pressure-noise result is 1.18–1.19 Pa RMS. The detected BMP388 address
  is `0x77`, and the owner confirmed that the breakout carries onboard SDA/SCL pull-up resistors.
- Automated evidence remains native ASan/UBSan 54/54 plus successful Debug and Release RP2350
  builds. The corrected hardware run sustained 50 Hz sampling with zero bus, timeout,
  configuration, plausibility, jump, and recovery errors before the deliberate fault tests.
- Phase status: **PHASE 7 PASSED — PROCEED TO PHASE 9 CRSF TELEMETRY**. Phase 8 remains passed.
  Deferred Phase 6 battery checks and the explicit Phase 3/4/5 waivers remain unchanged.

## 2026-08-09 — Phase 9 CRSF telemetry implementation candidate

- Added full-duplex CRSF telemetry on UART0 GP0/GP1 at 420000 baud without changing the existing
  receive parser. The shared interrupt always drains RX before TX, and a fixed 256-byte transmit
  ring accepts only complete frames so congestion cannot publish a truncated frame.
- Implemented TBS CRSF `BATTERY_SENSOR` (`0x08`), `GPS` (`0x02`), and null-terminated
  `FLIGHT_MODE` (`0x21`) broadcast frames with DVB-S2 CRC-8. `ATTITUDE` (`0x1E`) encoding is
  reserved and disabled until Phase 12. Invalid or stale producers are suppressed rather than
  converted into plausible-looking telemetry.
- Added independently configurable 0–10 Hz battery, GPS, flight-mode, and attitude rates; a
  1000-byte/s global budget; round-robin scheduling; and counters for sent frames/bytes, invalid
  source skips, rate/budget suppression, and queue congestion. Added CLI `telemetry` and read-only
  `GET /api/v1/telemetry` diagnostics.
- Configuration format version 6 adds stable parameter IDs `0x0501`–`0x0504`. Existing version-5
  Phase 7 records migrate to safe defaults (battery 2 Hz, GPS 2 Hz, flight mode 1 Hz, attitude off)
  and remain arming-safe; two validated saves restore canonical A/B redundancy.
- Native ASan/UBSan CTest passed 59/59. Coverage includes byte-exact standard frames,
  encode/decode/parser round trips, byte-budget/rate limits, nonblocking queue-congestion behavior,
  atomic whole-frame enqueue, and version-5 migration. Final RP2350 builds pass with warnings as
  errors: Debug text 536,568 B / BSS 180,544 B; Release text 491,080 B / BSS 180,504 B. Final
  Debug UF2 is `build/debug/gasb_one.uf2`.
- No EdgeTX result is claimed yet. Owner discovery, live GPS/mode agreement, and unchanged RX error
  counters remain required. Battery discovery, ±0.1 V agreement, and handset low-voltage alarm are
  blocked only by the deliberately deferred Phase 6 battery-divider circuit; invalid battery data
  will not be transmitted.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER EDGETX CHECKLIST PENDING**.

## 2026-08-09 — Phase 9 first owner transport result and correction

- The first hardware run exposed a deterministic UART TX-start defect. Encoding and scheduling
  worked (15 complete frames / 249 bytes queued), but `tx_bytes=0`; the 256-byte software ring then
  reached 249 bytes and rejected 155 later whole frames. No partial frame was emitted. This is a
  candidate failure, not an EdgeTX or wiring pass.
- Root cause: on the PL011 UART, unmasking TX at an already-empty FIFO does not reliably produce
  the initial below-threshold interrupt. The transport now masks only UART0's NVIC line briefly,
  primes the hardware FIFO with nonblocking writes, enables TX IRQ only if a remainder exists, and
  restores the IRQ. Incoming bytes remain buffered by the hardware FIFO; the shared handler still
  drains RX before servicing TX.
- The corrected candidate again passes native ASan/UBSan CTest 59/59 and both RP2350 builds with
  warnings as errors. Corrected Debug text is 536,568 B / BSS 180,544 B; Release text is 491,080 B
  / BSS 180,504 B. Corrected Debug UF2 timestamp is 2026-08-09 20:21:34 PDT.
- The same capture showed no receiver input (`frames_ok=0`, `link_lost=YES`), so the owner must
  power/link the receiver and confirm the previously working GP1 RX path during the corrected
  telemetry run. The one startup resynchronization with no accepted frames is not yet meaningful.
- Phase status remains: **CORRECTED IMPLEMENTATION CANDIDATE — OWNER EDGETX RETEST REQUIRED**.

## 2026-08-09 — Phase 9 corrected transport owner evidence

- The corrected candidate transmitted every queued byte: 291 complete frames, 4,917 bytes queued,
  and 4,917 bytes handed to UART0. The TX software ring was empty at inspection, with zero queue
  congestion, ring overflows, budget deferrals, or encoding errors.
- Scheduling matched the valid sources: 189 GPS frames and 102 flight-mode frames. Battery was
  correctly suppressed because its deferred source was invalid; 217 invalid-source skips are
  therefore expected. Attitude remained intentionally disabled.
- Full-duplex receiver input remained healthy while telemetry ran: current frame age 2 ms, valid
  link, 100% LQ, 23,516 total accepted frames, zero CRC errors, length errors, range rejections, or
  RX-ring overflows. The resynchronization counter remained at its single startup value.
- This passes corrected UART transport startup and initial RX/TX coexistence. EdgeTX sensor
  discovery/value agreement and the formal five-minute before/after RX-counter comparison remain
  open. Battery-specific handset checks remain deferred with the Phase 6 divider circuit.
- Phase status: **PARTIAL OWNER PASS — EDGETX DISCOVERY AND FIVE-MINUTE CHECK PENDING**.

## 2026-08-14 — Phase 9 final owner-directed exit

- EdgeTX discovered GPS and battery telemetry and displayed the transmitted `DISARMED` flight-mode
  string. The GP28 source was valid at 2.011 V ADC and the calibrated battery path reported
  11.151 V for a 3S pack estimate (3.717 V/cell).
- The continuous coexistence interval lasted approximately 8.5 minutes. RC totals advanced from
  1,827,259 to 1,910,648 accepted frames: 83,389 additional frames. CRC errors, length errors,
  resynchronizations, range rejections, and RX-ring overflows did not increase. The single
  resynchronization remained the startup value.
- Telemetry totals advanced by 2,554 complete frames and 38,306 bytes. Queued and transmitted byte
  counts remained identical; queue-full events, ring overflows, budget deferrals, and encoding
  errors all remained zero. Battery, GPS, and flight-mode frame counters advanced as configured.
- Every task retained positive stack margin after the run; the smallest reported margin was the
  CLI task at 413 words.
- The owner directed progression without an explicit handset-versus-CLI/API battery comparison,
  an explicit handset-versus-API GPS comparison, or a received-sensor low-voltage-alarm test.
  Those items are waived rather than passed.
- Phase status: **OWNER-WAIVED EXIT — NOT A FULL PHASE 9 PASS**.

## 2026-08-14 — Phase 10 MPU-9250 implementation candidate

- Added the SPI0 MPU-9250/MPU-6500 driver on GP16–GP19 with GP17 chip select, mode 3 at 1 MHz,
  500 us transaction deadlines, reset/configuration readback, a 22-byte accel/temperature/gyro/
  external-sensor burst, SI-unit conversion, sample sequence/age/dt validation, error counters,
  and bounded reinitialization.
- Added auxiliary-master AK8963 detection at address `0x0C`, identity `0x48`, factory sensitivity
  adjustment, and 16-bit 100 Hz sampling. An absent magnetometer remains an explicit
  `NOT_PRESENT`/heading-unavailable state while six-axis acquisition continues.
- Replaced the former Core 1 service task with the static priority-15 `FlightLoop`, driven by GP22
  rising-edge notifications at 1 kHz. Its hot path performs bounded acquisition, validation,
  capture, timing accounting, and lock-free publication only—no allocation, printing, flash,
  filesystem, or network work.
- Added CLI `imu`, `timing [clear]`, and `imu capture start|status|dump`; read-only
  `GET /api/v1/imu`; the dashboard/SSE IMU view; a ten-second 100 Hz bounded replay capture; five
  stable IMU parameters; and configuration migration from format version 6 to 7.
- Native ASan/UBSan CTest passed 67/67. Debug and Release RP2350 builds passed with warnings as
  errors. Debug is 554,604 B text / 242,292 B BSS; Release is 509,832 B text / 242,252 B BSS.
  The candidate UF2 is `build/debug/gasb_one.uf2`.
- No MPU-9250 hardware result is claimed. The 30-minute timing run, sensor-frame axis checks,
  magnetometer verdict, HTTP/SSE timing isolation, unplug/replug recovery, and GDB disturbance/
  clear checks remain owner bench work.
- Phase status: **AUTOMATED IMPLEMENTATION CANDIDATE — OWNER PHASE 10 BENCH CHECKLIST PENDING**.
