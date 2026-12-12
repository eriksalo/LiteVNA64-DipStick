# DipStick for the LiteVNA 64 (experimental, untested on hardware)

DipStick as its own firmware for Zeenko's **LiteVNA 64** (4" touch screen,
50 kHz to 6.3 GHz). The screens and the analyzer are the same source files the
NanoVNA-H4 build uses (`vna_modules/dt_*.c`). The panel is 480 x 320, the H4's
own size, so they are drawn one to one in the H4's fonts.

The LiteVNA ships with closed firmware. This port stands on
[AetherVNA](https://github.com/aethersdr/AetherVNA), the AetherSDR project's
clean-room open firmware for the LiteVNA 64: its start-up code, USB, signal
sources, sampling and screen driver are used here unchanged (`aether/`), and
DipStick takes the place of AetherVNA's own screens. See
[issue #25](https://github.com/HamRadioDude/NanoVNA-DipStick/issues/25).

**Status: V0.1 builds, and has never run on a real unit.** It was written by
reading both projects' source. Nobody has yet flashed it. Treat the first
flash as a test, by someone ready to put the stock firmware back, and please
report what you see.

**Check your hardware first.** AetherVNA mapped the board on one unit:
hardware revision 2 (AT32F403A processor, MS5351M and two MAX2871 signal
sources, 24 MHz reference, 480 x 320 screen). Its notes say the wiring was
not checked against any other revision or any other LiteVNA model (62, 67).
This port drives exactly the same pins, so the same limit applies.

## What works differently from the H4

- **The jog has two directions only.** Pressing it in cannot be read on this
  board (AetherVNA's notes). So, as in AetherVNA's own menus: a click left or
  right moves, **holding right for half a second selects**, **holding left
  goes back**. Holding does not repeat. Everything is also on the touch screen.
- **Touch works from the first start** with the touch map AetherVNA measured
  on its unit. If taps land off, run Settings > Touch calibration.
- **Which way up:** the first start puts the top of the picture at what is
  the left edge of the stock firmware's screen. If that is wrong for how you
  hold it, Settings > Screen turns it round.
- **Frequencies stop at 3 GHz** (DipStick keeps them in 32 bits), as on the
  NanoVNA-F V2 and V2_2 ports. Calibration ranges: HF, VHF/UHF, LoRa/33cm and
  1 to 3 GHz, plus "this band only".
- **No starter calibrations.** Calibrate a range before trusting a reading.
- **Sweeps are slower than on the H4**: AetherVNA's settling times are set for
  accuracy: by its figures about 19 ms a point below 100 MHz and 25 ms above
  (an estimate, not yet timed on a unit), so a 201-point
  sweep takes 4 to 5 seconds. Tune Mode (one frequency) updates many times a
  second.
- Not there yet: SD card backup, brightness setting.

## Install

The file goes in through Zeenko's own bootloader, exactly like a stock
firmware update, and lands in the same place (0x08004000). The bootloader
itself is never written, so the stock firmware can be put back the same way.

1. **Get the stock firmware file for your unit first** and keep it. You need
   it to go back.
2. Put the unit in its bootloader: switch it on with the jog pressed in (the
   screen stays blank), or from a running DipStick use Settings > Firmware
   update, or the `bootloader` console command.
3. Send `LiteVNA64_DipStick-V0.1.bin` with the program you use for stock
   firmware updates (any tool that speaks the NanoVNA V2 update protocol).
4. Switch off and on.

**Keep your hands off the jog while the unit restarts**, other than in step 2.
AetherVNA's notes record that a restart with the jog held to one side started
the processor's built-in ROM loader ("AT32 Bootloader DFU") instead. Nothing
is lost if that happens (switch off, unplug USB, switch on), but never send
anything to that loader: it can erase Zeenko's bootloader.

### Going back to the stock firmware

1. In DipStick's USB console (a serial port; any terminal program), type
   `erase`. That clears DipStick's own settings and calibrations.
2. Bootloader, as above, and send the stock file.

DipStick keeps its data at 0x08050000 to 0x0805AFFF, inside the area AetherVNA
uses for the same purpose. Where the stock firmware keeps its own settings
has not been looked at (AetherVNA's notes say the same), so expect to redo
the stock firmware's touch calibration and calibrations afterwards.

### If something goes wrong

- **Blank screen about ten seconds after plugging into a computer:** the
  computer saw the unit but did not set up its serial port, and AetherVNA's
  start-up code handed over to the bootloader (it does this so that a broken
  firmware can always be replaced). Switch off and on.
- **It keeps restarting:** after two watchdog restarts in a row the same code
  goes to the bootloader by itself. Send a firmware file.
- **A message instead of the menu** ("No reference clock"): the USB console
  still answers; `bootloader` gets you back.

## USB console

A serial port (it reports itself as AetherVNA's, since that code is unchanged).
`help` lists the commands: `version`, `capture` (the screen as text, in the
format AetherVNA's `host/screenshot.py` turns into a PNG), `erase`,
`bootloader`, `reset`. AetherVNA's measurement commands are not here: for
those, run AetherVNA itself.

## Building

Needs only `arm-none-eabi-gcc`.

```
sh LITEVNA64/compile.sh        # or: make -C LITEVNA64
```

gives `LITEVNA64/build/LiteVNA64_DipStick-V0.1.bin` (about 118 KB; 74 KB of
the 96 KB of RAM). If the compiler is not on the PATH, set `CROSS` to its
prefix, for example `CROSS=~/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-`.

## How it is put together

| File | What it is |
|---|---|
| `aether/` | AetherVNA's files, unchanged, from commit `552a04f` (GPL-3.0-or-later, see `aether/LICENSE`): `main.c` (start-up, clocks, watchdog, boot guard, main loop), `usb.c`, `vna.c` (signal sources, sampling), `lcd.c` (screen, touch controller), `gpio.c`, `font5x7.c` and headers |
| `board.c`, `board.h` | The only code that touches AetherVNA's: one raw S11 reading at a frequency, the screen turned upright, jog, touch, battery, flash. It also supplies the two functions AetherVNA's main loop calls for its own screens, which is how DipStick gets to run |
| `dipstick.c` | The NanoVNA-D names DipStick is written against (sweep, one-port calibration, storage, input), after `NANOVNA_F_V2/dipstick.c` |
| `console.c` | The USB console |
| `dt_port_arrow.h` | The calibration wizard's "PORT 1" heading |

AetherVNA's own calibration, screens, SD card and console are left out; the
linker drops what `vna.c` then no longer needs. To move to a newer AetherVNA,
copy the same files over `aether/` and rebuild.

Shared code changed for this port: three lines in `vna_modules/dt_ui.c` (the
About screen's version line, under `DT_LITEVNA`).

## What to test first

1. It starts and shows the main menu the right way up, colours right (yellow
   on black), text not mirrored.
2. Touch lands where you tap; the jog moves, holds select and go back.
3. Calibrate HF (OPEN, SHORT, LOAD), then Antenna Check on a known antenna or
   a 50 ohm load (SWR close to 1.0) and an open port (SWR off the scale).
4. The same on VHF/UHF, where the second pair of signal sources takes over
   at 100 MHz.
5. Settings survive a restart; going back to stock works.

## Licence and credits

GPL v3 or later. DipStick by HamRadioDude, on NanoVNA-D by DiSlord, from the
original NanoVNA by edy555. The hardware layer is AetherVNA, Copyright (C)
2026 the AetherSDR project. Not affiliated with Zeenko.
