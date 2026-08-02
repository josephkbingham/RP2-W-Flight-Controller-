<!-- Generated from the preserved DOCX with Pandoc. Do not edit this copy by hand. -->

> Source: `../GASB_ONE_RP2350_madflight_Build_Guide_Rev3.docx`  
> Source SHA-256: `e6a409c6749c3d695550977310faa5342210e1d0f9d5cbb710c6a7cce53a3465`  
> Extraction: `pandoc --from=docx --to=gfm --wrap=none --extract-media=.`; generated media moved from `media/` to `images/` and links updated.

**GASB ONE**

RP2350 / madflight Flight Controller

*Wiring, Power, Pinout, Elevon Mixing and Bring-Up*

Flying wing · 1 × BE1806 motor · 2 × MG90S elevon servos

Raspberry Pi Pico 2 W · MPU-9250 IMU · madflight v2.3.0 · ExpressLRS

Revision 3 — 25 July 2026

# **Contents**

**1. Configuration Summary and What Changed**

**2. Bill of Materials**

**3. Passive Component Schedule**

**4. Power Budget and Voltage Tables**

**5. Pinout**

**6. Per-Module Connection Guide**

> Figure 1 — Power Distribution & Voltage Map
> 
> Figure 2 — Module Connection Map

**7. Power Distribution Rules**

**8. Firmware Configuration**

**9. Elevon Mixing**

> Figure 3 — Elevon Mixing

**10. Bring-Up Procedure**

**11. Drivers and Code You Need to Add**

**12. Pre-First-Flight Checklist**

# **1. Configuration Summary and What Changed**

Revision 3 confirms the IMU and airframe choices, replaces the single-converter power scheme with a split dual-buck design built around the modules already on hand, and adds the wiring, voltage and passive-component detail needed to actually build the aircraft.

| **Item**     | **Earlier draft**                           | **Confirmed for this build**                                                                                                                                               |
| ------------ | ------------------------------------------- | -------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| IMU          | BNO055 (unsupported) — replacement required | MPU-9250 on SPI0. Natively supported, 9-DOF with AK8963 magnetometer, and the same sensor madflight's own Plane example was flight-tested with.                            |
| Airframe     | Layout undecided                            | Flying wing. Two servos driving left and right elevons.                                                                                                                    |
| Mixer        | N/A                                         | Custom elevon mix required — each output becomes pitch ± roll. See section 9.                                                                                              |
| Servo driver | Question raised                             | None needed. RP2350 drives servos natively. What is needed is power separation — two 5 V buck modules, one per rail — plus an optional logic buffer. See sections 3 and 7. |
| Magnetometer | Would be needed separately with a 6-DOF IMU | Already on board — the MPU-9250's AK8963. No extra part.                                                                                                                   |
| 5 V supply   | Single 3 A UBEC                             | Two 5 V / 1.8 A buck modules from the 5-pack already on hand. One feeds servos only, one feeds electronics only. Better than a single larger converter — see section 7.2.  |

<table>
<tbody>
<tr class="odd">
<td><p><strong>The MPU-9250 counterfeit problem is worth knowing about before you wire it.</strong></p>
<p>madflight's own sensor table warns that many parts sold as MPU-9250 are relabelled MPU-6500 dies with no magnetometer inside. If the AK8963 does not respond at I2C sub-address 0x0C during startup, you have a 6-axis part. The aircraft still flies perfectly well in FBWA without a magnetometer — heading simply comes from gyro integration — so this is a disappointment rather than a blocker. Worth checking at bring-up stage 1 so you know what you have.</p></td>
</tr>
</tbody>
</table>

## **1.1 Design assumptions**

  - **Board:** Raspberry Pi Pico 2 W. GPIO 23, 24, 25 and 29 are consumed by the CYW43439 Wi-Fi chip and are unavailable. On a non-W Pico 2 they are free.

  - **Battery:** 3S LiPo, 11.1 V nominal, 12.6 V charged. 2300 KV on 4S with a 6x4 prop overspeeds an 1806 motor — stay on 3S.

  - **Firmware:** madflight v2.3.0 Plane example, Arduino IDE, arduino-pico core v4.x or later, FreeRTOS SMP.

  - **Every peripheral is a separate breakout module** wired point-to-point. Section 6 gives per-module pin-for-pin wiring; Figure 2 shows the same information graphically.

# **2. Bill of Materials**

## **2.1 Modules**

| **\#** | **Module**                       | **Key specifications**                                                                                                | **Bus** | **Supply**          |
| ------ | -------------------------------- | --------------------------------------------------------------------------------------------------------------------- | ------- | ------------------- |
| 1      | Raspberry Pi Pico 2 W            | RP2350, dual Cortex-M33 @150 MHz with FPU, 520 KB SRAM, 4 MB flash, 26 GPIO at 3.3 V, 24 PWM channels, 3 × 12-bit ADC | —       | VSYS 1.8–5.5 V      |
| 2      | MPU-9250 IMU breakout            | Gyro 8 kHz, accel 4 kHz, AK8963 magnetometer 100 Hz. 9-DOF.                                                           | SPI0    | 3.3 V               |
| 3      | RadioMaster RP3 ELRS Nano RX     | ExpressLRS 2.4 GHz, CRSF over UART, uninverted full duplex                                                            | UART0   | 5 V in, 3.3 V logic |
| 4      | u-blox NEO-6M GPS module         | NMEA, 9600 baud default, up to 5 Hz, \~2.5 m CEP, onboard 3.3 V regulator                                             | UART1   | 5 V in, 3.3 V logic |
| 5      | BMP388 barometer (CJMCU-388)     | 300–1250 hPa, \~8 Pa relative (\~66 cm), 200 Hz max, addr 0x76/0x77                                                   | I2C0    | 3.3 V               |
| 6      | FLYCOLOR 30 A ESC                | 30 A continuous, 2–4S, 50–490 Hz PWM input. Internal 5 V/1 A BEC left unused.                                         | PWM     | 11.1 V              |
| 7      | MG90S servo × 2                  | Metal gear, \~13.4 g, \~1.8–2.2 kg·cm at 6 V, \~0.10 s/60°, 50 Hz, 500–2400 µs                                        | PWM     | 5 V                 |
| 8      | BE1806 2300 KV motor             | 1806 stator, 3-phase, 6×4 prop                                                                                        | via ESC | 11.1 V              |
| 9      | 5 V buck module × 2              | DC 5–30 V in, fixed 5 V out, 1.8 A. Switching. Buck \#1 → servos, Buck \#2 → electronics.                             | —       | 11.1 V in           |
| 10     | 74AHCT125 quad buffer (optional) | TTL-level inputs, 5 V CMOS outputs. 3.3 V → 5 V logic translation.                                                    | —       | 5 V                 |

