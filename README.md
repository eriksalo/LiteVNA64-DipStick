# LiteVNA 64 port of DipStick

**DipStick firmware for the Zeenko LiteVNA 64**: turn the LiteVNA into an easy
handheld antenna analyzer. Pick a band, read the SWR, and let the calibration
wizard walk you through OPEN, SHORT and LOAD.

This repository is a fork of
[HamRadioDude/NanoVNA-DipStick](https://github.com/HamRadioDude/NanoVNA-DipStick)
with one addition: the [`LITEVNA64/`](LITEVNA64/) directory, which makes
DipStick run on the LiteVNA 64. The hardware side stands on
[AetherVNA](https://github.com/aethersdr/AetherVNA), the AetherSDR project's
open firmware for the LiteVNA 64. The request it answers is
[DipStick issue #25](https://github.com/HamRadioDude/NanoVNA-DipStick/issues/25).

**Everything about the port is in [LITEVNA64/README.md](LITEVNA64/README.md)**:
what works, what is different from the NanoVNA-H4, how to install, what happened
when going back to the stock firmware was tried, and how to build.

## Status: experimental

- **Going back to the stock firmware failed on the one unit tried** (stock
  v1.4.10 written through the bootloader stays blank; cause not known). The
  bootloader is unharmed and DipStick can be written again. Flash this only
  if you can live without the stock firmware for now.
- **V0.1 runs on one real unit** (a LiteVNA 64 labelled HW version 64-0.3.1,
  reporting hardware revision 2 over USB, coming from stock firmware v1.4.10). Screens, touch, jog, calibration and
  Antenna Check work there. Readings have not been compared against another
  instrument.
- **LiteVNA 64 only.** Not the LiteVNA 62 or 67, and not any NanoVNA. The pin
  map comes from AetherVNA, which was measured on a hardware revision 2 board
  and not checked against any other.
- **Known problem:** the USB console does not open from Windows. Measuring,
  the touch screen and the jog do not need it.
- This is not an official DipStick release. Report LiteVNA 64 problems
  [here](../../issues), not to the DipStick project.

## What you get

DipStick's own screens, drawn one to one on the LiteVNA's 480 x 320 panel,
held upright:

- **Antenna Check**: big SWR at your target frequency, best SWR and where it
  is, impedance, 2:1 bandwidth, and a lengthen / shorten hint
- **Calibration wizard** by range: HF, VHF/UHF, LoRa/33cm, 1 to 3 GHz, or one band
- **Multi-band scan**, **Tune Mode**, **SWR / Smith / R+jX charts**
- **Cable Check** and **Coax Test**
- Band presets from 160m to 23cm, LoRa, Airband, Marine, GMRS/FRS, CB, ADS-B

What these do is described in DipStick's own README, kept here as
[README-DipStick.md](README-DipStick.md), and in its
[user manual](doc/DipStick-User-Manual.pdf) (written for the NanoVNA-H4).

Different on the LiteVNA 64: the jog has two directions only (click to move,
hold right to select, hold left to go back), frequencies stop at 3 GHz, and
there is no SD card backup, brightness setting or starter calibration yet.

## Install in short

1. Download the stock firmware for your unit first, from the "Latest firmware
   and software" link on [Zeenko's LiteVNA page](https://www.zeenko.tech/litevna),
   and keep it. Having the file did not get the test unit back to stock (see
   Status).
2. Download `LiteVNA64_DipStick-V0.1.bin` and `lv_flash.py` from the
   [Releases page](../../releases) (or build it: `sh LITEVNA64/compile.sh`,
   needs `arm-none-eabi-gcc`).
3. Switch the LiteVNA on with the jog pressed in: the screen stays blank and
   Zeenko's bootloader is waiting.
4. Send the file (Python 3 with `pyserial`; use your own port name):
   `python lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin`
   (add `--dry-run` first to check without writing).

Zeenko's bootloader is never written. Read [LITEVNA64/README.md](LITEVNA64/README.md) before you flash:
it has the cautions, in particular about keeping your hands off the jog while
the unit restarts.

## Branches

- `litevna64` (this one): the port, with this front page.
- `litevna64-upstream`: the same port without this front page, kept clean for
  a pull request to DipStick.

## Licence and credits

GPL v3 or later. DipStick is by
[HamRadioDude](https://github.com/HamRadioDude), built on
[NanoVNA-D](https://github.com/DiSlord/NanoVNA-D) by DiSlord, from the original
[NanoVNA](https://github.com/ttrftech/NanoVNA) by edy555. The LiteVNA 64
hardware layer is [AetherVNA](https://github.com/aethersdr/AetherVNA),
Copyright (C) 2026 the AetherSDR project. Not affiliated with Zeenko.
