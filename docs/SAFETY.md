# GASB ONE Safety Rules

- Treat the Rev3 guide as hardware truth and `GASB_ONE_Stepwise_Codegen_Plan.md` as the correction/phase authority.
- Never use GP3 for an actuator or GP23/24/25/29 for external hardware.
- USB CDC and dedicated SWD are the only debug paths; UART0 and UART1 remain reserved for CRSF and GPS.
- No actuator power before Phase 13, no motor power before Phase 18, and no propeller during debugger or bench work.
- Core 1 performs no allocation, blocking service I/O, logging, filesystem, network, flash, or printing.
- Wi-Fi is unavailable while armed. HTTP/CLI requests never directly command hardware.
- Flash/configuration/calibration/test mutations are disarmed-only and state-validated.
- A compile, flash, sensor reading, moving servo, or clean dashboard is not evidence of flight readiness.
- Stop the current phase on a wiring, source, power, timing, health, or safety conflict. Record it; do not improvise around it.
