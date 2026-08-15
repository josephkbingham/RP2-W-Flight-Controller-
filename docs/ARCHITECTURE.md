# GASB ONE Architecture

Status: Phase 0 candidate — awaiting owner approval  
Target: Raspberry Pi Pico 2 W, RP2350 Arm Cortex-M33, native Pico SDK, C++17, FreeRTOS SMP  
Aircraft: two-elevon flying wing, 3S power system

## 1. Scope and authority

This document defines the architecture to be implemented one verified phase at a time. Phase 0 creates documentation only; the existing CRSF prototype remains unchanged and must not be connected using its obsolete pin instructions.

Source precedence is:

1. Measurements on the actual aircraft and authoritative component/RP2350/Pico SDK documentation, when they prove a source assumption wrong.
2. Corrections and decisions in `GASB_ONE_Stepwise_Codegen_Plan.md`.
3. Hardware, wiring, power, mechanical direction, and bring-up requirements in the Rev3 build guide.
4. Software architecture and engineering rules in `docs/TOOLCHAIN.txt`.
5. The existing prototype, which is reference material only.

No hardware assignment may be changed silently. A discovered conflict stops the affected phase and is recorded in `docs/BRING_UP_LOG.md`.

## 2. Confirmed decisions

| Area | Decision |
|---|---|
| Language | C++17 around native Pico SDK C APIs; no exceptions or RTTI |
| Board | `pico2_w`, RP2350 Arm secure platform selected by the board definition; never RP2040/RISC-V |
| RTOS | FreeRTOS SMP, two cores, affinity enabled, 1 kHz tick, no tickless idle initially |
| Core 1 | Deterministic flight domain: IMU, AHRS, safety evaluation, controllers, mixer, output commit |
| Core 0 | Radio parsing/telemetry, GPS, barometer, battery, configuration, calibration, health, CLI, Wi-Fi/HTTP, logging |
| Console/debug | USB CDC for CLI/logs; dedicated SWD pins for OpenOCD/GDB; Debug Probe UART left unwired |
| RC | UART0 GP0/GP1, CRSF 420000 8N1, full duplex, corrected AETR mapping: roll 1, pitch 2, throttle 3, yaw 4, arm 5, mode 6 |
| GPS | UART1 GP8/GP9, NMEA RMC/GGA at 9600 baud initially; parser boundary permits UBX later |
| Network | WPA2 AP-only maintenance interface; no cloud; no web login; Wi-Fi forced off when armed |
| Storage | Validated dual-slot internal-flash configuration; optional SD after manual control; no OTA implementation |
| Estimation | Mahony quaternion AHRS; magnetometer correction only when an AK8963 is detected and healthy |
| First assistance | Rate damping, then attitude assistance/FBWA; manual first flight precedes assisted flight |
| Actuators | GP2 ESC and GP4/GP5 elevons at 50 Hz initially; GP3 always unused; 1000–2000 us conservative range |
| Mixing | `left=Lsign*(Gp*pitch-Gr*roll)`, `right=Rsign*(Gp*pitch+Gr*roll)` with common normalization before limits |
| Dynamic memory | Forbidden on Core 1 and after arming; bounded/instrumented pools permitted only for network/filesystem integration |

## 3. Resolved source conflicts

