# Getting started

From nothing to a bench-tested stand. Each step links to the detail.

> **Safety first.** This stand fires igniters. Read [`SAFETY_GUIDE.md`](../SAFETY_GUIDE.md)
> before wiring, powering or firing, and follow your local laws and your club's rules for
> motor testing.

## 1. Try it without hardware

The repository includes a simulated stand that behaves like the real one, protocol and
all. It takes five minutes and Python 3.11 or newer (the app is developed on Windows;
other platforms should work but are untested):

```
git clone https://github.com/AarnavKashvape2021/rocket-motor-test-stand.git
cd rocket-motor-test-stand
git checkout feat/wireless-link
pip install -r desktop_app/requirements.txt
python tools/stand_sim.py --fast
```

In a second terminal:

```
cd desktop_app
python main.py
```

In the app, open **Settings**: set the stand address to `127.0.0.1:8765`, enter the control
passphrase `arrow simulator passphrase` and save it, then **Connect**. The stand runs its
start-up checks, and you can arm, fire (hold the button for 1.5 s), watch the countdown
and the quiet window, and get a simulated burn in Results. `--fail-init ADC_ID`,
`--no-continuity` and `--key-off` show what the failures look like.

The app's Settings page can also start a simulated stand itself, using your own key.

## 2. Get the hardware

