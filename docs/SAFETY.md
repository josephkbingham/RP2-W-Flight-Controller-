# GASB ONE Safety Rules

- Treat the Rev3 guide as hardware truth and `GASB_ONE_Stepwise_Codegen_Plan.md` as the correction/phase authority.
- Never use GP3 for an actuator or GP23/24/25/29 for external hardware.
- USB CDC and dedicated SWD are the only debug paths; UART0 and UART1 remain reserved for CRSF and GPS.
- During Phase 10, only a 3.3 V-safe MPU-9250 module may use SPI0 GP16–GP19 and DRDY GP22; keep leads under 10 cm, power from 3.3 V, and share ground.
- The approved BMP388 remains on I2C0 GP20/GP21. Keep SDO at a defined level and retain the verified SDA/SCL pull-ups.
- No actuator power before Phase 13, no motor power before Phase 18, and no propeller during debugger or bench work.
- Core 1 performs no allocation, blocking service I/O, logging, filesystem, network, flash, or printing.
- Wi-Fi is unavailable while armed. HTTP/CLI requests never directly command hardware.
- Flash/configuration/calibration/test mutations are disarmed-only and state-validated.
- A compile, flash, sensor reading, moving servo, or clean dashboard is not evidence of flight readiness.
- Stop the current phase on a wiring, source, power, timing, health, or safety conflict. Record it; do not improvise around it.