| Conflict | Resolution |
|---|---|
| Rev3 and TOOLCHAIN configuration examples put yaw on channel 3 and throttle on channel 4 while calling the order AETR. | The master correction wins: throttle is channel 3 and yaw is channel 4. Phase 4 verifies this live before publication downstream. |
| Existing prototype uses UART1 GP4/GP5 for CRSF and UART0 GP0/GP1 for debug. | Replace during Phase 1/4. GP4/GP5 are actuator outputs; CRSF owns UART0; debug text is USB CDC only. |
| Rev3 and TOOLCHAIN describe Arduino/madflight software. | Preserve hardware, algorithms, and staged validation only. No Arduino symbols, compatibility layer, or madflight runtime enters the firmware. |
| TOOLCHAIN originally brings sensors up IMU-first and uses a different phase order. | The master sequence wins: RC, persistence, battery, barometer, GPS, telemetry, then IMU/flight loop. |
| Rev3 says a 15-second startup still period recalibrates the gyro. | Implement conditional stationary detection; motion skips calibration and preserves the last valid result. |
| Rev3 assumes every MPU-9250 includes an AK8963. | Detect it. Missing magnetometer reports `NOT_PRESENT`, blocks heading-dependent modes, and does not block manual/rate/attitude modes. |
| Rev3 notes the divider is electrically safe on 4S. | The firmware divider model may measure it, but this aircraft remains a 3S propulsion system unless hardware engineering is revisited. |

## 4. Safety invariants

- Actuator GPIOs enter a defined inactive state before the scheduler starts and remain gated until their implementation phases.
- Core 1 never allocates, blocks on slow services, prints, touches flash/filesystems, or calls network code.
- All cross-core values are timestamped, sequence-numbered, validity-tagged snapshots; every consumer enforces maximum age.
- All commands and streams are fixed-capacity and expose overflow, rejection, stale, and error counters.
- HTTP and CLI share typed command validation. HTTP never calls drivers or actuator code directly.
- Configuration/calibration/flash writes and actuator tests are rejected while armed.
- Servo/motor tests require `MAINTENANCE`, explicit enable, conservative limits, a timeout, and an immediate stop path.
- Wi-Fi is disabled before entering `ARMED` and cannot be an in-flight control link.
- No output is described as flight-ready until all applicable ground and flight gates have passed.

## 5. Module architecture

The firmware is divided into these dependency-directed layers:

- **Board/platform:** immutable GPIO/bus/PWM/ADC definition, reset reason, monotonic clock, Pico SDK and FreeRTOS binding.
- **Drivers:** bounded native drivers implementing `IImu`, `IMagnetometer`, `IGps`, `IBarometer`, `IRadioInput`, `IActuatorOutput`, `IBatteryMonitor`, `IParameterStore`, and `ILogSink`.
- **Shared contracts:** `Result<T>`, error codes, validity, health, timestamped `Snapshot<T>`, fixed rings/queues, unit-named data structures.
- **Services:** configuration, calibration, health, watchdog, CLI, HTTP, telemetry, and logging. Services consume driver/flight snapshots and typed commands.
- **Estimation/control:** Mahony AHRS, arming/mode/failsafe managers, per-axis control arbiter, manual/rate/attitude controllers, mixer, limiter.
- **Application:** constructs static objects, owns startup order, creates pinned tasks, and publishes build metadata.

Dependencies point inward toward contracts; control code has no knowledge of buses, HTTP, filesystems, or concrete sensor models. Driver selection is compile-time.

## 6. Core and timing model

`configMAX_PRIORITIES` is 16. Priority 15 is reserved for the Core 1 flight loop. Application tasks use static allocation; stack values below are initial `StackType_t` word allocations (four bytes per word) and must be validated with high-water measurements before arming is enabled.