- **The PCB.** Order it from the KiCad files and build it from the BOM:
  [`hardware/test_stand_esp32/`](../hardware/test_stand_esp32). Read its
  [known issues](../hardware/test_stand_esp32/README.md#known-issues-in-rev-a) first.
- **An ESP32 DevKit V1** (30-pin, ESP32-WROOM-32), which plugs into the board.
- **The enclosure**, printed from [`hardware/enclosure/`](../hardware/enclosure).
- **A load cell, a frame, a 3S LiPo, an arm key, a microSD module and card:** see
  [`hardware/README.md`](../hardware/README.md#the-whole-stand).
- **For bench testing:** two dummy loads in place of the igniters (12 V automotive bulbs
  work well and show when they are lit), the 2.2 kΩ test plug from the safety guide, a
  multimeter, a known mass, and an oscilloscope or a spare Raspberry Pi Pico as a gate
  timer. The full list is in [`BENCH_PROCEDURE.md`](../BENCH_PROCEDURE.md#equipment).

## 3. Build and flash the firmware

You need [`arduino-cli`](https://arduino.github.io/arduino-cli/) (or the Arduino IDE) with
the **esp32 core 3.x** by Espressif. The firmware uses no other libraries.

```
arduino-cli core install esp32:esp32
```

**Make the stand's secrets** (once per stand). This asks for a WiFi password (8 to 63
characters) and a control passphrase (at least 12), and writes `esp32_firmware/secrets.h`,
which git ignores. Only a key derived from the passphrase is stored, and it prints a
fingerprint to compare with the app's:

```
python tools/make_secrets.py
```

Without it the firmware builds with `secrets.example.h` and boots into FAULT, so it can
never be armed with a published key.

**Build and upload** (on the `feat/wireless-link` branch, which matches PCB rev A):

```
arduino-cli compile --fqbn esp32:esp32:esp32doit-devkit-v1 esp32_firmware
arduino-cli upload  --fqbn esp32:esp32:esp32doit-devkit-v1 -p COM5 esp32_firmware
```

Use your own port (`/dev/ttyUSB0` on Linux). Keep the arm key out and the igniters
disconnected whenever you flash.

> Never flash the `main` branch onto the PCB: its pin map puts the SD card on the igniter
> gates.

## 4. Install the desktop app

```
pip install -r desktop_app/requirements.txt
cd desktop_app
python main.py
```

On Windows, `python install_shortcut.py` (from `desktop_app/`) puts an **ARROW Test Stand**
shortcut on the desktop that starts the app without a console. If it ever opens nothing,
the reason is in `Documents/ARROW/app.log`.

In **Settings**, enter the same control passphrase you gave `make_secrets.py` and press
**Save key**. The fingerprint shown must match the one `make_secrets.py` printed; if it
does not, the stand will refuse your ARM and FIRE. The passphrase itself is never saved.

The app's pages are described in [`desktop_app/README.md`](../desktop_app/README.md).

## 5. First power-up

With the arm key **out** and **no igniters connected**:

1. Connect the battery (J1), then USB if you want the serial log
   (`arduino-cli monitor -p COM5 -c baudrate=115200`). The LEDs and buzzer run a
   self-test, then the blue LED blinks every 2 s: **waiting for the app**.
2. Join the laptop to the **ARROW-Stand** WiFi network with the password you chose. Windows
   may say "No internet"; that is expected.
3. In the app, set the stand address to `192.168.4.1` and **Connect**. Taking control starts
   the start-up checks; each one ticks off in the app.
4. All pass: the green LED on, and the Stand page shows thrust and every
   subsystem once a second. A failure shows the step and the reason; the usual one is the
   battery not being connected (the ADC is powered from it, not from USB). Fix it and press
   **Retry start-up checks**, or **Reboot the stand** if retry is greyed out.

| LEDs | Meaning |
|---|---|
| Blue blink every 2 s | Waiting for the app |
| Blue 4 Hz | Start-up checks running |
| Green solid, blue 1 Hz | IDLE, safe |
| Red 1 Hz | Armed |
| Red 2 Hz | Counting down |
| Red solid and buzzer | Last 5 s |
| All off | Firing (the radio is quiet too) |
| Blue solid | After the burn |
| Red 4 Hz | FAULT: the app shows why |

Push on the load cell in the thrust direction: the force must go **up**. If it goes down,
flip `LOADCELL_INVERTED` in `config.h` and reflash.

## 6. Calibrate the load cell

Until calibrated, force uses the theoretical scale from the cell's rated sensitivity, which
can be a few percent off. In the app's **Calibration** page:

1. With the cell unloaded, record the zero.
2. Put a weighed mass on the cell the way the motor will load it, wait for **Steady**, type
   its mass in grams and **Record point**.
3. Repeat with at least three masses, loading up and then back down. Weigh them on a
   kitchen scale rather than trusting their labels.
4. Check the fit (the error column should be a few grams at most) and **Save to the
   stand**. The stand keeps it across power cycles.

The stand's own cell fitted to 1.9 g rms over three masses, 0.61 % below theoretical. To
bake a calibration into the firmware instead, or to calibrate with the `lc_test` sketch,
see the [firmware README](../esp32_firmware/README.md#calibrating-the-load-cell).

## 7. Bench checks

Before the stand goes near a motor, run the full bench procedure with dummy loads in place
of the igniters: [`BENCH_PROCEDURE.md`](../BENCH_PROCEDURE.md). It checks:

- **B1 to B3:** boot, the start-up checks, and load-cell noise with the radio on, off and
  busy.
- **B4:** the pulse length, on a scope or the gate timer.
- **B5 to B7:** the quiet window at operating distance, the capture arriving by itself and
  matching the card, and a download surviving a WiFi drop.
- **B8 to B11:** link loss while armed and counting down, key OFF and ABORT in every live
  state, start-up with the battery off, and forged FIREs.
- **B12 and B13:** the example secrets refused, and a client that stops reading.
- **P1 to P5:** the PCB's key and bus sensing, continuity on each channel, the load cell's
  sign and scale against a known mass, and SD throughput.

`tools/bench.py` makes the measurements the app cannot. Record the results in the sheet at
the end of the procedure.

## 8. Static fire

Follow the operational checklist in [`SAFETY_GUIDE.md`](../SAFETY_GUIDE.md) step by step:
meter the igniter at the terminals, do the test-plug check, insert the key last and
retreat, ARM and HOLD TO FIRE from the app, and wait out the hang-fire time if nothing
happens.

After the burn the capture arrives in Results by itself: motor class, impulse, peak,
average, burn time, the thrust curve, and `.eng`/`.csv` exports. What the numbers mean is
in [`data-format.md`](data-format.md#how-the-app-analyses-a-burn). To share a test, add it
under [`data/`](../data).

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| Start-up check fails at ADC ID | Main battery not connected: USB does not power the ADC |
| Stand does not boot at all, no LEDs | GPIO12 pulled high at reset (check R60), or a bad DevKit |
| FAULT right after boot, `SELFTEST_FAIL` | Built with `secrets.example.h`: run `tools/make_secrets.py` and rebuild |
| Connects but cannot take control (`BAD_AUTH`) | The app's key differs from the stand's: compare the fingerprints and re-enter the passphrase |
| ARM greyed out | The app says which guard fails: key, bus voltage, continuity, SD card, a download running |
| Thrust reads negative | Flip `LOADCELL_INVERTED` in `config.h` |
| `ring` climbing or `drop` above 0 in the heartbeat | Slow SD card: try another card |
| `big=` in the heartbeat below about 8 KB | Heap fragmentation: report it, with the boot log |
| Desktop shortcut opens nothing | Read `Documents/ARROW/app.log` |

The 5-second serial heartbeat is explained line by line in the
[firmware README](../esp32_firmware/README.md#reading-the-heartbeat).
