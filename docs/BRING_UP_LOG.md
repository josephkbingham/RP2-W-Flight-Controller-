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