| Task | Responsibility | Core/mask | Priority | Stack | Trigger/rate | WCET target | Inputs → outputs | Capacity/blocking/allocation | Failure and heartbeat |
|---|---|---:|---:|---:|---|---:|---|---|---|
| `FlightLoopTask` | IMU validation, AHRS, stale checks, state/mode/failsafe, controllers, mixer, output commit, timing | 1 / `0x2` | 15 | 2048 words | IMU DRDY / 1 kHz | 500 us, hard 1 ms deadline | DRDY + latest RC/config → actuator frame + telemetry/log/timing snapshots | Binary notification; no blocking; no allocation | Safe outputs and `FAULT/FAILSAFE`; required heartbeat and commit sequence |
| `Core0StartupTask` | Ordered driver/service initialization, self-tests, transition to `DISARMED`; Phase 2 Core 0 liveness placeholder | 0 / `0x1` | 14 | 1536 | Boot, then 10 Hz until a later service owns this heartbeat | 50 ms CPU excluding bounded device waits | config + driver results → health/state | Bounded startup timeouts; static | Remain `SELF_TEST` or enter `FAULT`; Phase 2 publishes required Core 0 heartbeat |
| `WatchdogSupervisor` | Verify critical heartbeats and feed hardware watchdog | 0 / `0x1` | 14 | 768 | 10 Hz | 100 us | heartbeat registry → feed decision/fault event | No blocking/allocation | Deliberately withhold feed; supervisor is part of Core 0 liveness |
| `RcInputTask` | Drain UART0 ring, parse CRSF, publish atomic RC/link snapshot, schedule telemetry | 0 / `0x1` | 13 | 1024 | UART notify / 50–500 Hz | 250 us per wake | 1024-byte ring + telemetry snapshots → RC snapshot/UART TX | Bounded drain batch; no dynamic allocation | Stale RC causes failsafe; required heartbeat once enabled |
| `Cyw43Worker` | FreeRTOS-aware CYW43 asynchronous work | 0 / `0x1` | 13 | 1024 | SDK events | 2 ms CPU burst | network events → lwIP | SDK bounded pools; may block only as documented | Disable maintenance network; never flight-critical |
| `LwipTcpipTask` | lwIP `NO_SYS=0` stack ownership | 0 / `0x1` | 12 | 1024 | Network mailbox | 5 ms CPU burst | CYW43 frames/socket requests → socket events | Fixed lwIP pools; documented blocking | Disable HTTP/Wi-Fi and report degraded health |
| `BarometerTask` | BMP388 acquisition, compensation, filtering, health | 0 / `0x1` | 10 | 1024 | Timer / 50 Hz | 2 ms including bounded I2C | I2C0 → barometer snapshot | Single latest snapshot; 5 ms bus timeout; no heap | Mark stale/failed; mode-specific degradation |
| `GpsTask` | Drain UART1, parse NMEA, publish fix/health | 0 / `0x1` | 9 | 1024 | UART notify / 1–5 Hz messages | 1 ms per batch | 512-byte ring → GPS snapshot | Bounded line 96 bytes; no heap | Mark stale/no-fix; position modes exit |
| `BatteryTask` | ADC oversampling/filtering/alarms | 0 / `0x1` | 9 | 768 | Timer / 25 Hz | 250 us | ADC2 + calibration → battery snapshot/events | Single latest snapshot; no heap | Plausibility fault; critical policy handled by failsafe |
| `HealthTask` | Aggregate driver/task/queue/timing health and Core 0 service liveness | 0 / `0x1` | 8 | 1024 | Timer / 10 Hz | 1 ms | health sources → aggregate snapshot/events | Fault queue 32; no heap | Missing heartbeat blocks watchdog feed/arming |
| `CalibrationTask` | Run bounded calibration state machines outside Core 1 | 0 / `0x1` | 7 | 1536 | Command/sample notifications | 5 ms per step | command + copied samples → calibration result | Command queue 8; bounded waits; no post-arm allocation | Abort without overwriting prior data; report reason |
| `ConfigurationTask` | Validate/publish parameters and coordinate disarmed flash saves | 0 / `0x1` | 7 | 1536 | Command events | 5 ms excluding flash | command queue → immutable config snapshot/reply | Command queue 16; flash may block only under SMP-safe procedure while disarmed | Reject/rollback; corruption blocks arming |
| `LoggerTask` | Sole owner of optional SD/FatFs and log sessions | 0 / `0x1` | 6 | 1536 | Ring watermark/periodic flush | 20 ms bounded SD wait | 64 KiB record ring → SD | Bounded blocks/pools; allocation only before arm if required | Drop/count or disable logging; flight continues |
| `HttpTask` | Bounded read-only HTTP, JSON, assets, SSE | 0 / `0x1` | 5 | 3584 | Socket events / SSE 1–5 Hz | 10 ms CPU/request | snapshots + socket → replies | Two clients; 1024-byte request, 3584-byte response; bounded pools | Close client/disable server; never affects flight |
| `CliTask` | Bounded USB CDC line parser and Core 0 rendering | 0 / `0x1` | 4 | 1024 | USB input | 2 ms/command | 128-byte line + snapshots → command queue/text | Command line 128; response 2048; bounded USB wait | Drop/rate-limit output; flight continues |
| `TimerServiceTask` | FreeRTOS software timers used only by slow services | SMP, affinity pinned to Core 0 if port supports it | 3 | 512 | Timer expiries | 200 us callback budget | timer list → task notifications | Static timer objects; callbacks never do I/O | Individual service becomes stale |
| `IdleTask0/1` | Idle hooks and static stack monitoring only | 0/1 | 0 | 256 each | Idle | 50 us/hook | scheduler → counters | No blocking/allocation | Loss is detected through runtime/task health |