## **2.2 Parts to buy**

| **Part**                                                            | **Qty** | **Approx.**   | **Priority**                     |
| ------------------------------------------------------------------- | ------- | ------------- | -------------------------------- |
| 5 V / 1.8 A buck modules                                            | 2       | already owned | Required — use two, not one      |
| SS24 Schottky diode, 2 A / 40 V (or 1N5822)                         | 1       | $0.50         | Required                         |
| Resistors: 10 kΩ 1 %, 2.2 kΩ 1 %, 330 Ω                             | 1 each  | $0.30         | Required                         |
| Electrolytics: 1000 µF/25 V, 470 µF/10 V, 100 µF/25 V — all low-ESR | 1 each  | $2            | Required                         |
| Ceramics: 100 nF X7R × 5, 10 µF × 1                                 | —       | $1            | Required                         |
| LED, 3 mm or 5 mm, any colour                                       | 1       | $0.10         | Required                         |
| 74AHCT125 quad buffer, DIP or SOIC                                  | 1       | $1            | Recommended                      |
| Micro SD card module (black box logging on SPI1)                    | 1       | $1            | Optional                         |
| 4.7 kΩ resistors for I2C pull-ups                                   | 2       | $0.10         | Only if BMP388 module lacks them |

# **3. Passive Component Schedule**

Every capacitor, diode and resistor in the aircraft, with a reason for each. Reference designators match Figures 1 and 2.

## **3.1 Capacitors**

| **Ref**  | **Value**          | **Type**             | **Placement**                                                                     | **Why it is there**                                                                                                                                                                                                                             |
| -------- | ------------------ | -------------------- | --------------------------------------------------------------------------------- | ----------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| C1       | 1000 µF / 25 V     | Low-ESR electrolytic | Across the ESC's battery input, as physically close to the ESC as the leads allow | Absorbs commutation ripple from the ESC. Without it the FETs see voltage spikes on every switching cycle. Standard practice on any brushless setup, and the single most common cause of premature ESC death when omitted.                       |
| C2a, C2b | 100 µF / 25 V each | Electrolytic         | Across the input terminals of each buck module                                    | Stabilises the converter input when the motor draws a sudden current step and the pack voltage dips. One per module.                                                                                                                            |
| C3       | 470 µF / 10 V      | Low-ESR electrolytic | Across the 5 V servo rail, close to the servo connectors                          | The main brownout defence. Two MG90S servos slamming to a new position pull an inrush the buck converter cannot answer instantly — its control loop needs tens of microseconds to respond. This capacitor supplies that first few milliseconds. |
| C4       | 100 nF             | Ceramic X7R          | 74AHCT125 Vcc to GND, within 10 mm of the pin                                     | Standard logic decoupling. Omit it and the buffer can produce glitches on fast edges.                                                                                                                                                           |
| C5       | 10 µF + 100 nF     | Ceramic (both)       | Pico VSYS pin 39 to GND                                                           | Smooths VSYS against servo-induced ripple on the shared 5 V rail. The 10 µF handles bulk, the 100 nF handles high frequency.                                                                                                                    |
| C6, C7   | 100 nF each        | Ceramic X7R          | At the Vcc pin of the MPU-9250 and the BMP388                                     | Most breakouts already have these. Add them anyway if your supply wires run more than a few centimetres.                                                                                                                                        |
| C8       | 100 nF             | Ceramic              | GP28 to GND, at the Pico end of the divider                                       | Filters switching noise off the battery-voltage reading. Without it the reported pack voltage jitters by a few tenths of a volt.                                                                                                                |
| C9       | 100 µF / 10 V      | Electrolytic         | Across the electronics rail, at Buck \#2's output                                 | Bulk reservoir for the FC, receiver and GPS rail. Cheap insurance against the ripple these small modules produce under load.                                                                                                                    |

## **3.2 Diode**

