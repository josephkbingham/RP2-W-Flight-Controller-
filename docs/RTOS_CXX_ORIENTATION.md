# C++ and FreeRTOS orientation

This page explains the Phase 10 firmware as it exists today. It is a
reading aid, not a replacement for the safety rules in `SAFETY.md` or the
task/IPC design in `ARCHITECTURE.md`.

## Start at `main()`

`src/main.cpp` runs before any FreeRTOS task. It first configures every
actuator-related GPIO as a plain output held low. It then asks `Application`
to create all tasks and starts the scheduler with `vTaskStartScheduler()`.
After that call succeeds, FreeRTOS owns normal program flow: task functions
run instead of code after the call in `main()`.

## What a task is

A task is similar to a small, independently scheduled `while (true)`
function. FreeRTOS saves the task's registers and stack when another task is
allowed to run, then restores them when it returns to that task. The scheduler
usually runs the ready task with the highest priority.

Tasks here are created with `xTaskCreateStaticAffinitySet()`:

- **Static** means the application provides a `StackType_t[]` stack and a
  `StaticTask_t` control block. Their memory has program lifetime; creating a
  task does not allocate from the FreeRTOS heap.
- **Affinity** pins a task to a hardware core. Mask `0x1` is Core 0 and `0x2`
  is Core 1. Pinning is an ownership rule as well as a performance choice.
- A stack size is measured in `StackType_t` **words**, not bytes. On this
  target a word is four bytes. The `stack_free_words` diagnostic is the lowest
  amount ever left unused, so a small number is a warning that needs a measured
  stack-size review.

## Current task roles

| Task | Core | Why it exists |
|---|---:|---|
| `Core0Startup` | 0 | Boot/self-test, then a Core 0 heartbeat. |
| `FlightLoop` | 1 | Owns SPI0/MPU-9250 and runs the GP22 DRDY-driven 1 kHz acquire/validate/publish path. |
| `Watchdog` | 0 | Feeds the hardware watchdog only after the critical Core 0 and Core 1 heartbeats advance. |
| `Health` | 0 | Updates health, times out maintenance mode, drives the status LED, and publishes a snapshot. |
| `Configuration` | 0 | The sole executor for state-changing CLI commands and flash configuration writes. |
| `Cli` | 0 | Reads a bounded USB serial line and turns it into a typed command. |
| `Http` | 0 | Runs the bounded maintenance HTTP server and Wi-Fi service. |
| `RcInput` | 0 | Owns UART0 CRSF RX parsing, link diagnostics, and bounded telemetry TX scheduling. |
| `Battery` | 0 | Samples and filters GP28/ADC2 battery voltage at 25 Hz. |
| `Barometer` | 0 | Owns I2C0/BMP388 acquisition and recovery at 50 Hz. |
| `Gps` | 0 | Owns UART1 NMEA parsing and GPS publication. |
| `Cyw43Worker`, `LwipTcpip` | 0 | SDK-owned Wi-Fi and TCP/IP workers, present only while the maintenance network is initialized. |

## Scheduling vocabulary used in the source

- `vTaskDelay(pdMS_TO_TICKS(20))` sleeps for *at least* the requested time.
  Use it for a periodic best-effort poll such as the CLI.
- `vTaskDelayUntil(&last_wake, ...)` preserves a regular schedule. The task
  records its previous target wake time and sleeps only until the next target.
  This avoids the slow drift that would happen if work time were added to every
  period.
- `taskENTER_CRITICAL()` / `taskEXIT_CRITICAL()` protect the short copy of the
  maintenance snapshot. Keep such regions tiny: no I/O, allocation, or waiting
  is permitted while in one.
- `std::atomic` is used for individual cross-task/cross-core values. A release
  store publishes an update; an acquire load observes a published update. The
  code uses relaxed ordering only for independent counters where exact ordering
  with other data is unnecessary.
- The IMU/timing diagnostics use a single-writer, many-reader lock-free triple
  buffer. Core 1 never waits for a reader; Core 0 pins and copies one complete
  published generation.

## Ownership rules worth preserving

1. Core 1 stays deterministic: do not add printing, Wi-Fi, filesystem calls,
   dynamic allocation, or slow waits there.
2. Only the `Configuration` task changes the state machine, watchdog configuration,
   parameters, LED test state, or Wi-Fi request. The CLI produces commands;
   it does not perform the mutation itself.
3. The current `SystemCommandQueue` is a bounded single-producer/single-
   consumer ring. Today the CLI is its only producer and `ConfigurationTask` is its
   only consumer. If HTTP or an ISR must produce commands, replace it with a
   FreeRTOS queue or a proven multi-producer design before doing so.
4. Network and web code belongs on Core 0. HTTP responses use a published
   snapshot so a request does not directly inspect several live subsystems.
5. Never use this maintenance network as a flight-control path. Wi-Fi is
   allowed only while the vehicle is disarmed or in maintenance mode.

## Practical reading order

Read `src/main.cpp`, then `Application::CreateTasks()` at the end of
`src/app/Application.cpp`, then each `*Task` function. Next inspect the small
service headers in `include/services/`; they show which data is atomic, bounded,
or state-gated. Finally use `tasks`, `health`, and `status` at the USB CLI to
compare the runtime system with the source.