The flight loop runs AHRS at 1 kHz, rate control at 500–1000 Hz, attitude control initially at 200 Hz, actuator commits at 50 Hz, and a copied telemetry snapshot at 25 Hz. Rate changes require timing evidence and a parameter/version update.

## 7. IPC inventory

| Channel | Mechanism/capacity | Producer → consumer | Age/overflow behavior |
|---|---|---|---|
| IMU ready | Direct notification, coalescing count 1 plus IRQ/sample counters | GP22 ISR → `FlightLoopTask` | Count mismatch/deadline miss is a critical fault |
| CRSF RX bytes | SPSC ring, 1024 bytes | UART0 ISR → `RcInputTask` | Drop newest, increment overflow; no partial snapshot publication |
| CRSF TX bytes | SPSC ring, 256 bytes | `RcInputTask` telemetry scheduler → UART0 ISR | Whole-frame admission; full ring drops/counts the complete frame, never a prefix |
| GPS bytes | SPSC ring, 512 bytes | UART1 ISR → `GpsTask` | Drop malformed/overflowing line and resynchronize at `$` |
| IMU/timing | Single-writer lock-free triple buffer, published at 25 Hz | `FlightLoopTask` → Core 0 diagnostics | Writer never waits; readers pin a stable buffer and check sample age |
| RC/GPS/baro/battery/config/health | One-element protected snapshot or overwrite mailbox per type | Owning task → consumers | Consumer checks sequence and phase-specific maximum age |
| System commands | Static queue, 16 entries | CLI/HTTP/RC policy → responsible manager | Reject when full and increment source/command counters |
| Calibration commands | Static queue, 8 entries | CLI/HTTP → `CalibrationTask` | Reject when armed/busy/full; never replace active calibration |
| Fault/events | Static queue, 32 entries | All tasks → `HealthTask`/logger | Rate-limit duplicate faults; retain counters even if event drops |
| Command replies | Fixed reply slots, 8 entries, request ID | Manager → CLI/HTTP | Bounded timeout produces explicit pending/timeout response |
| Flight telemetry | One-element seqlock at 25 Hz | `FlightLoopTask` → Core 0 services | Slow consumers skip intermediate values |
| Black-box records | 64 KiB byte ring with fixed headers | Flight/services → `LoggerTask` | Never block producer; drop whole record and count |

Sequence-lock writers/readers use acquire/release atomics: writer marks an odd generation, copies data, then publishes an even generation with release ordering; reader accepts a copy only when equal even generations are observed with acquire ordering.

## 8. Proposed repository layout

Only directories needed by the active phase are created; the final structure is:

