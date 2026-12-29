# Ember for FNIRSI HS-01

**[Українською](README.uk.md)**

Open-source firmware for the FNIRSI HS-01 soldering iron with a new interface in Ukrainian and English, built on [Ralim/IronOS](https://github.com/Ralim/IronOS). Current version: **0.3 RC** (release candidate).

> ## Read before installing
> - It behaves very well on the author's own iron, but that does not guarantee the same on yours.
> - The author may or may not maintain it. No support is promised.
> - **The author accepts no responsibility for installing or using it.** It comes without any warranty. Any damage to the iron, charger, workpiece, property or health is at your own risk.
> - A soldering iron is a heater. Do not leave it powered unattended.

![Main screens](docs/ember/main_en.png)

![Menus and tools](docs/ember/menu_en.png)

![Fault screens](docs/ember/faults_en.png)

*The screens are rendered from the interface code; their values are examples.*

## Installing

Download `HS01_V03.s19` from [Releases](../../releases). Both methods require the stock FNIRSI HS-01 bootloader. Keep a separate copy of the original FNIRSI V0.3 firmware for recovery.

### Linux (experimental)

From the repository root, install [pySerial](https://pyserial.readthedocs.io/en/latest/pyserial.html#installation) for Python 3 (e.g. `python3 -m pip install pyserial` in a virtual environment). Connect only one HS-01. Hold the **left button nearest the tip** while connecting a USB data cable. Check that the display says `Bootloader` and your user has read/write access to the serial port (usually `/dev/ttyACM0`).

```sh
python3 tools/ember/flash_hs01.py --check
python3 tools/ember/flash_hs01.py --flash HS01_V03.s19
```

`--check` only queries the bootloader. `--flash` **replaces the firmware**. Keep the iron on a heatproof stand and USB connected until the transfer finishes, then check the display. Acknowledgements are not a flash readback. If interrupted, re-enter `Bootloader` before retrying.

The tool recognizes Ember 0.3 RC and stock FNIRSI V0.3 by SHA-256, not filename. To restore stock, pass the original FNIRSI file instead. For a trusted local build from `pack_fnirsi.py`, also pass `--sha256` with the expected digest of the packed `.s19` file. Do not use a raw `.bin` or another model's firmware.

### Windows

Use FNIRSI's HS-01 Firmware Update Tool.

1. Get the stock HS-01 firmware and the update tool from FNIRSI first, so you can go back.
2. Disconnect the iron. Hold the **left** button and connect USB to the computer. The screen shows `Bootloader`.
3. In the update tool, choose `HS01_V03.s19` and start the update.
4. Wait until it finishes, then reconnect the iron.

The tool refuses a path with more than one dot, so keep the file in a folder without dots in its name. Going back is done the same way with the stock file. HS-01 only, **not** HS-02 or HS-02A.

## Buttons

A "hold" is about half a second.

| Where | Left / right | Both | Hold left | Hold right |
|---|---|---|---|---|
| Ready | target down / up | next preset | menu | start heating |
| Soldering | target down / up | next preset | stop heating | boost while held |
| Menu | previous / next item | home screen | back | open |
| Editing a value | change | | cancel | save |

Sleep ends on movement or any button. Left-hand mode flips the screen and the buttons.

## Features

- Temperature, power bar, state, target, voltage and three presets on one screen
- One menu item per screen in large letters
- Boost with a time limit
- Power Delivery 9 / 12 / 15 / 20 V, power limit up to 65 W
- Weak charger mode: less power when the voltage sags under load
- Auto heat on power-up (off by default)
- Sleep and auto-off using the motion switch
- 4 tip profiles with three-point calibration each
- Graph view, soldering time and Wh statistics, service screen
- °C / °F, brightness, left or right hand, factory reset

## Settings

| Menu | Item | Range | Default |
|---|---|---|---|
| Soldering | Presets 1 / 2 / 3 | 100–420 °C | 300 / 330 / 360 |
| | Boost | 250–420 °C | 420 |
| | Boost limit | 10–120 s | 60 |
| | Step | 1–50° | 5 |
| | Tip | 1–4 | 1 |
| | Calibration | | |
| | Auto heat | on, off | off |
| Power | PD voltage | 9, 12, 15, 20 V | 20 V |
| | Power limit | 10–65 W | 65 W |
| | Weak charger | on, off | on |
| Sleep | Sleep after | off, 1–60 min | 5 |
| | Turn off (counted in sleep) | off, 1–60 min | 10 |
| | Sleep temperature | 100–200 °C | 150 |
| System | Language, Hand, Units, Brightness, Screen, Statistics, Service, Reset, About | | |

## Protections

| Trigger | What happens |
|---|---|
| No tip | heating stops |
| Reading above 470 °C for about 1.2 s | heater off until power is removed |
| Still cold after 8 s of heating, or thermal runaway | heater off |
| Tip climbs by itself with heating off | alarm asking to unplug, 9 V requested. The firmware cannot break the circuit |
| Input below 7.5 V while heating, or above 23 V | heater off |
| Interface stopped updating for 2 s | heater off |

Pulling the tip out, the boost time limit and low input voltage were verified on a real iron. The other protections were checked in simulation only. Do not provoke them on purpose. The HS-01 has no current or handle sensor and no buzzer.

## Temperature calibration

You need a tip thermometer. Open Soldering → Calibration with the right tip profile selected. At each of 150, 250 and 350 °C wait until the reading settles, use left / right until the value on the right matches your thermometer, then hold right. Hold left to cancel.

## Build

```
cd source
make model=HS01 firmware-EN LDSCRIPT=./Core/BSP/HS01/Vendor/Startup/ch571_fnirsi.ld
python3 ../tools/ember/pack_fnirsi.py <FNIRSI HS01_V0.3.s19> Hexfile/HS01_EN.bin HS01_V03.s19
```

The linker script places the firmware at 0x4000, after FNIRSI's bootloader. FNIRSI's own file is needed for its 32-byte header. Interface checks on a computer: `tools/ember/run.sh`.

## Credits and license

Based on [Ralim/IronOS](https://github.com/Ralim/IronOS). GPLv3 unless noted elsewhere, see [LICENSE](LICENSE). Not affiliated with FNIRSI.
