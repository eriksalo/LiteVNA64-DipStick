# DipStick for the LiteVNA 64: Erik's Guided Edition

**Turn a Zeenko LiteVNA 64 into an easy handheld antenna analyzer.** Pick a
band, read the SWR, and see whether to lengthen or shorten the antenna.

**[User's guide (PDF)](doc/DipStick-LiteVNA64-Users-Guide.pdf)** |
[Download V0.1](../../releases) |
[Technical notes](LITEVNA64/README.md) |
[Report a problem](../../issues)

| Main menu | Antenna Check | Antenna Guide (V0.2) | Tune Mode |
|:---:|:---:|:---:|:---:|
| ![The main menu, Antenna Guide first](doc/dt-lv/main-menu.png) | ![Antenna Check on 20m: SWR 1.22, on target](doc/dt-lv/antenna-check.png) | ![The guide's answer: tuned for 915 MHz](doc/dt-lv/guide-verdict.png) | ![Tune Mode at 14.200 MHz](doc/dt-lv/tune.png) |

*All screens on this page are drawn by the firmware's own code in a PC
simulator. The measurements in them are made up.*

## Read this first

> **On HW version 64-0.3.1, stock firmware v1.4.10 may not start, with or
> without DipStick.** Two 64-0.3.1 units stay blank with Zeenko's
> `liteVNA64-260713.bin`, one of them before any other firmware had been on it.
> That file runs the processor at 264 MHz, above the chip's 240 MHz limit. With
> the clock set to 240 MHz (a one-byte test change) it started on both. So
> before you install, find out which stock file your unit runs and keep that
> one. Going back to stock v1.4.10 worked on a 64-0.3 unit. DipStick is not
> the cause, and the bootloader is never written.

- **It is experimental.** V0.1 has run on three real units, V0.2-m1 on one. No
  reading has been compared with an independent instrument.
- **LiteVNA 64 only.** Owners report V0.1 working on HW versions 64-0.3, 64-0.3.1
  and 64-0.3.2. **64-0.3.3 is common and has no report yet.** Not the LiteVNA 62
  or 67, and not any NanoVNA.
- **The installer does not check the model.** NanoVNA V2 types show the same USB
  id, so unplug every other analyzer before you send a file.
- **It can overwrite the saved calibrations of AetherVNA and MafiaVNA64,** which
  use the same storage. Expect to calibrate again if you go back to one of them.
- **Never connect PORT 1 to a radio, a router or anything powered.** It destroys
  the input, and the unit cannot warn you.
- **Unofficial.** "Erik's Guided Edition" is the name of this fork, by Erik Salo.
  DipStick itself is by HamRadioDude (Dude Tested). This is not an official
  DipStick release, and it is not affiliated with Zeenko.

## What's new in this fork

[DipStick](https://github.com/HamRadioDude/NanoVNA-DipStick) runs on NanoVNA
models. This fork adds the LiteVNA 64, and things to go with it:

| | New here | Since |
|:---:|---|---|
| 1 | **Runs on the Zeenko LiteVNA 64**, full screen and upright, by touch or jog | V0.1 |
| 2 | **Installer for Windows, Linux and macOS** that checks the unit and the file, and can rehearse | V0.1 |
| 3 | **Antenna Guide**: finds out what an unknown antenna is for, 100 MHz to 6 GHz | V0.2 |
| 4 | **LET GO**: a hold acts when you release the jog, so nothing starts by accident | V0.2 |
| 5 | **2.4 GHz band** for WiFi and Bluetooth antennas | V0.2 |
| 6 | **Build id** on the About screen, to tell which file a unit runs | V0.2 |
| 7 | **User's guide** for this unit ([PDF](doc/DipStick-LiteVNA64-Users-Guide.pdf)) | V0.2 |

V0.2 is in development on the
[`antenna-guide`](../../tree/antenna-guide) branch; you build it yourself.

### Antenna Guide: what is this antenna?

For the stick in the drawer with no label. It asks what you have, measures, and
answers in plain words.

| 1. Check the plug | 2. Measure | 3. Look closer | 4. Get the answer |
|:---:|:---:|:---:|:---:|
| ![Which connector: pin or hole, nut or thread](doc/dt-lv/guide-connector.png) | ![The graph, with the dip numbered](doc/dt-lv/guide-graph.png) | ![One dip, enlarged](doc/dt-lv/guide-closeup.png) | ![Tuned for 915 MHz, very likely](doc/dt-lv/guide-verdict.png) |

- It knows the look-alike plug (RP-SMA) that screws on but **does not connect**.
- It makes its own calibration, once, and keeps it apart from yours.
- It numbers the dips and picks the **lowest clear one**, since the deepest is
  often a side effect far above the real band.
- When it cannot tell, it says why: no contact, a short, only a cable.
- *Tune an antenna*, the second half of the guide, is not built yet.

### Harder to get wrong

| Wrong part caught | LET GO before it acts | Compare before and after | Red theme for night |
|:---:|:---:|:---:|:---:|
| ![That reads like a LOAD](doc/dt-lv/cal-wrong-part.png) | ![The LET GO bar](doc/dt-lv/let-go.png) | ![A saved curve under the live one](doc/dt-lv/antenna-check-compare.png) | ![The red theme](doc/dt-lv/theme-night.png) |

The wrong-part check, comparing and the themes come from DipStick; LET GO is
new here.

### Tested so far

**V0.1, on three units.** The second and third were tested by their owners, with
V0.1 as [sent to the DipStick project](https://github.com/HamRadioDude/NanoVNA-DipStick/pull/150):

| HW version | Result |
|---|---|
| 64-0.3.1 | Menus, touch, jog, calibration and Antenna Check work |
| 64-0.3 | The same works, and settings survive a restart. A 50 ohm load reads SWR 1.00 at 915 MHz |
| 64-0.3.2 | Screen, touch, menus and LoRa / 33cm calibration work; the jog was not tested. SWR from 889 to 941 MHz within 0.03 of MafiaVNA64 on the same antenna. Both use AetherVNA's hardware code, so this is not an independent check |
| 64-0.3.3 | **No report yet.** [Tell us](../../issues) if you try it |

**V0.2-m1, on the 64-0.3.1 unit only:**

| | Result |
|---|---|
| Antenna Guide | Installs, makes the guide's calibration, and measures from 100 MHz to 6 GHz |
| A second antenna | One clean dip at 2558 MHz, as a 2.4 GHz WiFi antenna would show |
| A stick labelled 915 MHz | Dip at 809 MHz, SWR 3.0. **Not explained yet:** the antenna or the reading |

The first V0.2 build picked a dip at 3584 MHz on that last antenna. The rule was
changed because of it. The limits the guide decides by are still starting
guesses: if you try it, [tell us what it said](../../issues).

## Contents

[What's new](#whats-new-in-this-fork) |
[What it does](#what-it-does) |
[Which version](#which-version) |
[Install](#install) |
[First measurement](#first-measurement) |
[Controls](#controls) |
[Bands and calibration](#bands-and-calibration) |
[Limits and known problems](#limits-and-known-problems) |
[Troubleshooting](#troubleshooting) |
[Build](#build) |
[Repository](#repository) |
[Changes from DipStick](#changes-from-dipstick) |
[Licence](#licence-and-credits)

## What it does

| Screen | Use it to |
|---|---|
| **Antenna Guide** (V0.2) | Find out what an unknown antenna is tuned for, 100 MHz to 6 GHz |
| **Antenna Check** | See SWR at your frequency, best SWR, impedance, 2:1 bandwidth and a lengthen / shorten hint |
| **Multi-band Scan** | See the best SWR on every band of a group |
| **Tune Mode** | Watch one frequency live while you adjust a tuner or a whip |
| **SWR, Smith and R + jX charts** | See the whole band, with a marker |
| **Cable Check** | Measure a coax: length, loss, and the distance to a short |
| **Coax Test** | Measure an unmarked cable's impedance and velocity factor |
| **Saved Results** | Lay an earlier curve under a live one (the newest ten are kept) |
| **Calibrate** | Go through OPEN, SHORT and LOAD, with a check for wrong parts |

| Multi-band Scan | SWR chart | Smith chart | Cable Check |
|:---:|:---:|:---:|:---:|
| ![Best SWR on each HF band](doc/dt-lv/multi-band.png) | ![SWR chart at 2.4 GHz](doc/dt-lv/chart-swr.png) | ![Smith chart](doc/dt-lv/chart-smith.png) | ![Cable Check: 32.8 ft, open end](doc/dt-lv/cable-check.png) |

*Cable Check is drawn by the NanoVNA-H4 build, which shares that screen.*

There are five themes, among them red for night and one for colour blindness.
MODE targets and band edges follow ITU Region 1, 2 or 3.

## Which version

| | V0.1 | V0.2-m1 |
|---|---|---|
| Get it | [Releases page](../../releases) | Build it from the `antenna-guide` branch |
| Tested | On three real units, by their owners: [see above](#tested-so-far) | In the PC simulator, and briefly on one of those units |
| Antenna Guide | No | What is this antenna. *Tune an antenna* is not built yet |
| Holding the jog | Acts after half a second | Acts when you let go, after LET GO shows |
| 2.4 GHz band | No | Yes |
| About screen | Version | Version and build id |

The user's guide describes V0.2-m1 and says where V0.1 differs.

## Install

You need a USB **data** cable and a computer with Python 3. These are the steps
for V0.1. For a V0.2 file use the newer `lv_flash.py` from the
[`antenna-guide`](../../tree/antenna-guide/LITEVNA64) branch, as the
[user's guide](doc/DipStick-LiteVNA64-Users-Guide.pdf) (chapter 4) describes.

1. Download the **stock firmware** for your unit from
   [Zeenko's LiteVNA page](https://www.zeenko.tech/litevna) and keep it. (On a
   64-0.3.1, v1.4.10 may not be the file your unit runs: see above.)
2. Download `LiteVNA64_DipStick-V0.1.bin`, `lv_flash.py` and `SHA256SUMS.txt`
   from the [Releases page](../../releases), and compare the checksum.
3. `python -m pip install pyserial`
4. **Unplug every other analyzer.** NanoVNA V2 types show the same USB id.
5. Switch the unit off. **Push the jog straight in**, not to a side, and switch
   on. The screen stays blank: the bootloader is waiting. Let go when the
   computer shows a new serial port.
6. Send the file, with your own port name. The second line is a rehearsal that
   sends nothing:

   ```
   python lv_flash.py info  --port COM12
   python lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin --dry-run
   python lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin
   ```
7. **Keep your hands off the jog** until the menu shows.

The bootloader itself is never written.

> **If the unit shows up as `2e3c:df11` or "AT32 Bootloader DFU", send nothing.**
> The jog was to one side at switch-on, and that loader can erase Zeenko's
> bootloader. Switch off, unplug USB, and start again at step 5.

## First measurement

1. **Calibrate.** There is no calibration to begin with. Open **Calibrate**, pick
   the range that holds your band, and measure OPEN, SHORT and LOAD.
2. Press **ANTENNA CHECK**, then **BAND**, and pick your band.
3. Connect the antenna to **PORT 1** and wait about five seconds.
4. Read the big number, then the hint under it:

| SWR | Rating | | Hint | What to do |
|---|---|---|---|---|
| up to 1.5 | GOOD | | SHORTEN | The antenna is too long |
| up to 2.0 | OK | | LENGTHEN | The antenna is too short |
| above 2.0 | HIGH | | ON TARGET | The length is right |

Change a little at a time, and calibrate again when you change the cable or
adapter.

## Controls

DipStick cannot read the jog being pushed in on this unit, so it uses left and
right. Everything is on the touch screen too.

| Jog | Action |
|---|---|
| Click left or right | Move |
| Hold right until **LET GO** shows, then let go | Choose |
| Hold left until **LET GO** shows, then let go | Go back |

In V0.1 there is no LET GO bar: a hold acts by itself. Tap a title with a **?**
for that screen's help.

## Bands and calibration

| Calibration range | Covers | Bands |
|---|---|---|
| HF all bands | 1.5 to 31 MHz | 160m to 10m, CB |
| VHF / UHF | 45 to 475 MHz | 6m, 2m, 1.25m, 70cm, LoRa 433, Airband, MURS, Marine, GMRS/FRS |
| LoRa / 33cm | 800 to 1000 MHz | 33cm, LoRa 868, LoRa 915, ADS-B 978 |
| 1 to 3 GHz | 1 to 3 GHz | 23cm, ADS-B 1090, 2.4 GHz (V0.2) |
| This band only | The band you picked | That band |

Calibrations are kept when you switch off. The Antenna Guide makes and keeps one
of its own.

## Limits and known problems

- Stock v1.4.10 does not start on two HW 64-0.3.1 units (it overclocks the
  processor); see *Read this first*. Going back to it worked on a 64-0.3 unit.
- Frequencies stop at 3 GHz, except in the Antenna Guide (6 GHz).
- A 201-point sweep takes 4 to 5 seconds (worked out, not timed on a unit).
- The USB console works from Linux and macOS but does not open from Windows 11.
  Measuring and installing do not need it.
- PC programs such as NanoVNA-Saver are not supported.
- There is no SD card backup, no brightness setting and no built-in starter
  calibration.

## Troubleshooting

| What you see | What to do |
|---|---|
| Blank screen at switch-on | Switch off, unplug USB, switch on with your hands off the jog |
| Blank about ten seconds after plugging into a computer | The unit went to its bootloader. Switch off and on |
| NO CAL | Calibrate the range that holds this band |
| "That reads like a ..." while calibrating | The wrong part is on, or it is loose |
| No load | Check the cable and the connector. WiFi and LoRa antennas often have an RP-SMA plug, which screws on but does not connect |
| Not saved | The jog was held. Press REDO and leave it alone |
| Taps land off | Settings > Touch calibration, with a fingernail |
| Upside down | Settings > Screen |

Chapter 15 of the user's guide has more. When you
[report a problem](../../issues), say what Settings > About shows, the HW version
on the back label, the band, and what was on PORT 1. Please report LiteVNA 64
problems here, not to the DipStick project.

## Build

You need a POSIX shell with `awk`, and `arm-none-eabi-gcc`:

```
sh LITEVNA64/compile.sh
```

The firmware lands in `LITEVNA64/build/`. Set `CROSS` to the compiler's prefix if
it is not on the PATH.

| On the `antenna-guide` branch | |
|---|---|
| `GUIDE=0 sh LITEVNA64/compile.sh` | Build without the Antenna Guide |
| `tools/sim/check_lv.sh` | Run the port's own code in the PC simulator (Linux or WSL). Ends in PASS or FAIL |
| `python tools/check_lv_flash.py` | Check the flasher without a unit |
| `python tools/lv_manual.py` | Rebuild the user's guide (needs reportlab and the DejaVu fonts) |

## Repository

This is a fork of
[HamRadioDude/NanoVNA-DipStick](https://github.com/HamRadioDude/NanoVNA-DipStick),
made in answer to its
[issue #25](https://github.com/HamRadioDude/NanoVNA-DipStick/issues/25).

| Path | What it is |
|---|---|
| [`LITEVNA64/`](LITEVNA64/) | The port, with its [technical notes](LITEVNA64/README.md): install details, safeguards, what to test |
| `LITEVNA64/aether/` | [AetherVNA](https://github.com/aethersdr/AetherVNA)'s hardware layer, unchanged |
| `vna_modules/dt_*` | DipStick's screens and analyzer, shared with the other models |
| `tools/sim/` | The PC simulators |
| `doc/` | User's guides and pictures |
| [`README-DipStick.md`](README-DipStick.md) | DipStick's own README, for the NanoVNA models |

| Branch | What it is |
|---|---|
| `litevna64` | V0.1, the released port |
| `antenna-guide` | V0.2, in development |
| `litevna64-upstream` | The port without this front page, for a pull request to DipStick |

## Changes from DipStick

This is a modified version of DipStick. Modified by Erik Salo, starting
2026-12-12, from DipStick commit `0676c1e`. The git history has the date of
every change.

- Branch `litevna64`, 2026-12-12: added `LITEVNA64/`; changed
  `vna_modules/dt_ui.c`; new front page (DipStick's own is now
  `README-DipStick.md`).
- Branch `antenna-guide`, from 2026-12-14, on top of that: changed `dt_ui.c`,
  `dt_screens.c`, `dt_screens.h`, `dt_analyzer.c`, `dt_gfx.c` and `dt_gfx.h`;
  added the Antenna Guide (`dt_guide*`), all in `vna_modules/`; added and changed
  simulator and build checks in `tools/` and `.github/`; added the LiteVNA 64
  user's guide.

Newer V0.2 builds with the Antenna Guide show "Erik's Guided Edition" on the
power-on and About screens, so nobody takes them for the original. V0.1 and the
first V0.2 builds do not. The name adds no terms: if you pass on your own
version, give it your own name and keep the credits below.

AetherVNA's files in `LITEVNA64/aether/` are unchanged.

## Licence and credits

**GPL v3 or later**, with no warranty. The full licence is in [LICENSE](LICENSE).

- **DipStick** by [HamRadioDude](https://github.com/HamRadioDude) (Dude Tested)
  and its [contributors](README-DipStick.md#contributors)
- **[NanoVNA-D](https://github.com/DiSlord/NanoVNA-D)** by DiSlord, from the
  original [NanoVNA](https://github.com/ttrftech/NanoVNA) by edy555
- **[AetherVNA](https://github.com/aethersdr/AetherVNA)**, Copyright (C) 2026 the
  AetherSDR project
- **Screen fonts** have their own licences (SIL Open Font License 1.1, and the
  DejaVu / Bitstream Vera licence for the Ohm sign): see
  [vna_modules/FONTS-LICENSE.md](vna_modules/FONTS-LICENSE.md)