```text
GASB_ONE/
  CMakeLists.txt                 CMakePresets.json
  cmake/                        config/
  include/
    app/ board/ drivers/interfaces/ estimation/ flight/
    rtos/ services/ utility/
  src/
    main.cpp app/ board/ drivers/ estimation/ flight/ rtos/ services/ utility/
  web/                           tools/
  tests/native/                 tests/embedded/       tests/data/
  third_party/
    pico-sdk/ FreeRTOS-Kernel/ Catch2/ [fatfs in Phase 15]
  docs/
    README.md ARCHITECTURE.md PHASE_PLAN.md PARAMETERS.md RISK_REGISTER.md
    REQUIREMENTS_TRACEABILITY.md BRING_UP_LOG.md
    BUILDING.md BRING_UP.md HTTP_API.md LOG_FORMAT.md SAFETY.md TESTING.md
    generated/README.md generated/GASB_ONE_Build_Guide_Rev3.md
    generated/images/
```

`docs/README.md` indexes every document, records which one is authoritative for each overlapping
subject, and marks the source and generated files that must never be hand-edited. `docs/PHASE_PLAN.md`
carries every phase's steps, automated verification, and owner checkboxes, plus the only crosswalk
between this plan's phase numbers, `TOOLCHAIN.txt`'s phase numbers, and the Rev3 guide's bench stages.

## 9. Required diagrams

### 9.1 Overall software architecture

```mermaid
flowchart TB
  HW[Aircraft hardware] --> BSP[Board and Pico SDK adapters]
  BSP --> DRV[Bounded hardware drivers]
  DRV --> SNAP[Timestamped snapshots]
  SNAP --> FLIGHT[Core 1 estimation, safety and control]
  FLIGHT --> OUTPUT[Atomic actuator output]
  SNAP --> SERVICES[Core 0 services]
  FLIGHT --> SERVICES
  SERVICES --> USB[USB CLI]
  SERVICES --> WEB[Authenticated maintenance HTTP]
  SERVICES --> RADIO[CRSF telemetry]
  SERVICES --> LOG[Optional SD log]
  CMD[Typed bounded commands] --> SERVICES
  SERVICES --> FLIGHT
```

### 9.2 Hardware and bus architecture

```mermaid
flowchart LR
  P[Pico 2 W / RP2350]
  RP3[RP3 ELRS] <-->|UART0 GP0/GP1| P
  GPS[NEO-6M] <-->|UART1 GP8/GP9| P
  IMU[MPU-9250] <-->|SPI0 GP16-19; DRDY GP22| P
  BARO[BMP388] <-->|I2C0 GP20/GP21| P
  SD[Optional SD] <-->|SPI1 GP12-15| P
  BAT[3S divider] -->|ADC2 GP28| P
  P -->|PWM GP2| ESC[ESC; GP3 empty]
  P -->|PWM GP4/GP5| SERVOS[Left/right elevons]
  P -->|GPIO GP6| LED[External LED]
  P <-->|Dedicated SWD| PROBE[Debug Probe]
  P <-->|USB CDC| HOST[CLI host]
```

### 9.3 Core allocation

```mermaid
flowchart LR
  subgraph C0[Core 0 services]
    RC[RC input/telemetry]
    GPS0[GPS]
    BARO0[Barometer]
    BATT[Battery]
    CFG[Config/calibration]
    NET[CYW43 + lwIP + HTTP]
    HLTH[Health/watchdog]
    CLI[USB CLI]
    LOGGER[SD logger]
  end
  subgraph C1[Core 1 deterministic domain]
    LOOP[FlightLoopTask]
    AHRS[AHRS]
    SAFE[Mode/failsafe/arbiter]
    CTRL[Controllers/mixer/limiter]
    COMMIT[Output commit]
  end
  C0 -->|latest snapshots and commands| C1
  C1 -->|telemetry, timing, log records, heartbeats| C0
```

### 9.4 Flight-loop data path

