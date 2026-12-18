# ARROW desktop app

The operator's console for the stand: connect over WiFi, watch every subsystem, arm and
fire from a safe distance, and get the thrust curve the moment the burn ends.

![Stand page](../docs/images/app/1_stand_idle.png)

## Install and run

```
pip install -r requirements.txt      # PyQt6, pyqtgraph, numpy, scipy, pyserial
python main.py
```

Python 3.11 or newer. On Windows, `python install_shortcut.py` adds a desktop shortcut that
starts the app without a console; run it with the Python that has the packages, and again
if you move the repository. Errors and crash reports go to `Documents/ARROW/app.log`.

**No stand yet?** Settings > **Start a simulated stand on this laptop**, or run
`python ../tools/stand_sim.py` (see [getting started](../docs/getting-started.md#1-try-it-without-hardware)).

## Pages

| Page | What it does |
|---|---|
| **Stand** | Thrust once a second (mean, with a min-to-max band), the stand's state and whether it is ready to arm, and a card per subsystem: load-cell ADC, SD card, arm key and pyro bus, igniters, wireless link, stand system. **Tare now** zeroes the cell |
| **Arm & Fire** | Live checks for every ARM guard, **ARM**, then **HOLD TO FIRE** (1.5 s). Shows the countdown, a big **ABORT**, and what happens at T-5, T-0 and after |
| **Results** | The latest capture, received and CRC-checked automatically: class, impulse, peak, average, burn time, rise time, the thrust curve, and the noise with the radio on and off. Exports `.eng`, `.csv` and `.png`. **Download firing data** fetches it again; **Open a saved test** reloads any earlier one |
| **Calibration** | The current scale against theoretical, and a known-mass calibration that fits and saves a new scale to the stand |
| **Settings** | Stand address, control key, test folder, automatic download, abort keys, countdown sounds, weak-link warning, hold-to-fire time, force units, and **Retry start-up checks** / **Reboot the stand** |

| | |
|---|---|
| ![Arm & Fire, counting down](../docs/images/app/4_countdown.png) | ![Results](../docs/images/app/6_results.png) |

The screenshots are of the simulated stand with a shortened countdown and capture.

## Keyboard and safety

- **Esc** or **Space** aborts from any page while the stand is armed or counting down
  (always on while live), and cuts the pulse during firing.
- The background tint follows the stand: grey when idle, amber when armed, red when firing
  or faulted.
- During the quiet window the stand sends nothing, and the app says so instead of
  reporting a lost link.
- The app only asks. The stand checks every guard itself, aborts by itself if the app goes
  silent for 1.5 s while armed or counting down, and ignores any ARM or FIRE not signed
  with its key. The **arm key**
  is the abort that works whatever the laptop does.

Read [`SAFETY_GUIDE.md`](../SAFETY_GUIDE.md) before the first live fire.

## Code layout

The structure and the reasons for it are in
[`docs/architecture.md`](../docs/architecture.md#desktop-app). In short: `core/` holds the
link, the protocol, the analysis and everything the screens show, with no widgets, so it
is unit-tested; `ui/` renders it; `sim/` is the simulated stand. Tests are in `../tests`.
