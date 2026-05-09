# ORBIT Motor Test Stand — Hardware Reference
### Revision 1.0 | Status: VERIFIED DESIGN

> ⚠️ **READ BEFORE TOUCHING ANYTHING**
> This document covers live ignition circuitry. The igniter supply operates at 6–12V and can fire a pyrotechnic device. Never connect an igniter to the circuit while on a bench. Never power the igniter supply unless you are behind cover at a safe distance. Always verify MOSFET gate = LOW before connecting anything to the igniter terminals.

---

## Table of Contents
1. [System Overview](#1-system-overview)
2. [Full BOM](#2-full-bom)
3. [Power Architecture](#3-power-architecture)
4. [ADS1262 ADC Wiring](#4-ads1262-adc-wiring)
5. [Load Cell Wiring](#5-load-cell-wiring)
6. [MOSFET Ignition Circuit](#6-mosfet-ignition-circuit)
7. [Continuity Check Circuit](#7-continuity-check-circuit)
8. [LED & Buzzer Circuit](#8-led--buzzer-circuit)
9. [Complete Pico Pin Map](#9-complete-pico-pin-map)
10. [Grounding Strategy](#10-grounding-strategy)
11. [Pre-Power Safety Checklist](#11-pre-power-safety-checklist)
12. [Calibration Weight Guide](#12-calibration-weight-guide)
13. [Known Failure Modes](#13-known-failure-modes)

---

## 1. System Overview

```
┌─────────────────────────────────────────────────────────────────────────┐
│                         TEST STAND ENCLOSURE                            │
│                                                                         │
│  ┌──────────────┐    SPI     ┌─────────────┐   4-wire    ┌───────────┐ │
│  │  Pico 2W     │◄──────────►│  ADS1262    │◄───────────►│ RSL-301   │ │
│  │  (RP2350)    │            │  32-bit ADC │             │ 300kg     │ │
│  │              │            └─────────────┘             │ Load Cell │ │
│  │  BT Classic  │                                        └───────────┘ │
│  │  SPP         │   GPIO10   ┌─────────────┐                           │
│  │              │───────────►│  MOSFET     │──────────► IGNITER TERM + │
│  │              │            │  IRLZ44N    │                           │
│  │              │   GPIO26   └─────────────┘                           │
│  │              │◄──────────── Continuity sense                        │
│  └──────────────┘                                                      │
│         │                                                               │
│       3.3V / GND (logic rail)         6–12V (igniter supply, isolated) │
└─────────────────────────────────────────────────────────────────────────┘
         │ Bluetooth Classic SPP (5–20m range)
         ▼
  ┌─────────────┐
  │  Windows PC │
  │  Desktop App│
  └─────────────┘
```

---

## 2. Full BOM

| # | Component | Spec | Qty | Source (India) | Notes |
|---|---|---|---|---|---|
| 1 | Raspberry Pi Pico 2 W | RP2350, onboard CYW43439 | 1 | Robu.in / RoboKits | Must be Pico **2** W (not original Pico W) |
| 2 | ADS1262 breakout board | 32-bit, SPI, 5V AVDD | 1 | 7semi.com / AliExpress | ProtoCentral or 7Semi board both fine |
| 3 | Rudrra RSL-301-300KG | S-beam, 2.000 mV/V, IP67 | 1 | rudrrasensor.com | Already sourced |
| 4 | MOSFET IRLZ44N | N-ch, logic-level, 55V/47A, TO-220 | 1 | Robu.in | Logic-level gate (Vgs_th ~1V) — do NOT use IRF540N (not logic level) |
| 5 | Gate resistor | 100Ω, 0.25W, 1% | 1 | Any | Limits gate charge current |
| 6 | Gate pull-down | 10kΩ, 0.25W | 1 | Any | MANDATORY — holds gate LOW on Pico boot |
| 7 | Flyback diode | 1N5822 Schottky, 3A, 40V | 1 | Robu.in | Across igniter terminals, NOT across MOSFET |
| 8 | Continuity R1 | 1kΩ, 0.25W, 1% | 1 | Any | Series sense resistor |
| 9 | Continuity R2 | 10kΩ, 0.25W, 1% | 1 | Any | Pull-up to 3.3V |
| 10 | LED Red (ARM) | 5mm, 2V, 20mA | 1 | Any | |
| 11 | LED Green (SAFE) | 5mm, 2.1V, 20mA | 1 | Any | |
| 12 | LED Blue (BT) | 5mm, 3.2V, 20mA | 1 | Any | |
| 13 | LED resistors | 100Ω, 0.25W (red/green); 68Ω (blue) | 3 | Any | See LED section for calculation |
| 14 | Piezo buzzer | 5V passive, 85dB+ | 1 | Robu.in | Passive type (driven by PWM) |
| 15 | MT3608 boost converter | 5V output, 2A | 1 | Robu.in | Only needed for LiPo-only mode (no USB) |
| 16 | LiPo battery | 3.7V, 2000+ mAh, JST connector | 1 | Robu.in | Powers Pico logic only |
| 17 | Igniter supply | 6–12V, ≥5A bench PSU or LiPo | 1 | — | Completely separate from logic supply |
| 18 | Screw terminal blocks | 2-pin, 3.5mm pitch | 6 | Any | Load cell wires + igniter terminals |
| 19 | XT60 connectors (M+F pair) | XT60 | 2 | Robu.in | Igniter supply input |
| 20 | ABS enclosure | ≥150×100×60mm | 1 | Any | Mount all electronics inside |
| 21 | Heat shrink tubing | Assorted 2/4/6mm | 1 pack | Any | All solder joints |
| 22 | Hookup wire | 22 AWG stranded, assorted colours | 1 pack | Any | Logic wiring |
| 23 | Hookup wire | 18 AWG stranded, red + black | 1m each | Any | Igniter power wiring (higher current) |
| 24 | Decoupling caps | 100nF ceramic + 10µF electrolytic | 4 each | Any | Power rails — see Power section |

**Total estimated cost: ₹2,500–3,500** (excluding load cell and Pico already sourced)

---

## 3. Power Architecture

### 3.1 Two Completely Separate Supplies

```
SUPPLY A — LOGIC (Low voltage, clean)
─────────────────────────────────────
Option 1 (USB connected): 
  USB 5V → Pico VBUS → Pico internal 3.3V LDO → 3.3V logic rail
  USB 5V → Pico VBUS pin (pin 40) → ADS1262 AVDD (5V)

Option 2 (Standalone LiPo):
  LiPo 3.7V → Pico VSYS (pin 39) → Pico internal LDO → 3.3V logic rail
  LiPo 3.7V → MT3608 boost → 5V → ADS1262 AVDD
  ↑ Set MT3608 output to exactly 5.0V BEFORE connecting to ADS1262

SUPPLY B — IGNITION (High current, isolated)
─────────────────────────────────────────────
  6–12V supply → XT60 connector → MOSFET Drain → Igniter → MOSFET Source → GND_IGN
  GND_IGN joined to GND_LOGIC at exactly ONE star ground point inside enclosure
```

### 3.2 Decoupling Capacitors (Do Not Skip These)

Place as physically close to IC power pins as possible:

```
ADS1262 AVDD (5V):
  100nF ceramic cap between AVDD and AGND  ← right at the pin
  10µF electrolytic between AVDD and AGND  ← within 5mm

ADS1262 DVDD (3.3V):
  100nF ceramic between DVDD and DGND

Pico 3V3(OUT) (pin 36) → main 3.3V rail:
  10µF electrolytic at rail entry point

Pico VSYS (pin 39) if on LiPo:
  100µF electrolytic close to pin
```

### 3.3 Power Sequencing

When powering up the system:
1. Power Logic supply first (Pico boots, MOSFET gate = LOW confirmed)
2. Then connect Igniter supply
3. Never reverse this order

---

## 4. ADS1262 ADC Wiring

### 4.1 Pin-to-Pin Connection Table

| ADS1262 Pin | Signal | Connect To | Wire Colour | Notes |
|---|---|---|---|---|
| AVDD | Analog 5V supply | Pico VBUS (USB) or MT3608 out | Red | 5V — not 3.3V |
| AVSS | Analog GND | Star ground point | Black | |
| DVDD | Digital 3.3V supply | Pico 3V3(OUT) pin 36 | Red | |
| DGND | Digital GND | Star ground point | Black | |
| AINP (AIN0) | Positive signal input | Load cell S+ (White) | White | |
| AINN (AIN1) | Negative signal input | Load cell S- (Green) | Green | |
| SCLK | SPI clock | Pico GP2 | Yellow | |
| DIN | SPI MOSI | Pico GP3 | Blue | |
| DOUT/DRDY | SPI MISO + data ready | Pico GP0 | Orange | |
| CS | Chip select (active LOW) | Pico GP1 | Purple | |
| START | Conversion start | Pico GP4 | Grey | |
| RESET | Hardware reset (active LOW) | Pico GP5 | White | Pull HIGH via 10kΩ to DVDD; Pico drives LOW to reset |
| DRDY | Data ready (dedicated, optional) | Pico GP6 | Brown | Use this for interrupt-driven reads |
| REFP0 | External ref + (not used) | NC | — | Leave floating; using internal ref |
| REFN0 | External ref - (not used) | NC | — | Leave floating |
| IDAC1, IDAC2 | Current sources (not used) | NC | — | Not needed for load cell |

### 4.2 SPI Wiring Diagram

```
Pico 2W                          ADS1262 Breakout
─────────                        ────────────────
GP0  (MISO) ◄────────────────── DOUT/DRDY
GP1  (CS)   ──────────────────► CS
GP2  (SCK)  ──────────────────► SCLK
GP3  (MOSI) ──────────────────► DIN
GP4         ──────────────────► START
GP5         ──────────────────► RESET ──┐
GP6         ◄────────────────── DRDY   │
                                        │ 10kΩ
3V3(OUT) pin 36 ─────────────── DVDD ──┘ (pull-up on RESET line)
                 ─────────────── 100nF ─┤
                                        │
VBUS pin 40 ────────────────── AVDD ───┤
                 ─────────────── 100nF ─┤
                 ─────────────── 10µF  ─┤
                                        │
GND ────────────────────────── DGND ───┤
                 ─────────────── AGND ──┘ (star ground point)
```

> **SPI bus speed: 2 MHz maximum.** Do not exceed this in firmware. ADS1262 SPI spec is limited in continuous conversion mode.

> **Wire length:** Keep all SPI wires under 20 cm. Use twisted pairs for MOSI/MISO if over 10 cm.

---

## 5. Load Cell Wiring

### 5.1 Rudrra RSL-301-300KG Wire Colour Code

| Wire Colour | Function | Connect To |
|---|---|---|
| **Red** | Excitation + (E+) | ADS1262 AVDD (5V) |
| **Black** | Excitation − (E−) | ADS1262 AVSS / AGND |
| **White** | Signal + (S+) | ADS1262 AIN0 |
| **Green** | Signal − (S−) | ADS1262 AIN1 |

> If your specific unit has different colours (some batches differ), measure with a multimeter:
> - E+/E− will read ~350Ω between them (full bridge excitation resistance)
> - S+/S− will read ~350Ω between them (full bridge output resistance)
> - E+ to S+ reads ~175Ω (half bridge)

### 5.2 Load Cell Signal Path

```
                    ADS1262
RSL-301-300KG       ───────
E+ (Red)   ──────► AVDD (5V excitation)
E- (Black) ──────► AVSS (GND)

S+ (White) ──────► AIN0 ──► differential
S- (Green) ──────► AIN1 ──► amplifier (PGA x32)

At full load (300kg):
  Output voltage differential = 2.000 mV/V × 5V = 10.0 mV
  ADS1262 PGA x32 input range = ±78.125 mV
  → Signal uses 12.8% of ADC range (good — leaves overload headroom)
```

### 5.3 Load Cell Cable Routing

- Use the load cell's own shielded cable if provided
- If extending the cable, use shielded twisted pair (STP) for S+/S−
- Connect shield to AGND at the ADS1262 end only (NOT at the load cell end — prevents ground loops)
- Keep load cell cable physically away from MOSFET gate wire and igniter supply wiring
- Minimum separation: 5 cm from any power wire, 10 cm from igniter wiring

### 5.4 Mounting Orientation

The RSL-301 is an S-beam load cell. It reads correctly in both **tension** (pull) and **compression** (push). For a static fire test stand:

```
Motor thrust direction →  ─────────────────►
                                            │
                                     [LOAD CELL S-beam]
                                            │
                                     [FIXED STRUCTURE]

Mount with S+ side facing thrust direction.
Secure with M10 or M12 bolts through the load cell's threaded holes (check your specific unit).
Ensure no side-loading — load must be axial only.
```

---

## 6. MOSFET Ignition Circuit

### 6.1 Full Schematic

```
IGNITER SUPPLY +V (6–12V, from XT60)
         │
         │ 18 AWG red wire
         │
    IGNITER TERMINAL A ──────────────────────────┐
                                                  │
                                          ┌───────┴───────┐
                                          │    IGNITER    │  ← pyrotechnic e-match
                                          │  (~1–2 Ohm)   │     or bridgewire
                                          └───────┬───────┘
                                                  │
    IGNITER TERMINAL B ──────────────────────────┤
                                                  │
                                          1N5822  │  cathode
                                         (flyback)├──── cathode end ──► IGNITER TERMINAL A
                                                  │  anode
                                                  │
                                          ┌───────┴───────┐
                                          │  IRLZ44N      │
                                          │  DRAIN        │
                                          │               │
    Pico GP10 ─── 100Ω ──────────────────┤  GATE         │
                           │             │               │
                         10kΩ            │  SOURCE       │
                           │             └───────┬───────┘
                          GND_IGN                │
                          (star gnd)             │ 18 AWG black wire
                                                 │
                                          GND_IGN (star ground point)
                                                 │
                                          GND_LOGIC (Pico GND)
                                          ← joined here, ONLY here →
```

### 6.2 Component Placement Notes

**IRLZ44N MOSFET (TO-220 package):**
- Mount to small heatsink or aluminium enclosure wall if firing pulses > 1 second
- For a 2-second fire pulse into a 1Ω igniter at 12V: P = V²/R = 144W peak — MOSFET handles this thermally for short pulses (check SOA curve if in doubt)
- Mount with thermal paste between TO-220 tab and heatsink

**Flyback diode (1N5822):**
- Cathode (stripe end) connects to IGNITER TERMINAL A (positive supply side)
- Anode connects to IGNITER TERMINAL B (MOSFET drain side)
- This clamps the inductive spike when the igniter bridgewire cuts — critical for protecting MOSFET
- Physical placement: as close to the igniter terminals as possible, not at the MOSFET

**Gate pull-down (10kΩ):**
- Between MOSFET gate and GND_IGN (not GND_LOGIC)
- Physically close to MOSFET gate pin
- This is the most important safety component — ensures gate is LOW during Pico boot, firmware flash, resets, and any undefined GPIO state

**Gate resistor (100Ω):**
- Between Pico GP10 and MOSFET gate
- Limits inrush current into gate capacitance
- Prevents oscillation on gate node

### 6.3 Igniter Terminal Connector

Use a connector that physically cannot be accidentally mated backwards:
- Recommendation: XT30 (smaller) or Anderson Powerpole connectors for the igniter terminals
- Label A and B clearly with permanent marker
- Include a shorting plug (male connector with A and B bridged by a resistor) to fit during transport — removes ability to fire by accident

### 6.4 Voltage Levels Verification

With a multimeter, verify before first igniter connection:
```
Pico IDLE state   → GP10 = 0V    → MOSFET Gate = 0V    → MOSFET OFF ✓
Pico ARM  state   → GP10 = 0V    → MOSFET Gate = 0V    → MOSFET OFF ✓
Pico FIRE command → GP10 = 3.3V  → MOSFET Gate = ~3.2V → MOSFET ON  ✓
  (test with resistive load, never a live igniter, on bench)
```

---

## 7. Continuity Check Circuit

### 7.1 Purpose

Before the system allows arming, it checks whether an igniter is connected and in good electrical condition. This is entirely passive — no current large enough to fire the igniter flows through this path.

Maximum current through sense path:
```
I_max = 3.3V / (R1 + R2) = 3.3 / 11,000 = 0.3 mA
```
A typical e-match fires at 0.5–1A minimum. 0.3mA is completely safe.

### 7.2 Circuit Schematic

```
3.3V (Pico 3V3OUT)
    │
   R2
  10kΩ
    │
    ├────────────────────────► GP26 / ADC0 (Pico)
    │
   R1
  1kΩ
    │
    └── IGNITER TERMINAL B (same terminal that connects to MOSFET Drain)

IGNITER TERMINAL A ──────────────────► IGNITER SUPPLY +V (when firing)
                                        OR connect to GND for continuity test path
```

**Revised topology for isolated igniter supply:**
Since IGNITER TERMINAL A connects to high voltage during firing, the continuity sense connects only to TERMINAL B (the MOSFET drain side), and checks continuity to IGNITER GND through the igniter:

```
3.3V ── R2(10kΩ) ── [SENSE NODE] ── R1(1kΩ) ── IGNITER TERMINAL B
                         │
                      GP26/ADC0

IGNITER TERMINAL A ── to GND_IGN (through igniter)

When igniter is connected (1Ω bridgewire):
  Path: 3.3V → R2(10kΩ) → R1(1kΩ) → Igniter(~1Ω) → GND_IGN
  V_sense = 3.3 × (R1 + R_ign) / (R2 + R1 + R_ign)
           = 3.3 × 1001 / 11001
           ≈ 0.30V  → ADC reads ~372 counts (12-bit, 3.3V ref)
```

### 7.3 ADC Reading Thresholds

| Condition | V_sense | 12-bit ADC Count | Firmware State |
|---|---|---|---|
| Open (no igniter) | ~3.3V | >3800 | `CONT_OPEN` — ARM blocked |
| Good igniter (1–3Ω) | 0.15–0.45V | 186–558 | `CONT_GOOD` — ARM allowed |
| Short circuit (0Ω) | ~0V | <62 | `CONT_SHORT` — ARM blocked, alarm |
| Degraded igniter (>50Ω) | >2.0V | >2480 | `CONT_OPEN` — treated as no igniter |

### 7.4 Sense Path Wiring

```
Pico GP26 ◄──────────────────────── SENSE NODE
                                         │
3V3(OUT) ── R2(10kΩ) ─────────────────── SENSE NODE
                                         │
                           R1(1kΩ) ──────┘
                                         │
                              SCREW TERMINAL B (igniter ─ side)
```

Wire the sense path in **twisted pair** with the continuity return to minimise noise pickup.

---

## 8. LED & Buzzer Circuit

### 8.1 LED Resistor Values

All LEDs driven directly from Pico GPIO (3.3V, max 12mA per pin, 50mA total).

```
Target current: 8mA (bright but safe for Pico GPIO)

Red LED (Vf ≈ 2.0V):   R = (3.3 - 2.0) / 0.008 = 162Ω → use 150Ω
Green LED (Vf ≈ 2.1V): R = (3.3 - 2.1) / 0.008 = 150Ω → use 150Ω
Blue LED (Vf ≈ 3.0V):  R = (3.3 - 3.0) / 0.008 = 37Ω  → use 47Ω
```

### 8.2 LED Wiring

```
Pico GP14 ── 150Ω ── LED_RED   (anode) → LED_RED   (cathode) ── GND
Pico GP15 ── 150Ω ── LED_GREEN (anode) → LED_GREEN (cathode) ── GND
Pico GP16 ── 47Ω  ── LED_BLUE  (anode) → LED_BLUE  (cathode) ── GND
```

Mount LEDs on the enclosure face panel. Use LED holders (5mm clips) for clean mounting.

### 8.3 Status Meanings

| State | Red | Green | Blue | Buzzer |
|---|---|---|---|---|
| IDLE, BT disconnected | OFF | Slow blink (1Hz) | OFF | Silent |
| IDLE, BT connected | OFF | Solid | Solid | Silent |
| CONTINUITY CHECK fail | OFF | OFF | Solid | Short beep |
| ARMED | Fast blink (4Hz) | OFF | Solid | Slow beep (1Hz) |
| FIRE WINDOW (countdown) | Fast blink | OFF | Solid | Faster beeps (4Hz) |
| FIRING | Solid | OFF | Solid | Continuous tone |
| COOLDOWN | OFF | Slow blink | Solid | Silent |
| FAULT | Alternating R/G | — | — | Rapid beeps |

### 8.4 Passive Buzzer Wiring

```
Pico GP17 ── BUZZER + terminal
GND        ── BUZZER - terminal
```

Drive with PWM at 2–4 kHz for audible tone. Passive buzzers require a PWM signal — do not use active buzzers (they have a fixed frequency and ignore PWM frequency changes).

---

## 9. Complete Pico Pin Map

```
Pico 2W Pin Diagram (Top View, USB connector at top)
─────────────────────────────────────────────────────

         ┌─────[USB]─────┐
GP0  1 ──┤               ├── 40  VBUS ──────────────────► ADS1262 AVDD (5V on USB)
GP1  2 ──┤               ├── 39  VSYS ──────────────────► LiPo input (3.7V)
GND  3 ──┤               ├── 38  GND
GP2  4 ──┤               ├── 37  3V3_EN
GP3  5 ──┤               ├── 36  3V3(OUT) ──────────────► ADS1262 DVDD + pull-ups
GP4  6 ──┤               ├── 35  ADC_VREF
GP5  7 ──┤               ├── 34  GP28
GND  8 ──┤               ├── 33  GND
GP6  9 ──┤               ├── 32  GP27
GP7 10 ──┤               ├── 31  GP26 / ADC0 ───────────► Continuity SENSE NODE
GP8 11 ──┤               ├── 30  RUN
GP9 12 ──┤               ├── 29  GP22
GND 13 ──┤               ├── 28  GND
GP10 14 ─┤               ├── 27  GP21
GP11 15 ─┤               ├── 26  GP20
GP12 16 ─┤               ├── 25  GP19
GP13 17 ─┤               ├── 24  GP18
GND  18 ─┤               ├── 23  GND
GP14 19 ─┤               ├── 22  GP17 ────────────────── Buzzer
GP15 20 ─┤               ├── 21  GP16 ────────────────── LED Blue (BT)
         └───────────────┘

Pin assignments:
  GP0  (pin 1)  = SPI0 MISO  ──► ADS1262 DOUT/DRDY
  GP1  (pin 2)  = SPI0 CS    ──► ADS1262 CS
  GP2  (pin 4)  = SPI0 SCK   ──► ADS1262 SCLK
  GP3  (pin 5)  = SPI0 MOSI  ──► ADS1262 DIN
  GP4  (pin 6)  = Digital OUT ──► ADS1262 START
  GP5  (pin 7)  = Digital OUT ──► ADS1262 RESET
  GP6  (pin 9)  = Digital IN  ◄── ADS1262 DRDY (interrupt)
  GP10 (pin 14) = Digital OUT ──► MOSFET Gate (via 100Ω)
  GP14 (pin 19) = Digital OUT ──► LED Red (via 150Ω)
  GP15 (pin 20) = Digital OUT ──► LED Green (via 150Ω)
  GP16 (pin 22) = Digital OUT ──► LED Blue (via 47Ω)
  GP17 (pin 22) = PWM OUT    ──► Passive Buzzer
  GP26 (pin 31) = ADC0 IN    ◄── Continuity sense node

  Unused GPIOs (GP7–GP9, GP11–GP13, GP18–GP25, GP27–GP28): leave unconnected or reserve for future expansion
```

---

## 10. Grounding Strategy

Getting grounds wrong is the most common cause of ADC noise and measurement errors. Follow this exactly.

### 10.1 Star Ground Topology

```
                    ★ STAR GROUND POINT ★
                    (single copper pad or
                     terminal block point)
                           │
          ┌────────────────┼────────────────┐
          │                │                │
        AGND            DGND           GND_IGN
      (ADS1262)         (Pico,         (MOSFET
      (Load cell E-)    LEDs,          source,
                        buzzer)        igniter -)
                                            │
                                    joins here ONLY
```

**Rules:**
- AGND and DGND on the ADS1262 must both connect to the star point — use separate traces/wires even if they look redundant
- Load cell E- (Black) connects to AGND pad on ADS1262, which connects to star point
- MOSFET source connects to GND_IGN which connects to star point via a single dedicated wire
- Do NOT daisy-chain grounds (A→B→C) — always run back to star point
- The star point should be a solid copper pad or thick terminal block, not a thin wire

### 10.2 Separating Analog and Digital Traces

If building on protoboard/veroboard:
- Keep ADS1262 + load cell wiring on one side of the board
- Keep Pico + BT + MOSFET on the other side
- Cross-connect only at the star ground point and the SPI lines
- Never run MOSFET gate wire or igniter wiring near the ADS1262

---

## 11. Pre-Power Safety Checklist

Complete this checklist in order every time before powering up with an igniter connected.

### 11.1 Hardware Checks (meter required)

- [ ] **MOSFET gate pull-down verified:** Measure resistance between GP10 and GND — should read ~10kΩ (the pull-down). Disconnect Pico first.
- [ ] **Gate resistor verified:** Measure resistance between Pico GP10 pad and MOSFET gate — should read ~100Ω.
- [ ] **Flyback diode orientation:** Diode stripe (cathode) faces IGNITER TERMINAL A (+V side). Verify with diode test mode on meter.
- [ ] **Igniter supply isolated from logic:** Measure resistance between IGNITER SUPPLY +V and Pico 3V3 — should read infinite (no path).
- [ ] **Star ground continuity:** Measure resistance between AGND (ADS1262) and Pico GND pin — should read <1Ω.
- [ ] **Load cell wires not shorted:** Measure resistance S+ to S− — should read ~350Ω. Measure E+ to E− — should read ~350Ω.
- [ ] **ADS1262 AVDD voltage:** Power Pico via USB, measure ADS1262 AVDD pin — should read 4.9–5.1V.
- [ ] **ADS1262 DVDD voltage:** Measure ADS1262 DVDD pin — should read 3.2–3.4V.

### 11.2 Firmware Checks (before any igniter connection)

- [ ] Flash firmware to Pico
- [ ] Open desktop app, connect via BT
- [ ] Verify continuity panel shows `OPEN` (no igniter connected — correct)
- [ ] Verify ARM button is disabled
- [ ] Connect a **resistive dummy load** (5Ω, 10W resistor) in place of igniter
- [ ] Verify continuity shows `GOOD`
- [ ] Arm the system (ARM button)
- [ ] Fire (FIRE button, hold 1 second)
- [ ] Verify MOSFET fires for configured pulse_ms duration (measure gate voltage with meter or oscilloscope)
- [ ] Verify system returns to IDLE after cooldown
- [ ] Disconnect dummy load — verify continuity shows `OPEN`

### 11.3 First Live Test (with real igniter, no propellant)

- [ ] Mount test stand in safe location (outdoors, clear area)
- [ ] Connect igniter to terminals
- [ ] Verify continuity = GOOD from desktop
- [ ] Go to safe distance (≥5m behind cover)
- [ ] Arm from safe distance
- [ ] Fire
- [ ] Wait for COOLDOWN to complete before approaching

---

## 12. Calibration Weight Guide

For two-point span calibration you need a known weight. Options:

| Option | Mass | Force (N) | Notes |
|---|---|---|---|
| Standard 10kg gym plate | 10.00 kg | 98.07 N | Check actual mass with bathroom scale |
| 20kg weight bag (sand/water) | 20.00 kg | 196.13 N | Cheap, adjustable |
| 2× 5kg calibration weights | 10.00 kg | 98.07 N | Most accurate if traceable |
| Known test load (any) | user-defined | user × 9.807 | Enter actual mass in GUI |

**Calibration best practices:**
- Always allow the load cell to warm up for 5 minutes before calibrating
- Apply and remove the weight 3× before taking the calibration reading (removes mechanical hysteresis)
- Calibrate at the same temperature as your intended test environment (±10°C is fine)
- The calibration GUI averages 400 samples at 400 SPS — this takes ~1 second. Hold the weight steady.

---

## 13. Known Failure Modes

| Symptom | Likely Cause | Fix |
|---|---|---|
| ADC reads noisy / oscillating at rest | Ground loop or AGND/DGND not at star point | Re-check grounding topology |
| ADC reads near zero even with load | Load cell E+ not getting 5V excitation | Check AVDD voltage at ADS1262 pin |
| Continuity always shows OPEN | R1/R2 sense circuit wrong or missing | Re-check continuity circuit wiring |
| Continuity always shows GOOD with nothing connected | R2 pull-up missing or wrong pin | Check R2 connection to 3.3V |
| MOSFET fires on Pico boot | Gate pull-down missing | Add 10kΩ from MOSFET gate to GND_IGN |
| BT won't connect | Pico not paired, or BT SPP not initialised | Check firmware BT init; pair device in Windows BT settings first |
| ADS1262 not responding on SPI | AVDD = 3.3V instead of 5V (chip not starting) | Check AVDD voltage |
| Thrust curve looks clipped | PGA gain too high (signal out of range on overload) | Reduce gain from ×32 to ×16 in firmware |
| Thrust curve has 50/60Hz hum | SINC4 filter not rejecting mains | Verify MODE1 register SINC4 setting |
| Igniter fires but desktop shows nothing | Data buffer not cleared before test | Click TARE / reset before each test |

---

*Hardware Rev 1.0 — Designed for ORBIT Motor Test Stand*
*Verify all voltages and resistances before connecting an igniter for the first time.*