```mermaid
flowchart LR
  IRQ[GP22 DRDY] --> ACQ[Acquire SPI burst]
  ACQ --> VALID[Validate sequence, age, dt]
  VALID --> EST[Mahony AHRS]
  EST --> READ[Read RC/config snapshots]
  READ --> FSM[Arming, mode, failsafe]
  FSM --> ARB[Per-axis authority]
  ARB --> CTRL[Rate/attitude control]
  CTRL --> MIX[Elevon mix + common normalization]
  MIX --> LIMIT[Limits, slew, anti-windup feedback]
  LIMIT --> OUT[Atomic 50 Hz output commit]
  OUT --> PUB[Publish 25 Hz telemetry/timing/log copies]
```

### 9.5 Inter-task communication

```mermaid
flowchart TB
  ISR[ISRs] -->|notifications/rings| OWNERS[Owning tasks]
  OWNERS -->|one-element snapshots| READERS[Flight, health, CLI, HTTP]
  CLI0[CLI] -->|SystemCommand queue 16| MANAGERS[State/config/calibration managers]
  HTTP0[HTTP] -->|same validated commands| MANAGERS
  MANAGERS -->|reply slots 8| CLI0
  MANAGERS -->|reply slots 8| HTTP0
  PRODUCERS[Flight and services] -->|fault queue 32| HEALTH[HealthTask]
  PRODUCERS -->|64 KiB record ring| LOG0[LoggerTask]
```

### 9.6 Driver dependency structure

```mermaid
flowchart BT
  PICO[Pico SDK C APIs] --> CONCRETE[Concrete RP2350 drivers]
  CONCRETE --> IFACES[Driver interfaces]
  IFACES --> ACQ[Acquisition services]
  IFACES --> FLT[Estimation/control]
  IFACES --> SVC[Configuration, health, telemetry, logging]
  CONTRACTS[Result, Snapshot, Health, Units] --> CONCRETE
  CONTRACTS --> ACQ
  CONTRACTS --> FLT
  CONTRACTS --> SVC
  TEST[Desktop fakes/replay] --> IFACES
```

### 9.7 HTTP request flow

```mermaid
sequenceDiagram
  participant Client
  participant HttpTask
  participant Validator
  participant Queue as SystemCommand queue
  participant Manager
  participant Hardware
  Client->>HttpTask: bounded local request
  HttpTask->>Validator: method/path/body
  Validator-->>HttpTask: typed command or error
  HttpTask->>Queue: enqueue with request ID
  Queue->>Manager: process in owning context
  Manager->>Manager: state, armed and range checks
  Manager->>Hardware: only manager-owned safe action
  Manager-->>HttpTask: bounded reply
  HttpTask-->>Client: JSON result
```

### 9.8 Logging data flow

```mermaid
flowchart LR
  FL[Flight loop] -->|copy whole record or drop| RING[64 KiB binary ring]
  SV[Core 0 services] -->|copy whole record or drop| RING
  RING --> LOGGER[LoggerTask only filesystem owner]
  LOGGER --> BUF[Block buffer]
  BUF --> SD[FatFs / SD]
  SD --> DECODE[Host decoder]
  DECODE --> CSV[CSV and plots]
```

### 9.9 Arming state machine

```mermaid
stateDiagram-v2
  [*] --> BOOT
  BOOT --> SELF_TEST
  SELF_TEST --> DISARMED: required checks complete
  SELF_TEST --> FAULT: critical failure
  DISARMED --> MAINTENANCE: explicit CLI command
  MAINTENANCE --> DISARMED: exit/timeout
  DISARMED --> ARMING_CHECK: fresh low-to-high arm transition
  ARMING_CHECK --> ARMED: every guard passes
  ARMING_CHECK --> DISARMED: reject with reasons
  ARMED --> DISARMED: disarm switch
  ARMED --> FAILSAFE: critical in-flight fault
  FAILSAFE --> DISARMED: explicit disarm and safe outputs
  FAULT --> DISARMED: fault cleared and acknowledged
```

### 9.10 Flight-mode state machine

