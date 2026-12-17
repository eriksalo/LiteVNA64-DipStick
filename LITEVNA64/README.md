# DipStick for the LiteVNA 64 (experimental)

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

**Status: V0.1 has run on three real units.** The first (2026-12-12: a LiteVNA 64 labelled
HW version 64-0.3.1, whose USB identity reports hardware revision 2; which stock
version it had been running was not recorded)
was flashed through Zeenko's bootloader with `lv_flash.py`, started, showed
the DipStick menu, and its owner went through the checks under *What to test
first* and reported that it works. Two other owners have since
[reported V0.1 working](https://github.com/HamRadioDude/NanoVNA-DipStick/pull/150),
as sent to the DipStick project (commit `09e58ac`): on HW version 64-0.3
(HF, VHF/UHF and LoRa/33cm calibrated, a 50 ohm load at SWR 1.00 at 915 MHz,
settings kept) and on 64-0.3.2 (LoRa/33cm calibrated, SWR within 0.03 of
MafiaVNA64 from 889 to 941 MHz; both use AetherVNA's hardware code; jog not
tested). There is no report for 64-0.3.3. No measurements were compared against
an independent instrument. Expect rough edges, and please report what you see, with
the hardware version printed on the back of your unit.

**On HW version 64-0.3.1, stock v1.4.10 may not start, with or without
DipStick.** Two 64-0.3.1 units stay blank with `liteVNA64-260713.bin`; it
runs the processor at 264 MHz, above the chip's 240 MHz limit. Going back to
that file worked on a 64-0.3 unit. Before you install, find out which stock
file your unit runs and keep that one. See *Going back to the stock firmware*
below.

**Known problem:** the USB console does not open from Windows 11 (the port
is listed, but setting it up fails with "A device attached to the system is
not functioning"). The USB code is AetherVNA's, developed against Linux. Until
that is found, `capture` and the `bootloader` command are out of reach from
Windows; the jog and Settings > Firmware update do not need them.

**Check your hardware first.** AetherVNA mapped the board on one unit:
hardware revision 2 (AT32F403A processor, MS5351M and two MAX2871 signal
sources, 24 MHz reference, 480 x 320 screen). Its notes say the wiring was
not checked against any other revision or any other LiteVNA model (62, 67).
The units labelled 64-0.3 and 64-0.3.1 both report revision 2. Read it with
`lv_flash.py info` while the stock firmware runs: in the bootloader it reads 0.
`lv_flash.py` shows the revision but does not check it or the model, and
NanoVNA V2 types have the same bootloader USB id.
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
itself is never written. Putting the stock firmware back the same way did
not work on the test unit: read *Going back to the stock firmware* first.

1. **Get the stock firmware file for your unit first** and keep it.
2. Put the unit in its bootloader: switch it on with the jog pressed in (the
   screen stays blank), or from a running DipStick use Settings > Firmware
   update, or the `bootloader` console command.
3. Send `LiteVNA64_DipStick-V0.1.bin` (on the
   [Releases page](https://github.com/eriksalo/LiteVNA64-DipStick/releases), or build it, below). `lv_flash.py` here does it from
   Windows, Linux or macOS (Python 3 with pyserial); it sends the same bytes
   as the open NanoVNA V2 project's `bootload_firmware.py`, checks that the
   file is built for the right address, and writes only to a unit that is in
   its bootloader:
   ```
   python LITEVNA64/lv_flash.py info  --port COM12
   python LITEVNA64/lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin --dry-run
   python LITEVNA64/lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin
   ```
   Any other tool that speaks the NanoVNA V2 update protocol should do as well.
4. The unit restarts by itself into DipStick.

The stock file is `liteVNA64-260713.bin` (v1.4.10 at the time of writing), in
the "Latest firmware and software" folder linked from
[Zeenko's LiteVNA page](https://www.zeenko.tech/litevna).

**Keep your hands off the jog while the unit restarts**, other than in step 2.
AetherVNA's notes record that a restart with the jog held to one side started
the processor's built-in ROM loader ("AT32 Bootloader DFU") instead. Nothing
is lost if that happens (switch off, unplug USB, switch on), but never send
anything to that loader: it can erase Zeenko's bootloader.

### Going back to the stock firmware

Bootloader, as under *Install*, and send the stock file the same way.
On a unit labelled 64-0.3 this worked with stock v1.4.10, after DipStick and
AetherVNA had both saved calibrations
([report](https://github.com/HamRadioDude/NanoVNA-DipStick/pull/150)).

**On two units labelled 64-0.3.1 stock v1.4.10 does not start, and DipStick
is not the cause.** What was done on the first (2026-12-12):

1. Stock v1.4.10 (`liteVNA64-260713.bin`) sent through the bootloader with
   `lv_flash.py`, every block acknowledged: blank screen, nothing on USB.
2. DipStick's saved data cleared (0x08050000 to 0x0807FFFF, with the eraser
   file below), the stock file sent again, and the unit switched off with USB
   unplugged: still blank.
3. DipStick V0.1 sent again: it started as before.

What has been ruled out on that unit: the chip is set to 224 KB of RAM, which
the stock file needs (option byte EOPB0 reads 0xFE); the bootloader starts an
image whose stack is at the top of that RAM; the bootloader is intact.

The cause, found by the owner of the second 64-0.3.1 unit (zentrog, in the
pull request linked above): v1.4.10 sets the processor clock to 264 MHz
(24 MHz / 2 x 22; the constant 0xA8972501 at file offset 0x8AF8), and the
AT32F403A's limit is 240 MHz. That unit stays blank with v1.4.10 although no
other firmware had ever been on it. Changing the one byte at file offset
0x8AFA from 0x97 to 0x8F makes it 240 MHz, and with that the file started on
both units (2026-12-17 on the first: stock screen, USB answering as hardware
revision 2, firmware 2.2).

That changed file is a test, not a firmware to rely on: the rest of v1.4.10
still assumes 264 MHz. On the first unit a calibration and an SWR reading
looked right; nothing was compared with another instrument. The second
unit's owner reports that the stock firmware of 2022-02-28 and DiSlord's
v1.3.39 run there unchanged; neither has been tried here. If your unit is a
64-0.3.1, note which stock version it shows (CONFIG > VERSION) before you
install anything, and keep that file. Reports from other units are welcome
in an issue.

Two helper files build from this directory. Neither is a DipStick:
`sh compile.sh eraser` makes a file that only clears DipStick's saved data
and says so on the screen; `sh compile.sh info` makes one that writes nothing
and shows the option bytes and facts about the bootloader, with a read-only
`dump` console command.

DipStick keeps its data at 0x08050000 to 0x0805AFFF, inside the area AetherVNA
uses for the same purpose.
Saving in DipStick can overwrite calibrations saved by AetherVNA or MafiaVNA64;
one owner lost one that way. The stock firmware reads settings at 0x080FF800,
which DipStick never writes. Stock v1.4.10 refers to nothing in DipStick's
area, and on the 64-0.3 unit it started with DipStick's data still there.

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
| `lv_flash.py` | Sends a firmware file through Zeenko's bootloader |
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
5. Settings survive a restart.

## Licence and credits

GPL v3 or later. DipStick by HamRadioDude, on NanoVNA-D by DiSlord, from the
original NanoVNA by edy555. The hardware layer is AetherVNA, Copyright (C)
2026 the AetherSDR project. Not affiliated with Zeenko.
