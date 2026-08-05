# GASB ONE Requirements Traceability

Status: Phase 2 candidate `ca6ea5ab4b7f` passed owner hardware verification; Phase 3 is an automated candidate awaiting owner bench verification. “Master” refers to `GASB_ONE_Stepwise_Codegen_Plan.md`; “Guide” refers to the Rev3 DOCX; “Toolchain” refers to `docs/TOOLCHAIN.txt`.

## Source and correction ledger

| ID | Requirement | Authority | Implementation phase | Verification evidence |
|---|---|---|---:|---|
| SRC-01 | Preserve original DOCX and extract readable Markdown/figures | Toolchain source-document policy | 0 | Original hash/history plus `docs/generated` |
| SRC-02 | Report rather than silently resolve hardware conflicts | Guide/Toolchain/Master | All | Conflict log and stopped phase |
| SRC-03 | Master corrections override older channel order, phase order, and Arduino content | Master §5 | 0 onward | Architecture conflict table and phase reviews |
| HW-01 | Exact GP0–GP29 assignments, GP3 empty, wireless pins reserved | Guide §5; Master §3.1 | 2 | Compile-time validation and board review |
| HW-02 | Separate electronics/servo bucks, star ground, independent returns, ESC BEC disconnected | Guide §§3–7 | 13,18,19 | Wiring inspection and power transient tests |
| HW-03 | Battery divider R1 10 kΩ/R2 2.2 kΩ/C8 100 nF on GP28/ADC2 | Guide §7.1; Master §3.2 | 2,6 | Board constants and multimeter workflow |
| HW-04 | Dedicated SWD plus USB CDC; no debug UART consumption | Master §3.4 | 1 | USB banner, picotool, OpenOCD program/verify/reset, and GDB halt/resume passed |
| HW-05 | Props/motor disconnected until named stages | Guide §10; Master phases 13/18 | All hardware phases | Phase safety checklist |
| SW-01 | Native Pico SDK C++17; no Arduino/madflight runtime | Toolchain; Master §2 | 1 onward | Candidate builds as C++17; native prohibited-symbol scan passes |
| SW-02 | Exact pinned dependencies and manifest | Toolchain; Master §2.10 | 1,15 | Candidate gitlinks and recursive manifest verified |
| SW-03 | No exceptions/RTTI; explicit results and SI-unit names | Toolchain; Master §2.8/13 | 1 onward | Project flags include `-fno-exceptions -fno-rtti`; contract tests pass |
| SW-04 | Static allocation preferred; none in flight loop/after arm | Toolchain static-allocation rules | 1 onward | Phase 1 tasks/stacks/TCBs static; later heap/arm tests pending |
| RT-01 | FreeRTOS SMP owns both cores with documented affinity API | Toolchain RTOS/core rules | 1 | Runtime reported Core 0/1 affinity with stable 370/481-word stack margins |
| RT-02 | Core 1 deterministic flight domain; Core 0 services | Master §2.4; Toolchain core allocation | 1 onward | Task table/runtime stats |
| RT-03 | IMU DRDY-driven 1 kHz flight loop, not RTOS tick | Master §2.5 | 10 | IRQ/sample counts and timing report |
| RT-04 | Bounded queues/rings, counters, timestamps, sequences, validity, age checks | Master §2.6; Toolchain IPC | 1 onward | Unit/load/stale/overflow tests |
| RT-05 | No Core 1 network/filesystem/printf/blocking/allocation | Master §2.5; Toolchain | 10 onward | Static review and timing stress |
| SAF-01 | Separate arming and mode state machines with explicit rejection reasons | Toolchain arming/mode; Master §6 | 2,14 | State-transition unit/bench tests |
| SAF-02 | Watchdog feeds only with critical current heartbeats and pauses on debugger halt | Master §3.4; Toolchain watchdog | 2 | Reset-cause and breakpoint tests |
| SAF-03 | Wi-Fi off while armed; HTTP never a flight-control link | Master §§1–2; Toolchain HTTP | 3,14 | State transition/load/negative tests |
| SAF-04 | Mutations route through bounded typed commands and managers | Master §2.7; Toolchain HTTP | 2–3 onward | Command-path unit and API negative tests |
| SAF-05 | Flash/config/calibration/actuator tests forbidden while armed | Master §2.7; Toolchain | 5,11,13,18 | Armed rejection matrix |
| RC-01 | CRSF UART0 420000 8N1, full duplex, CRC-8 poly 0xD5 | Master §4.1 | 4 | Synthetic/recorded corpus and live receiver |
| RC-02 | Corrected AETR: roll1, pitch2, throttle3, yaw4, arm5, mode6 | Master §§4.2/5.1 | 4 | Stick-by-stick live map record |
| RC-03 | Atomic 16-channel snapshots; 300 ms independent stale failsafe | Master §4.1 | 4,14 | Partial/corrupt/TX-off tests |
| RC-04 | Standard battery/GPS/attitude/mode telemetry to EdgeTX | Master §4.1 | 9,12 | Handset comparison |
| CFG-01 | Typed registry with range/state/persistence policies | Toolchain configuration | 2 | Native validation and CLI tests |
| CFG-02 | Dual-slot magic/version/length/revision/CRC store; newest valid wins | Master phase 5 | 5 | Power-cycle and corruption hooks |
| CFG-03 | SMP-safe flash only disarmed; future OTA region reserved | Master phase 5; Toolchain storage | 5 | Linker/layout assertion and flash stress |
| BAT-01 | Oversampled filtered calibrated ADC voltage and alarms | Master phase 6 | 6 | ±0.1 V multimeter acceptance |
| BAR-01 | Native BMP388 ID/compensation/filter/recovery/health | Master phase 7 | 7 | Pressure/noise/disconnect tests |
| GPS-01 | Bounded checksum-verified NMEA RMC/GGA behind `IGps` | Master §§4.3/phase 8 | 8 | Corpus/fuzz/indoor/outdoor tests |
| IMU-01 | MPU-9250 SPI0, GP22 DRDY, verified startup and bounded recovery | Master phase 10 | 10 | Axis/IRQ/SPI/30-minute timing tests |
| IMU-02 | Detect AK8963; never fabricate heading; degrade by mode dependency | Master §§5.6/phase 10 | 10–12 | Present/absent tests |
| CAL-01 | Measured NED rotation and quality-gated persistent calibration | Master phase 11; Guide stage 2 | 11 | Level/nose-down/right-wing-down checklist |
| CAL-02 | Conditional startup gyro calibration preserves last good data on motion | Master §5.7 | 11 | Moving/still startup tests |
| AHRS-01 | Provenance-recorded Mahony quaternion AHRS with gating/numerical checks | Master phase 12 | 12 | Replay and one-hour stability test |
| ACT-01 | 50 Hz conservative PWM, atomic frame, boot/arm/failsafe gate | Master §4.4/phase 13 | 13 | Scope and bench tests |
| MIX-01 | FC-side elevon mix after control, common normalization before limits | Guide §9; Master §4.4 | 13 | Pure unit suite and surface check |
| ARM-01 | MANUAL requires fresh RC/healthy critical stack but not GPS/barometer | Master phase 14 | 14 | Preconditions/rejections matrix |
| LOG-01 | Optional sole-owner bounded binary SD logging with host decoder | Master phase 15; Toolchain logging | 15 | Removal/drop/timing/round-trip tests |
| CTRL-01 | Rate assist with saturation anti-windup and bumpless transfer | Master phase 16 | 16 | Unit and disturbance tests |
| CTRL-02 | Guarded FBWA cascade and opposite-disturbance surface response | Master phase 17; Guide stage 5 | 17 | Required 90-second direction test |
| MOTOR-01 | Prop-off GP2 motor test with immediate disarm and power/vibration observation | Master phase 18; Guide stage 6 | 18 | Motor bench checklist |
| FLT-01 | Complete ground gates, Wi-Fi-off range test, manual first flight/log review | Master phase 19; Guide §§10–12 | 19 | Signed checklist and flight log |

## Phase gates and deliverables

Every phase candidate includes source/tests, resulting tree, build/flash/debug/test commands, expected CLI/API output, actual test results, warnings, memory/stack/timing data, limitations, safety precautions, bench procedure, rollback, and a dated bring-up-log entry. No later phase begins until the owner reports the current checklist passed and the repository is tagged.