```mermaid
stateDiagram-v2
  [*] --> MANUAL
  MANUAL --> RATE_ASSIST: gyro healthy and transition guard
  RATE_ASSIST --> MANUAL: pilot selection or degradation
  RATE_ASSIST --> ATTITUDE_ASSIST: attitude valid
  ATTITUDE_ASSIST --> RATE_ASSIST: attitude degradation
  ATTITUDE_ASSIST --> MANUAL: pilot selection
  ATTITUDE_ASSIST --> HEADING_ALT: future sensors/phase approved
  HEADING_ALT --> ATTITUDE_ASSIST: dependency degradation
  HEADING_ALT --> NAVIGATION: future navigation guards
  NAVIGATION --> MANUAL: abort switch
```

### 9.11 Assistance and control authority

```mermaid
flowchart LR
  PILOT[Pilot sticks] --> MODE{Mode and assistance}
  RATE[Rate controller] --> MODE
  ATT[Attitude controller] --> MODE
  FUTURE[Future altitude/heading/navigation] --> MODE
  FAIL[Fail-safe command] --> MODE
  HEALTH[Sensor health and mode guards] --> MODE
  MODE --> ROLL[Roll command + source]
  MODE --> PITCH[Pitch command + source]
  MODE --> THR[Throttle command + source]
  ROLL --> TRACK[Integrator tracking and saturation feedback]
  PITCH --> TRACK
  THR --> TRACK
```

### 9.12 Startup sequence

```mermaid
sequenceDiagram
  participant Reset
  participant Main
  participant RTOS
  participant Core0
  participant Flight as Core1 Flight
  participant State
  Reset->>Main: capture reset/brownout/watchdog cause
  Main->>Main: USB metadata, board validation, safe GPIO
  Main->>Main: validate configuration slots
  Main->>RTOS: create all static objects/tasks
  Main->>RTOS: start SMP scheduler
  RTOS->>Core0: startup task and slow driver self-tests
  RTOS->>Flight: initialize flight domain; wait for valid DRDY
  Core0->>State: publish subsystem health
  Flight->>State: publish timing/IMU health
  State->>State: SELF_TEST to DISARMED or FAULT
  Core0->>Core0: start maintenance network only if permitted
```

### 9.13 Incremental roadmap

```mermaid
flowchart LR
  P0[0 Architecture] --> P1[1 Toolchain]
  P1 --> P2[2 Board/CLI/state]
  P2 --> P3[3 HTTP]
  P3 --> P4[4 CRSF]
  P4 --> P5[5 Flash parameters]
  P5 --> P6[6 Battery]
  P6 --> P7[7 Barometer]
  P7 --> P8[8 GPS]
  P8 --> P9[9 CRSF telemetry]
  P9 --> P10[10 IMU/flight loop]
  P10 --> P11[11 Orientation/calibration]
  P11 --> P12[12 AHRS]
  P12 --> P13[13 Servos/mixer]
  P13 --> P14[14 Arming/manual/failsafe]
  P14 --> P15[15 Optional SD]
  P15 --> P16[16 Rate assist]
  P16 --> P17[17 FBWA]
  P17 --> P18[18 Motor bench]
  P18 --> P19[19 Ground/manual flight]
```

Every arrow is an owner-verified gate, not merely a build dependency.

## 10. Public contracts and policies

All samples use monotonic microseconds, a wrapping 32-bit sequence, explicit validity, and SI-unit-suffixed fields. `Result<T>` represents success or one of timeout, invalid response, bus failure, not present, invalid configuration, stale data, rejected state, capacity exhausted, or internal fault.

System state, flight mode, failsafe reason, health, and per-axis authority are separate types. An assistance percentage may parameterize authority inside a compatible mode, but never linearly blends unrelated controllers or bypasses a guarded mode transition.

The HTTP API is versioned at `/api/v1`; read endpoints consume immutable snapshots. Mutating endpoints and the USB CLI construct the same `SystemCommand` variant and receive the same validation/rejection reason. SSE is capped at 5 Hz and may drop updates without back-pressure.

## 11. Startup, reset, and watchdog policy