| **Ref** | **Part**         | **Rating**         | **Orientation**                                                                           | **Why it is there**                                                                                                                                                                                                                                                                                                                                             |
| ------- | ---------------- | ------------------ | ----------------------------------------------------------------------------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| D1      | SS24 (or 1N5822) | 2 A, 40 V Schottky | Anode to the electronics rail (Buck \#2 output), cathode (banded end) to Pico VSYS pin 39 | Lets you have USB and the battery connected at the same time without the USB 5 V back-feeding into the buck module's output. The Schottky forward drop of roughly 0.3 V puts VSYS at about 4.7 V, comfortably inside the Pico's 1.8–5.5 V window. This is not optional — without it you will eventually plug in USB with a pack connected and damage something. |

## **3.3 Resistors**

| **Ref** | **Value**         | **Placement**        | **Why it is there**                                                                                                                                                   |
| ------- | ----------------- | -------------------- | --------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| R1      | 10 kΩ, 1 %        | VBAT to GP28         | Upper leg of the battery divider. 1 % tolerance because the reading feeds your low-voltage alarm.                                                                     |
| R2      | 2.2 kΩ, 1 %       | GP28 to GND          | Lower leg. Ratio 0.180 gives 2.27 V at 12.6 V and 3.02 V at 16.8 V — safe even if you later fit a 4S pack.                                                            |
| R3      | 330 Ω             | GP6 to LED anode     | Current limit for the external status LED. The Pico 2 W's onboard LED sits on the Wi-Fi chip and cannot be driven by madflight.                                       |
| R4, R5  | 4.7 kΩ (optional) | SDA and SCL to 3.3 V | I2C pull-ups. Only fit these if your BMP388 breakout does not already have them — most CJMCU-388 boards do. Two sets of pull-ups in parallel makes the bus too stiff. |

# **4. Power Budget and Voltage Tables**

## **4.1 Supply voltage for every module**

| **Module**     | **Supply**    | **Source**                  | **Logic level**    | **Safe on a 3.3 V GPIO?**                                |
| -------------- | ------------- | --------------------------- | ------------------ | -------------------------------------------------------- |
| Pico 2 W       | 4.7 V at VSYS | Electronics rail via D1     | 3.3 V              | —                                                        |
| MPU-9250       | 3.3 V         | Pico 3V3(OUT) pin 36        | 3.3 V              | Yes — native                                             |
| BMP388         | 3.3 V         | Pico 3V3(OUT) pin 36        | 3.3 V              | Yes — native                                             |
| RP3 ELRS RX    | 5.0 V         | Electronics rail — Buck \#2 | 3.3 V              | Yes — module regulates internally and its UART is 3.3 V  |
| NEO-6M GPS     | 5.0 V         | Electronics rail — Buck \#2 | 3.3 V              | Yes — onboard MIC5205 regulator, TX idles at 3.3 V       |
| MG90S servo ×2 | 5.0 V         | Servo rail — Buck \#1       | accepts 3.3 V in   | Output only — no signal returns to the Pico              |
| FLYCOLOR ESC   | 11.1 V        | Battery direct              | accepts 3.3 V in   | Output only. Leave the ESC's red BEC wire disconnected.  |
| 74AHCT125      | 5.0 V         | Electronics rail — Buck \#2 | 3.3 V in / 5 V out | Inputs are TTL-threshold, so 3.3 V reads as a solid high |

<table>
<tbody>
<tr class="odd">
<td><p><strong>RP2350 GPIO is not 5 V tolerant.</strong></p>
<p>Every 5 V-powered module in this build happens to have 3.3 V logic outputs, so nothing in the wiring above needs a level shifter on the input side. If you add anything later — a telemetry sensor, a servo tester, an old receiver — check its output level before it touches a GPIO pin. A 5 V logic high on an RP2350 input is a dead pin at best.</p></td>
</tr>
</tbody>
</table>

## **4.2 Current budget — Buck \#1, servo rail**

| **Load**                       | **Typical**                    | **Peak** | **Note**                                                       |
| ------------------------------ | ------------------------------ | -------- | -------------------------------------------------------------- |
| **MG90S servo — left elevon**  | \~10 mA idle / \~250 mA moving | \~700 mA | Stall figure. Brief, but real.                                 |
| **MG90S servo — right elevon** | \~10 mA idle / \~250 mA moving | \~700 mA | Same.                                                          |
| **TOTAL**                      | \~500 mA in flight             | \~1.4 A  | 78 % of the module's 1.8 A rating — acceptable with C3 fitted. |

## **4.3 Current budget — Buck \#2, electronics rail**

| **Load**                 | **Typical** | **Peak** | **Note**                                               |
| ------------------------ | ----------- | -------- | ------------------------------------------------------ |
| **Pico 2 W (Wi-Fi off)** | \~40 mA     | \~60 mA  | Includes the 3.3 V sensor rail                         |
| **Pico 2 W (Wi-Fi on)**  | \~120 mA    | \~250 mA | Only if you enable the radio                           |
| **MPU-9250**             | \~4 mA      | \~5 mA   | Via the Pico's 3V3 regulator                           |
| **BMP388**               | \~1 mA      | \~1 mA   | Via the Pico's 3V3 regulator                           |
| **NEO-6M GPS**           | \~50 mA     | \~100 mA | Higher during initial acquisition                      |
| **RP3 ELRS receiver**    | \~100 mA    | \~150 mA | Varies with packet rate                                |
| **74AHCT125**            | \~1 mA      | \~5 mA   | Negligible                                             |
| **TOTAL**                | \~200 mA    | \~510 mA | 28 % of rating even with Wi-Fi on. Plenty of headroom. |

*The peak column on the servo rail is the one that matters. Servo stall current is brief, but a rail that sags below about 3 V for even a few milliseconds resets the RP2350 — and a flight controller that reboots in flight does not recover in time. Splitting the rails means that sag, if it happens at all, never reaches the flight controller.*

<table>
<tbody>
<tr class="odd">
<td><p><strong>Do not put everything on one module.</strong></p>
<p>A single 1.8 A converter would sit at roughly 95 % of rating during a two-servo stall, with no margin and nothing between the servo transient and the FC. The 1.8 A figure on these small modules is also usually a short-term rating rather than a continuous one. You own five — use two.</p></td>
</tr>
</tbody>
</table>

# **5. Pinout**

*This follows madflight's stock RP2040/RP2350 pin map, so almost every pin parameter can stay at its default. Physical pin numbers are for the 40-pin Pico 2 W, counting from pin 1 at the USB end.*

| **GPIO** | **Pin** | **madflight parameter** | **Connects to**           | **Notes**                                     |
| -------- | ------- | ----------------------- | ------------------------- | --------------------------------------------- |
| GP0      | 1       | pin\_ser0\_tx           | RP3 receiver RX pad       | Telemetry out                                 |
| GP1      | 2       | pin\_ser0\_rx           | RP3 receiver TX pad       | CRSF control in                               |
| GP2      | 4       | pin\_out0               | ESC signal                | Shares a PWM slice with GP3                   |
| GP3      | 5       | pin\_out1               | LEAVE EMPTY               | Locked to GP2's frequency                     |
| GP4      | 6       | pin\_out2               | Servo 1 — LEFT elevon     | Shares a slice with GP5, both 50 Hz           |
| GP5      | 7       | pin\_out3               | Servo 2 — RIGHT elevon    | Shares a slice with GP4                       |
| GP6      | 9       | pin\_led                | Status LED via 330 Ω      | Set pin\_led 6 in config                      |
| GP7      | 10      | pin\_out5               | spare                     | Third surface, drop hook, etc.                |
| GP8      | 11      | pin\_ser1\_tx           | NEO-6M RX                 | Optional, for reconfiguring the GPS           |
| GP9      | 12      | pin\_ser1\_rx           | NEO-6M TX                 | NMEA in at 9600 baud                          |
| GP10     | 14      | pin\_i2c1\_sda          | unused                    | I2C IMU bus — not used with SPI               |
| GP11     | 15      | pin\_i2c1\_scl          | unused                    |                                               |
| GP12     | 16      | pin\_spi1\_miso         | SD card MISO (optional)   | Black box logging                             |
| GP13     | 17      | pin\_bbx\_cs            | SD card CS (optional)     |                                               |
| GP14     | 19      | pin\_spi1\_sclk         | SD card SCK (optional)    |                                               |
| GP15     | 20      | pin\_spi1\_mosi         | SD card MOSI (optional)   |                                               |
| GP16     | 21      | pin\_spi0\_miso         | MPU-9250 AD0 / SDO        | SPI0 — control critical                       |
| GP17     | 22      | pin\_imu\_cs            | MPU-9250 NCS              |                                               |
| GP18     | 24      | pin\_spi0\_sclk         | MPU-9250 SCL / SCLK       |                                               |
| GP19     | 25      | pin\_spi0\_mosi         | MPU-9250 SDA / SDI        |                                               |
| GP20     | 26      | pin\_i2c0\_sda          | BMP388 SDA                |                                               |
| GP21     | 27      | pin\_i2c0\_scl          | BMP388 SCL                |                                               |
| GP22     | 29      | pin\_imu\_int           | MPU-9250 INT              | Mandatory — madflight will not run without it |
| GP23     | —       | —                       | RESERVED (CYW43)          | Wi-Fi chip                                    |
| GP24     | —       | —                       | RESERVED (CYW43)          | Wi-Fi chip                                    |
| GP25     | —       | —                       | RESERVED (CYW43)          | Onboard LED on non-W Pico 2 only              |
| GP26     | 31      | — (ADC0)                | spare                     |                                               |
| GP27     | 32      | pin\_bat\_i             | Current sensor (optional) | ADC1                                          |
| GP28     | 34      | pin\_bat\_v             | Battery divider tap       | ADC2 — R1/R2/C8                               |
| GP29     | —       | —                       | RESERVED (CYW43)          | Wi-Fi chip                                    |

## **5.1 The PWM timer-pairing constraint**

The one RP2350 hardware quirk that will bite you. madflight's documentation states it directly:

> OUT: Consecutive even/odd PWM pins (e.g. pins 2,3 or 10,11)
> 
> share the same timer and have the same frequency.

The plan above is built around it. GP2/GP3 are one pair; GP4/GP5 are another. The ESC sits alone on GP2 so its frequency is independent, and GP3 is deliberately empty. Both elevon servos share the GP4/GP5 pair at 50 Hz — which for two surfaces that must move in sync is exactly what you want.

<table>
<tbody>
<tr class="odd">
<td><p><strong>Never put a servo on GP3.</strong></p>
<p>It would be forced to whatever rate the ESC on GP2 is running. If you later switch the ESC to a faster protocol, that servo gets commanded far outside its 50–330 Hz tolerance and will buzz, overheat and strip its gears. Use GP7 (pin_out5) if you need a third output.</p></td>
</tr>
</tbody>
</table>

# **6. Per-Module Connection Guide**

Each module wired pin-for-pin. Figure 2 shows the same information as a diagram. Wire and verify one module at a time, in this order — it matches the bring-up stages in section 10.

## **6.1 MPU-9250 IMU module → SPI0**

| **Module pin**   | **Pico 2 W** | **Physical pin** | **madflight parameter** |
| ---------------- | ------------ | ---------------- | ----------------------- |
| SCL / SCLK / SPC | GP18         | 24               | pin\_spi0\_sclk         |
| SDA / SDI / MOSI | GP19         | 25               | pin\_spi0\_mosi         |
| AD0 / SDO / MISO | GP16         | 21               | pin\_spi0\_miso         |
| NCS / CS         | GP17         | 22               | pin\_imu\_cs            |
| INT              | GP22         | 29               | pin\_imu\_int           |
| VCC              | 3V3(OUT)     | 36               | — (plus C6, 100 nF)     |
| GND              | GND          | 38               | — star ground           |

  - Mount on foam tape at the centre of gravity. Vibration is the largest source of bad attitude estimates on a fixed wing, and a flying wing puts the motor close to everything.

  - Note the orientation you mount it in — you will encode it in imu\_align and verify it at stage 2.

  - Keep all five signal wires under 10 cm. This bus runs at 1 kHz and is the one thing that must never glitch.

  - Many MPU-9250 breakouts have I2C level-shifters on board. If yours does, feed it 3.3 V rather than 5 V so the shifters sit transparent — level-shifted SPI at 1 MHz is a known source of intermittent faults.

## **6.2 RadioMaster RP3 ELRS receiver → UART0**

| **RP3 pad** | **Pico 2 W**                | **Physical pin** | **Note**                                                    |
| ----------- | --------------------------- | ---------------- | ----------------------------------------------------------- |
| TX          | GP1                         | 2                | Receiver transmits, FC receives. Crossed — this is correct. |
| RX          | GP0                         | 1                | Telemetry back to the handset.                              |
| 5 V / VCC   | Electronics rail (Buck \#2) | —                | Not the Pico's 3V3 pin.                                     |
| GND         | GND                         | common           | Shared ground is mandatory.                                 |

*CRSF is uninverted and full duplex. There is no inverter, no softserial and no half-duplex setting to configure. If you find yourself reaching for one, something else is wrong.*

## **6.3 u-blox NEO-6M GPS → UART1**

| **Module pin** | **Pico 2 W**                | **Physical pin** | **Note**                                           |
| -------------- | --------------------------- | ---------------- | -------------------------------------------------- |
| TX             | GP9                         | 12               | NMEA into the FC                                   |
| RX             | GP8                         | 11               | Optional — needed only to reconfigure rate or baud |
| VCC            | Electronics rail (Buck \#2) | —                | Onboard regulator; TX still idles at 3.3 V         |
| GND            | GND                         | common           |                                                    |

Mount the antenna patch facing the sky with a clear view, away from the ESC and the receiver. First fix from cold can take several minutes — that is normal, not a fault.

## **6.4 BMP388 barometer → I2C0**

| **Module pin** | **Pico 2 W** | **Physical pin** | **Note**                                                                   |
| -------------- | ------------ | ---------------- | -------------------------------------------------------------------------- |
| SDA / SDI      | GP20         | 26               | Pull-ups usually already on the breakout                                   |
| SCL / SCK      | GP21         | 27               |                                                                            |
| VCC / VIN      | 3V3(OUT)     | 36               | Plus C7, 100 nF. Check your board — some CJMCU-388 variants are 3.3 V only |
| GND            | GND          | 38               |                                                                            |
| SDO            | GND or VCC   | —                | Selects address 0x76 or 0x77 — leave at the board default                  |
| CS             | VCC          | —                | Tie high to force I2C mode on dual-interface modules                       |

Shield the sensor port from prop wash and from air moving through the fuselage — a scrap of open-cell foam over it is the standard fix. An unshielded barometer reports an altitude change every time airspeed changes, which on a wing is constantly.

## **6.5 ESC, servos and LED**

| **Device**             | **Signal**  | **Signal source**        | **Power**              | **Ground**  |
| ---------------------- | ----------- | ------------------------ | ---------------------- | ----------- |
| FLYCOLOR ESC           | GP2 (pin 4) | via 74AHCT125 if fitted  | Battery direct, 11.1 V | Star ground |
| Servo 1 — LEFT elevon  | GP4 (pin 6) | via 74AHCT125 if fitted  | Servo rail (Buck \#1)  | Star ground |
| Servo 2 — RIGHT elevon | GP5 (pin 7) | via 74AHCT125 if fitted  | Servo rail (Buck \#1)  | Star ground |
| Status LED             | GP6 (pin 9) | direct, through R3 330 Ω | —                      | Star ground |
| ESC BEC red wire       | —           | —                        | LEAVE DISCONNECTED     | —           |

Three phase wires run from ESC to motor. Rotation direction is set by which two of the three you swap — you will check and correct that at stage 6, with the prop off.

## **6.6 74AHCT125 buffer (optional but recommended)**

  - Power Vcc from the electronics rail, GND to star ground, and add C4 (100 nF) across those two pins within 10 mm.

  - Tie all four OE pins to GND. They are active-low, so grounding them keeps all channels permanently enabled.

  - Feed GP2, GP4 and GP5 into three of the four inputs; take the ESC and servo signals from the matching outputs.

  - The fourth channel is spare — leave its input tied to GND rather than floating.

  - **No firmware change of any kind is required.** The buffer is electrically transparent: madflight still generates the pulses on its own hardware PWM pins, and the buffer only re-drives them at a cleaner 5 V level.

![](./images/image1.png)

*Figure 1 — Power distribution and voltage map. Reference designators match section 3.*

![](./images/image2.png)

*Figure 2 — Module connection map. Signal wiring only; supply for each module is on Figure 1.*

# **7. Power Distribution Rules**

Figure 1 is the authoritative diagram. These are the rules behind it, in order of how badly it goes if you ignore them.

  - **D1 into VSYS is not optional.** Without it, plugging in USB while a pack is connected back-feeds 5 V into Buck \#2's output. The Schottky drop leaves VSYS around 4.7 V, well inside the Pico's 1.8–5.5 V range.

  - **Do not power the servos from the ESC's BEC.** 1 A against a 1.4 A servo transient. Leave the ESC's red wire disconnected entirely — that removes any chance of accidentally back-feeding two 5 V sources into each other.

  - **Do not power the servos from the Pico's 3V3 pin.** That regulator supplies the board and two small sensors, nowhere near servo current, and servos want 5 V anyway.

  - **One star ground at the battery negative.** Battery negative, ESC negative, both buck inputs, both buck outputs, Pico GND and every module GND meet at a single point. Daisy-chained grounds create loops that show up as servo twitch and a noisy battery reading, and they are miserable to diagnose once the airframe is closed.

  - **Run the servo-rail ground return as its own wire.** This is the one that undoes all the other work if you get it wrong. Splitting the supply rails achieves nothing if both returns share a single ground wire back to the pack — the servo current still develops a voltage across that shared conductor, and the flight controller sees it as ground bounce. Separate returns, meeting only at the star point.

  - **Keep servo ground return off the sensor ground path.** Servo current is spiky. If it shares copper with the IMU's ground, you inject that noise straight into your attitude estimate.

  - **Fit the bulk capacitors.** C1 protects the ESC; C3 is what stops a servo transient from resetting your flight controller. Both are under a dollar.

  - **Route the three phase wires away from the receiver and GPS.** They carry high-frequency switching current and will desensitise a 2.4 GHz receiver if bundled alongside it.

## **7.2 Working with these buck modules**

The 5–30 V to 5 V modules are almost certainly MP1584EN or LM2596 based. Cheap, efficient and entirely adequate here, with a few habits worth adopting.

  - **Measure the output before you connect anything to it.** Power the module from the pack with nothing on the output and check it with a meter. If your version has an adjustment pot rather than a fixed output, it may arrive set anywhere in its range — and 12 V into a 5 V rail destroys every module downstream in one go.

  - **Check input polarity twice.** These modules generally have no reverse-polarity protection. Backwards input is usually fatal to the module and sometimes to whatever is attached.

  - **Treat 1.8 A as a short-term rating.** Continuous capability on a module this size with no heatsink is realistically lower. The servo rail only reaches 1.4 A on a stall transient, which is fine; a sustained 1.4 A would not be.

  - **Efficiency is roughly 85–90 %.** At the servo rail's in-flight average of \~500 mA that is about 0.4 W of heat — barely warm. Compare against a linear regulator in the same role, which would dissipate 3.8 W.

  - **Mount them where air moves and away from the receiver.** They switch at several hundred kilohertz and radiate. Keep both modules away from the ELRS receiver and its antenna, and away from the GPS patch.

  - **Use the spares.** You have five. Keep one in the field box — a converter failure is otherwise a day-ending problem.

<table>
<tbody>
<tr class="odd">
<td><p><strong>Why a switching converter and not a linear one here.</strong></p>
<p>A linear regulator dissipates (Vin − Vout) x I as heat, so 12.6 V down to 5 V at the servo rail's 1.4 A peak would be 10.6 W — a burn hazard, not an engineering option. Even the modest electronics rail at 200 mA would waste 1.5 W and need a heatsink. Linear regulation only makes sense as a post-regulator across a small voltage step at low current, for example 5 V to 3.3 V for a sensor. Everything upstream of that should switch.</p></td>
</tr>
</tbody>
</table>

## **7.1 Battery divider sizing**

| **Item**               | **Value**        | **Result**                                |
| ---------------------- | ---------------- | ----------------------------------------- |
| R1 — VBAT to GP28      | 10 kΩ, 1 %       | —                                         |
| R2 — GP28 to GND       | 2.2 kΩ, 1 %      | Divider ratio 0.180                       |
| 3S full charge, 12.6 V | → 2.27 V at GP28 | Safe                                      |
| 4S full charge, 16.8 V | → 3.02 V at GP28 | Still safe — headroom if you ever go 4S   |
| C8 — GP28 to GND       | 100 nF ceramic   | Suppresses switching noise on the reading |
| Divider current draw   | \~1 mA at 12.6 V | Negligible against pack capacity          |

Measure actual pack voltage with a multimeter, compare against what madflight reports, and trim the calibration parameter until they agree. Resistor tolerance alone will leave you a few tenths of a volt out.

# **8. Firmware Configuration**

## **8.1 Toolchain**

1.  Arduino IDE → Tools → Board Manager → install arduino-pico v4.x or later (v5.x for fast SDIO card logging).

2.  Tools → Manage Libraries → install madflight.

3.  Tools → Operating System → FreeRTOS SMP. Mandatory — the 1 kHz IMU loop runs on the second core.

4.  Tools → USB Stack → Pico SDK.

5.  Select Raspberry Pi Pico 2 W, ARM mode (not RISC-V) for best library compatibility.

6.  File → Examples → Examples for custom libraries → madflight → Plane.ino.

<table>
<tbody>
<tr class="odd">
<td><p><strong>The Plane example is labelled experimental by its own authors.</strong></p>
<p>madflight's documentation states the Plane program "was only flight-tested in a couple of flights." On top of that, you are adding a custom elevon mixer. Treat every bench check in section 10 as mandatory, fly at a large open field, and keep MANUAL mode on a switch you can reach without looking.</p></td>
</tr>
</tbody>
</table>

## **8.2 madflight\_config**

Edit the madflight\_config multiline string in madflight\_config.h. Because the wiring follows the stock pin map, most pin parameters stay commented out.

> //------------------ IMU (MPU-9250 on SPI0) ------------------
> 
> imu\_gizmo MPU9250
> 
> imu\_bus\_type SPI
> 
> imu\_spi\_bus 0
> 
> imu\_align CW0 // set at stage 2 by measurement, never by guessing
> 
> //pin\_imu\_cs 17 // defaults are already correct for this wiring
> 
> //pin\_imu\_int 22
> 
> //------------------ AHRS ------------------
> 
> ahr\_gizmo MAHONY // MAHONY\_BF / MADGWICK / VQF also available
> 
> //------------------ RC link (UART0, CRSF) ------------------
> 
> rcl\_gizmo CRSF
> 
> rcl\_num\_ch 8
> 
> rcl\_deadband 0 // always 0 for serial receivers
> 
> //------------------ Radio channels (AETR) ------------------
> 
> rcl\_rol\_ch 1 // roll -\> elevon differential
> 
> rcl\_pit\_ch 2 // pitch -\> elevon collective
> 
> rcl\_yaw\_ch 3 // no rudder on a wing; leave mapped, unused
> 
> rcl\_thr\_ch 4
> 
> rcl\_arm\_ch 5 // use a switch, not stick commands
> 
> rcl\_arm\_min 1600
> 
> rcl\_arm\_max 2500
> 
> rcl\_flt\_ch 6 // MANUAL / ROLL / FBWA
> 
> rcl\_flt\_min 1165
> 
> rcl\_flt\_max 1815
> 
> //------------------ Outputs ------------------
> 
> //pin\_out0 2 // ESC GP2 - default
> 
> //pin\_out2 4 // LEFT elevon GP4 - default
> 
> //pin\_out3 5 // RIGHT elevon GP5 - default
> 
> //------------------ Barometer (I2C0) ------------------
> 
> bar\_gizmo BMP388
> 
> bar\_i2c\_bus 0
> 
> //------------------ Magnetometer (inside MPU-9250) ------------------
> 
> mag\_gizmo AK8963 // omit if your part is a relabelled MPU-6500
> 
> //------------------ GPS (UART1) ------------------
> 
> gps\_gizmo UBLOX
> 
> gps\_baud 9600
> 
> //------------------ Battery ------------------
> 
> //pin\_bat\_v 28 // default
> 
> //------------------ Status LED ------------------
> 
> pin\_led 6 // external LED; Pico 2 W onboard LED is on the WiFi chip

<table>
<tbody>
<tr class="odd">
<td><p><strong>Confirm parameter names against your installed version.</strong></p>
<p>The IMU, AHRS, RCL and channel-mapping names above come straight from the madflight v2.3.0 documentation and are reliable. The barometer, magnetometer, GPS and LED names follow madflight's consistent &lt;subsystem&gt;_gizmo convention but should be verified: connect over USB serial at 115200 baud, type 'help' for the command list and 'diff' to dump every live parameter. The CLI is authoritative; this document is not.</p></td>
</tr>
</tbody>
</table>

## **8.3 EdgeTX setup on the RadioMaster Pocket**

  - New model, internal RF module set to ExpressLRS, bound to the RP3.

  - Channel order AETR (usually the EdgeTX default).

  - **Do NOT set up elevon mixing on the transmitter.** This is the important one — see section 9.1.

  - Two-position switch on channel 5 for arming. Pick one you can find without looking; this is your kill switch.

  - Three-position switch on channel 6 for MANUAL / ROLL / FBWA, with MANUAL at one extreme so you can reach it in a panic.

  - ELRS packet rate 250 Hz or lower for a fixed wing. You do not need 500 Hz+, and lower rates buy real range.

  - Once telemetry flows, put pack voltage on the telemetry screen and set a low-voltage alarm.

  - Set around 30 % expo on roll and pitch. Elevons are twitchy near centre and expo makes a wing far easier to trim out on the first flight.

# **9. Elevon Mixing**

A flying wing has two control surfaces doing the work of three. Both moving together is pitch; both moving oppositely is roll. The mixer that combines those two commands is the only real code you have to write for this aircraft.

## **9.1 Mix in the flight controller, never in the transmitter**

EdgeTX can do elevon mixing on the handset, and for a plain manual-control wing that is the normal way to do it. Do not do it here.

madflight's stabilisation runs on roll and pitch as separate axes. It reads your stick input as a roll command and a pitch command, runs each through its own PID controller, and produces a roll correction and a pitch correction. If the transmitter has already mixed roll and pitch into left and right channel values before madflight sees them, the PID loops are being fed nonsense — and their outputs get applied to already-mixed values.

The practical result is that MANUAL mode appears to work perfectly and FBWA does something between useless and actively dangerous. Because MANUAL is the mode you test first, this failure hides until the moment you switch modes in the air.

<table>
<tbody>
<tr class="odd">
<td><p><strong>Keep the transmitter sending unmixed AETR.</strong></p>
<p>Roll on channel 1, pitch on channel 2, exactly as any conventional aircraft would send. The mix belongs at the very end of madflight's control chain, after the PID outputs — which is where the code in 9.3 puts it.</p></td>
</tr>
</tbody>
</table>

## **9.2 The mix**

> left\_elevon = pitch − roll
> 
> right\_elevon = pitch + roll

Both surfaces moving the same direction gives pitch authority; the differential component gives roll. Figure 3 shows what each stick should produce.

### **Saturation — the part that is easy to miss**

With both gains at 1.0, a full-pitch and full-roll command at the same time asks an elevon for twice its available travel. It clips, and the roll component is what gets lost — precisely when you are pulling hard and rolling, which is exactly when you want roll authority most.

Two ways to handle it. Either set both gains around 0.5–0.7 so the worst-case sum stays inside range, or normalise: compute the raw sum, and if the larger of the two magnitudes exceeds 1.0, divide both by that magnitude. The second preserves the ratio between pitch and roll under saturation and is what most mature firmware does. Start with fixed gains of 0.5 for the first flight; it is simpler and you will not be flying near the limits anyway.

## **9.3 Code pattern**

*Below is the shape of the change, not a literal patch. Open the stock Plane.ino, find where it writes aileron and elevator to the outputs, and replace that block. Variable names differ between madflight versions, so read the surrounding code and keep it intact.*

> // ================= ELEVON MIXER =================
> 
> // Replaces the aileron/elevator output block in Plane.ino.
> 
> // Runs AFTER the PID / flight-mode logic, on its outputs.
> 
> const float ELEVON\_PITCH\_GAIN = 0.5f; // start conservative
> 
> const float ELEVON\_ROLL\_GAIN = 0.5f;
> 
> const float ELEVON\_L\_SIGN = +1.0f; // flip to -1.0 at stage 5 if needed
> 
> const float ELEVON\_R\_SIGN = +1.0f; // flip to -1.0 at stage 5 if needed
> 
> // pitch\_cmd and roll\_cmd come from the existing control law,
> 
> // normalised to roughly -1.0 .. +1.0
> 
> float p = ELEVON\_PITCH\_GAIN \* pitch\_cmd;
> 
> float r = ELEVON\_ROLL\_GAIN \* roll\_cmd;
> 
> float left = ELEVON\_L\_SIGN \* (p - r);
> 
> float right = ELEVON\_R\_SIGN \* (p + r);
> 
> // optional: preserve the pitch/roll ratio instead of clipping
> 
> float m = max(fabs(left), fabs(right));
> 
> if (m \> 1.0f) { left /= m; right /= m; }
> 
> left = constrain(left, -1.0f, 1.0f);
> 
> right = constrain(right, -1.0f, 1.0f);
> 
> // map -1..+1 onto the 0..1 output range (1000..2000 us)
> 
> out.set(OUT\_LEFT\_ELEVON, 0.5f + 0.5f \* left); // pin\_out2 GP4
> 
> out.set(OUT\_RIGHT\_ELEVON, 0.5f + 0.5f \* right); // pin\_out3 GP5
> 
> out.set(OUT\_THROTTLE, throttle\_cmd); // pin\_out0 GP2

## **9.4 Setting it up mechanically**

  - Centre both servos at 1500 µs before you connect the linkages, then adjust the pushrods so the elevons sit flush with the wing's trailing edge at neutral. Trimming in software what you should have trimmed in linkage costs you control travel.

  - Set equal throw both ways. Unequal throw on a wing shows up as a roll coupling every time you pull pitch.

  - Start with modest throw — roughly 60 % of what the linkage allows. A wing with full elevon throw is extremely responsive and hard to fly smoothly on a maiden flight. You can always add travel later.

  - Check for binding through the full range with the servo powered. A servo that stalls against a binding linkage draws stall current continuously and will brown out your rail.

![](./images/image3.png)

*Figure 3 — Elevon mixing. Top row shows stick commands; the red box shows the opposite-sense stabilisation check performed at bring-up stage 5.*

# **10. Bring-Up Procedure**

<table>
<tbody>
<tr class="odd">
<td><p><strong>The propeller stays off until stage 6. The battery stays disconnected until stage 4.</strong></p>
<p>Every stage is on the bench. Complete each and confirm the stated result before moving on. If a stage fails, fix it there — diagnosis gets exponentially harder once several subsystems are live at once.</p></td>
</tr>
</tbody>
</table>

## **Stage 0 — Board alone**

  - Nothing connected but USB. Flash the madflight HelloWorld example.

  - Serial monitor at 115200 baud, type 'help'. You should get a command list.

  - **Confirm:** the board enumerates, flashes and gives a CLI prompt. Nothing else can be diagnosed until this works.

## **Stage 1 — IMU on SPI0**

  - Wire the MPU-9250 per section 6.1. USB power only.

  - Flash Plane.ino with the section 8.2 config, still using the stock mixer for now.

  - Read every startup message and fix all errors and warnings before continuing.

  - **Check whether the AK8963 magnetometer is detected.** If it is not, you have a relabelled MPU-6500. Remove the mag\_gizmo line and carry on — FBWA does not require a magnetometer.

  - **Confirm:** IMU detected, no bus errors, status LED not fast-blinking.

## **Stage 2 — IMU orientation and calibration**

madflight uses a North-East-Down body frame: X forward, Y right, Z down. imu\_align describes the yaw-then-roll rotation from the sensor's natural orientation to how you mounted it.

  - Type pacc for live accelerometer values, then hold the airframe in each of three attitudes:

| **Attitude**                | **Expected**    | **Meaning**             |
| --------------------------- | --------------- | ----------------------- |
| Level, wings horizontal     | ax:0 ay:0 az:+1 | Gravity down the Z axis |
| Nose pointed at the ground  | ax:+1 ay:0 az:0 | X axis now vertical     |
| Right wingtip at the ground | ax:0 ay:+1 az:0 | Y axis now vertical     |

  - If any reading is wrong, change imu\_align, re-upload, retest. Repeat until all three are correct — do not proceed on a near miss.

  - Place the airframe level and completely still, type calimu then save. The board reboots after saving.

  - Type pahr and confirm computed roll and pitch track reality as you tilt the airframe.

  - **Confirm:** all three checks pass and pahr reports sane angles. This is the most important step in the procedure — a wrong imu\_align produces an aircraft that flies itself into the ground.

## **Stage 3 — RC link**

  - Wire the RP3 per section 6.2 and bind it if you have not already.

  - Type calradio and follow the prompts, or set endpoints manually in the config.

  - Type ppwm — every channel should read 800–2200 µs and respond to its stick.

  - Type prcl and verify: throttle 0 at idle, 1 at full; roll 0 centred, −1 left, +1 right; pitch 0 centred, −1 nose down, +1 nose up; armed toggles 0/1; flightmode steps 0/1/2.

  - **Verify roll and pitch arrive as separate channels.** If moving the roll stick alone changes the pitch reading, the transmitter is mixing — go back and remove it (section 9.1).

  - **Confirm:** every stick and switch produces the expected value, and arming toggles cleanly.

## **Stage 4 — Elevon mixer, surfaces only**

  - Add the mixer from section 9.3. Wire both servos and Buck \#1. Motor phase wires still unplugged from the ESC.

  - Set MANUAL mode — inputs pass straight through, which is what you want for a mechanical check.

  - Arm. Pull pitch: both elevons should move UP together. Push pitch: both DOWN together.

  - Roll right: right elevon UP, left DOWN. Roll left: the reverse.

  - If pitch works but roll is inverted, flip the sign on the roll term. If both are inverted on one side, flip that side's ELEVON\_x\_SIGN. Change one thing at a time and retest.

  - Set neutral at 1500 µs and mechanically trim the pushrods so the surfaces sit flush.

  - **Confirm:** correct surface, correct direction, equal throw both ways, no binding at the stops.

## **Stage 5 — Stabilisation direction**

The check people skip, and the one that decides whether the aircraft saves itself or kills itself. It takes ninety seconds. Note that these are corrections and therefore the opposite sense to stage 4's stick commands — see Figure 3.

  - Switch to FBWA. Hold the sticks centred. Pick the aircraft up.

  - Pitch the nose DOWN → both elevons must move UP.

  - Bank the aircraft RIGHT → right elevon DOWN, left elevon UP.

  - Bank the aircraft LEFT → left elevon DOWN, right elevon UP.

  - **If any surface moves WITH your motion rather than against it, the stabilisation is reversed on that axis. Fix it before doing anything else.** A reversed axis in FBWA drives the aircraft into the ground within a second of launch.

  - **Confirm:** every surface actively fights the disturbance you apply.

## **Stage 6 — Motor, prop OFF**

  - **PROPELLER REMOVED.** Confirm it out loud. Then reconnect the motor phases and the main battery.

  - Secure the airframe to the bench. An unrestrained wing with a spinning motor will move.

  - Type spinmotors then go, or use the Motors tab in the Betaflight Configurator at app.betaflight.com in Chrome.

  - Confirm the motor spins and note direction. If wrong, swap any two of the three phase wires.

  - Arm normally and confirm smooth proportional throttle with no cogging or stutter.

  - **Watch the status LED while running the motor at part throttle.** If it starts blinking slowly, the IMU loop is overrunning — usually vibration or a marginal SPI connection. Fix that now.

  - **Confirm:** correct rotation, smooth response, disarm stops the motor instantly.

## **Stage 7 — Sensors and telemetry**

  - Type calinfo and confirm the barometer reports plausible altitude with low standard deviation while stationary — a BMP388 should sit near 3 Pa RMS.

  - Take the GPS outdoors with clear sky and wait for a fix. Confirm satellite count and coordinates. A cold first fix can take several minutes.

  - Confirm pack voltage appears on the Pocket's telemetry screen and matches a multimeter. Trim the calibration if not.

  - Calibrate the magnetometer if you have one — madflight's Plane documentation flags this as important.

  - **Confirm:** barometer stable, GPS locked, battery voltage accurate on the handset.

## **Stage 8 — Balance and first flight**

  - **Set the centre of gravity per your airframe's specification.** On a flying wing this matters more than any PID value you will ever tune — a tail-heavy wing is unflyable regardless of how good the stabilisation is.

  - Ground range test the ELRS link per ExpressLRS's standard procedure.

  - Power up and let the aircraft sit completely still for 15 seconds — madflight re-calibrates gyro bias during this window, and moving it corrupts the calibration.

  - Launch in MANUAL. Trim it out and confirm it flies straight and level under direct control before trusting any stabilisation.

  - Only once it flies cleanly in MANUAL, switch to FBWA at altitude with plenty of airspace around you.

  - Tune PID gains for quick response without oscillation: raise gain until the surfaces start to hunt, then back off meaningfully.

  - **Confirm:** a controlled landing with the airframe intact.

# **11. Drivers and Code You Need to Add**

| **Component**              | **Status in madflight**                    | **Work required**                                                                        |
| -------------------------- | ------------------------------------------ | ---------------------------------------------------------------------------------------- |
| MPU-9250 IMU               | Supported natively                         | None. Set imu\_gizmo MPU9250, imu\_bus\_type SPI.                                        |
| AK8963 magnetometer        | Supported natively                         | None — it is inside the MPU-9250.                                                        |
| ExpressLRS RP3 (CRSF)      | Supported natively                         | None. Set rcl\_gizmo CRSF.                                                               |
| FLYCOLOR ESC (PWM)         | Supported natively                         | None. 50–490 Hz PWM is the stock output mode.                                            |
| MG90S servos               | Supported natively                         | None. Servos are PWM outputs on pin\_out\*.                                              |
| BMP388 barometer           | Supported natively                         | None. Set bar\_gizmo BMP388.                                                             |
| NEO-6M GPS                 | Supported natively                         | None. Set gps\_gizmo and baud.                                                           |
| Battery voltage sense      | Supported natively                         | None, but calibrate against a multimeter.                                                |
| Status LED on Pico 2 W     | Default GP25 is on the Wi-Fi chip          | Trivial. External LED on GP6, set pin\_led 6.                                            |
| ELEVON MIXER               | Not in the stock Plane example             | The only real code. \~15 lines, section 9.3. Bench-test at stages 4 and 5 before flying. |
| 74AHCT125 buffer           | N/A — hardware only                        | None. Electrically transparent to the firmware.                                          |
| Wi-Fi / MAVLink over CYW43 | Not wired up for RP2350 in stock madflight | Moderate integration work. Nice to have, not needed to fly.                              |

*The whole aircraft is a stock madflight configuration exercise plus one small mixer. Choosing the MPU-9250 over the BNO055 is what bought you that — everything else drops in.*

# **12. Pre-First-Flight Checklist**

|   | **Check**                                                          | **Stage** |
| - | ------------------------------------------------------------------ | --------- |
| ☐ | Startup log clean — no errors, no warnings                         | 1         |
| ☐ | AK8963 magnetometer presence confirmed either way                  | 1         |
| ☐ | All three accelerometer orientation checks pass                    | 2         |
| ☐ | IMU calibrated with calimu and saved                               | 2         |
| ☐ | pahr reports correct roll and pitch as the airframe is tilted      | 2         |
| ☐ | All RC channels read 800–2200 µs and respond correctly             | 3         |
| ☐ | Roll and pitch arrive as separate, unmixed channels                | 3         |
| ☐ | Arm switch cleanly toggles armed 0 → 1 → 0                         | 3         |
| ☐ | Pitch stick moves both elevons together, correct direction         | 4         |
| ☐ | Roll stick moves elevons differentially, correct direction         | 4         |
| ☐ | Surfaces neutral and flush at 1500 µs, equal throw both ways       | 4         |
| ☐ | FBWA opposes pitch disturbance — both elevons up when nose drops   | 5         |
| ☐ | FBWA opposes roll disturbance — both directions checked            | 5         |
| ☐ | Motor rotation correct, throttle smooth                            | 6         |
| ☐ | Status LED steady under motor vibration (IMU loop not overrunning) | 6         |
| ☐ | Barometer stable, GPS locked, battery voltage accurate             | 7         |
| ☐ | Centre of gravity set per the airframe specification               | 8         |
| ☐ | ELRS ground range test passed                                      | 8         |
| ☐ | Propeller fitted correctly and tight, spinner secure               | 8         |
| ☐ | Aircraft held still 15 s after power-up for gyro bias calibration  | 8         |
| ☐ | MANUAL mode reachable on a switch without looking                  | 8         |
| ☐ | Large open field, nobody downrange                                 | 8         |

## **Sources**

  - madflight documentation v2.3.0 — Getting Started, RP2350/RP2040 boards, Plane example, AHRS, Sensor Boards (madflight.com)

  - ExpressLRS documentation — Receiver Wiring, Configuring FC (expresslrs.org)

  - Raspberry Pi Pico series documentation and RP2350 datasheet (raspberrypi.com)

  - arduino-pico core, earlephilhower (github.com/earlephilhower/arduino-pico)

*Component values, current figures and the elevon mixer code in this document are engineering recommendations derived from the manufacturer specifications and madflight documentation cited above — they are not quoted from a madflight reference design. Verify parameter names and output-variable names against the CLI and the source of the madflight version you actually install.*