Before the scheduler, `main.cpp` captures reset reason, initializes minimal USB, validates the constexpr board map, places GP2/GP4/GP5 in safe inactive states, validates configuration, creates static RTOS objects, and starts the scheduler. CYW43/lwIP initialization occurs only from its documented Core 0 FreeRTOS context.

Phase 3 makes that order concrete: `Core0StartupTask` completes the board self-test and publishes
`DISARMED`; the pinned Core 0 `Http` task then calls `cyw43_arch_init()`. The SDK creates its static
`async_context_task` (`Cyw43Worker`, priority 13) on the caller's Core 0 and starts the lwIP
`LwipTcpip` task (priority 12), which the application immediately pins to Core 0. Only after both
exist does the application enable WPA2 AP mode, start the two-lease DHCP server, create the bounded
listener, and report Wi-Fi/HTTP healthy. The Phase 3 Core 1 liveness task is already active but has
no dependency on network startup. AP shutdown closes both client slots and the listener, removes the
DHCP PCB under the lwIP core lock, then disables the CYW43 AP interface.

The pinned lwIP FreeRTOS port requires dynamic kernel allocation for its system mailboxes,
semaphores, and TCP/IP task. It is therefore backed by a dedicated fixed 48 KiB `heap_4` arena;
application tasks and CYW43 worker storage remain static, lwIP packet/protocol objects use the fixed
`lwipopts.h` pools, and the application admits only two clients. Free-heap/minimum-heap telemetry and
a fail-stop malloc hook make exhaustion observable. This is bounded allocation, not an unbounded
post-startup heap.

The watchdog pauses while either core is halted by a debugger. During normal execution it is fed only when the flight-loop heartbeat/output-commit sequence, RC service heartbeat, HealthTask Core 0 heartbeat, and required output health are current. Optional network, GPS, barometer, or logger failures do not independently force a reset.

## 12. Phase 1 proposed scope

After Phase 0 approval, Phase 1 will:

- Replace machine-specific build configuration with portable Windows-first CMake presets and ignored local overrides.
- Add exact recursive submodules and a license/commit manifest for Pico SDK, FreeRTOS-Kernel, and Catch2.
- Create the native `gasb_one` C++17 skeleton, FreeRTOS configuration, static dual-core heartbeat tasks, USB-only boot banner, build metadata, and Debug/Release/Size/Native-Test outputs.
- Add VS Code configure/build/test/flash/OpenOCD/GDB/serial tasks and remove the Debug Probe UART wiring guidance.
- Preserve the prototype only in Git history; no CRSF or external hardware driver is activated in Phase 1.

Expected created groups are the root dependency/import/config files, `config/FreeRTOSConfig.h`, `include/app` and `include/utility` contracts, `src/main.cpp` plus minimal application/metadata sources, native test configuration, dependency documentation, and VS Code extension/tasks updates. Existing C prototype files and obsolete README content are removed only after the baseline commit makes them recoverable.

Phase 1 acceptance is a clean Windows Debug and Release build for `pico2_w`, passing native tests, generated ELF/UF2/BIN/MAP/disassembly/size output, USB banner with all required build fields, static tasks demonstrably pinned one per core, UF2 and SWD flash paths, GDB breakpoint/resume, no project warnings, and no Arduino symbol/dependency match.

## 13. Phase 0 approval gate

Approval confirms:

- Hardware pin/power map and AETR correction are accepted.
- Core ownership, priorities, stack starting points, queues, rates, and safety invariants are accepted.
- Module boundaries, public contracts, state machines, parameter defaults, risk controls, and reordered phase sequence are accepted.
- The unresolved measurements below are deferred to their named verification phases rather than guessed.

Measurement-dependent items are AK8963 presence, IMU mounting transform, radio endpoints/live EdgeTX order, servo mechanical signs/centers, BMP388 address/pull-ups, battery calibration scale, motor direction, and the airframe manufacturer's center-of-gravity location. The CG value is required before Phase 19 ground/flight approval.
