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
the hardware version printed on the back of your unit. The source here now
builds V0.2-m1. What V0.2 changes is listed under *What to test first*
from item 6 on. V0.2-m1 has been installed on the first unit only, and its Antenna
Guide has calibrated and measured two antennas there; the rest of that list
has run only in the PC simulator. Settings > About shows which build a unit runs (*Install*, step 4).

**On HW version 64-0.3.1, stock v1.4.10 may not start, with or without
DipStick.** Two 64-0.3.1 units stay blank with `liteVNA64-260713.bin`; it
runs the processor at 264 MHz, above the chip's 240 MHz limit. Going back to
that file worked on a 64-0.3 unit. Before you install, find out which stock
file your unit runs and keep that one. See *Going back to the stock firmware*
below.

**Reactance sign, fixed 2026-12-19.** Until then every reading was mirrored
(the complex conjugate): SWR and magnitude were right, but a capacitor read as
an inductor and Cable Check found no length. Found and measured by zentrog on
a 64-0.3.1. The fix has not yet been checked on a unit by the port's author.
Calibrations saved by an earlier build are no longer loaded: calibrate again.
Settings and the touch calibration are kept.

**Known problem:** the USB console does not open from Windows 11 (the port
is listed, but setting it up fails with "A device attached to the system is
not functioning"). The USB code is AetherVNA's, developed against Linux. Until
that is found, `capture` and the `bootloader` command are out of reach from
Windows. Sending a firmware file does not need them: the unit is put in its
bootloader with the jog as it is switched on (*Install*, step 2).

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
  board (AetherVNA's notes). So: a click left or right moves. To select,
  **hold it right until the keys along the bottom turn into a bar that says
  LET GO** (0.6 s), **then let go**. To go back, hold it left the same way.
  A hold is acted on only when the jog has been let go: a fault with the jog
  held would restart the unit into its ROM loader (see *Install*). LET GO
  waits 2 s; a jog still held after that does nothing, and neither does
  letting go of it then. The same goes for the touch screen: a tap is not
  taken while the jog is held, only once it has been let go, if the finger
  is still there. (Sweeps carry on behind a jog that stays held, and the
  picture follows them; the band last picked with the arrows is saved only
  after the jog has been let go.) A click, too, counts only once the jog
  has read let go for 20 ms, so a jog that loses contact for a moment under
  a steady hold stays one hold. **Nothing is saved while the jog is held:**
  a calibration whose last part was measured with the jog held shows LET GO,
  and if the jog stays held it ends on "Not saved" (the calibration works
  until the unit is switched off; REDO measures it again). A setting changed
  with the jog held is saved with the next thing that is saved.
  Holding does not repeat. With the picture
  turned (Settings > Screen) right and left are those of the picture as you
  then see it, for clicks and holds alike. Everything is also on the touch
  screen.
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
  sweep takes 4 to 5 seconds. Tune Mode (one frequency) updates about twice
  a second (the simulator's figure, 0.57 s for a reading and its redraw;
  not timed on a unit). Its lowest frequency is 50 kHz, the unit's own.
- Not there yet: SD card backup, brightness setting.

## Install

The file goes in through Zeenko's own bootloader, exactly like a stock
firmware update, and lands in the same place (0x08004000). The bootloader
itself is never written. Putting the stock firmware back the same way did
not work on the test unit: read *Going back to the stock firmware* first.

1. **Get the stock firmware file for your unit first** and keep it.
2. Put the unit in its bootloader: switch it off, then on with the jog
   pushed straight in (not to a side: that is the ROM loader, below), and
   let go as soon as the computer shows the port (the screen
   stays blank). Nothing on DipStick's screens does this: Settings >
   Firmware update opens a page that says how, and restarts nothing. Where
   the USB console opens, its `bootloader` command does it too.
3. Send the firmware file: `LiteVNA64_DipStick-V0.1.bin` from the
   [Releases page](https://github.com/eriksalo/LiteVNA64-DipStick/releases), or one you built
   (below: a built file's name carries its version and build id, and goes
   in place of the name in the lines here). `lv_flash.py` does it from
   Windows, Linux or macOS (Python 3 with pyserial); it sends the same bytes
   as the open NanoVNA V2 project's `bootload_firmware.py`, says what the
   file is before it sends anything, checks that it is built for the right
   address, and writes only to a unit that is in its bootloader:
   ```
   python LITEVNA64/lv_flash.py check --file LiteVNA64_DipStick-V0.1.bin
   python LITEVNA64/lv_flash.py --list
   python LITEVNA64/lv_flash.py info  --port COM12
   python LITEVNA64/lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin --dry-run
   python LITEVNA64/lv_flash.py flash --port COM12 --file LiteVNA64_DipStick-V0.1.bin
   ```
   `check` needs no unit. It prints the build found inside the file, the kind
   of file (firmware, eraser, info or unknown), its size, CRC32 and SHA-256,
   and compares the SHA-256 with a `.sha256` file or a `SHA256SUMS.txt` lying
   beside it. A file built from V0.2 on is refused when there is neither,
   by `check` and by `flash`: nothing inside a file says how long it must
   be, so a file cut short would pass for a whole one (`--no-checksum`
   takes it all the same). For a firmware it also prints what Settings >
   About must show once the file runs.
   `--list` shows the serial ports with their USB VID:PID. `flash`
   prints the same facts first, with or without `--dry-run`, and refuses a
   file whose checksum is wrong, the eraser (unless `--allow-eraser` is
   given) and any file it cannot name, stock firmware included (unless
   `--allow-unknown` is given). It opens only a port that `--list` shows.
   On the test unit the bootloader showed as VID:PID `04b4:0008` and the
   running firmware as `1209:0001`. `flash` and `info` open only a port
   with the bootloader's id, and say so when given another; `--force-port`
   overrides that, for a unit whose bootloader shows a different id. A port
   that shows `2e3c:df11` is the processor's ROM loader and is never opened.
   `04b4:0008` is the id of the whole NanoVNA V2 family, in the bootloader
   and in normal use, and the script cannot tell one such unit from
   another: **unplug every other analyzer before `flash`**, and look at
   `--list` first. Options must be written out in full (`--force` is not
   taken for `--force-port`). With `--dry-run` and a `--port`, the unit is
   asked what it is and nothing else is sent.
   Any other tool that speaks the NanoVNA V2 update protocol should do as well.
4. The unit restarts by itself into DipStick: keep your hands off the jog
   until the menu shows. Then open Settings > About. Under the version it
   says `build` and the build id, the same id `check` printed for the file:
   that is the proof that the file just sent is the one running. (Files
   from before this line was added show the version only.)

The stock file is `liteVNA64-260713.bin` (v1.4.10 at the time of writing), in
the "Latest firmware and software" folder linked from
[Zeenko's LiteVNA page](https://www.zeenko.tech/litevna).

**Keep your hands off the jog while the unit restarts**, other than in step 2.
AetherVNA's notes record that a restart with the jog held to one side started
the processor's built-in ROM loader ("AT32 Bootloader DFU") instead. Nothing
is lost if that happens (switch off, unplug USB, switch on), but never send
anything to that loader: it can erase Zeenko's bootloader. `lv_flash.py`
refuses a port that reports that loader's USB identity (2e3c:df11).

### Going back to the stock firmware

Bootloader, as under *Install*, and send the stock file the same way
(`lv_flash.py` wants `--allow-unknown` for a file that is not a DipStick).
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
`dump` console command. Their file names begin `LiteVNA64_Eraser` and
`LiteVNA64_Info`, and the build id inside them ends in `-eraser` and `-info`.
`lv_flash.py` knows them by the text of their screens as well: a file that
holds the eraser's text is the eraser whatever its build id says, and a file
whose build id and contents disagree is unknown. It sends the eraser only
with `--allow-eraser`, and a stock firmware file only with `--allow-unknown`.

DipStick keeps its data at 0x08050000 to 0x0805AFFF, inside the area AetherVNA
uses for the same purpose (0x08050000 to 0x0807FFFF). In the same area,
0x08060000 to 0x08075FFF is set aside for the Antenna Guide
(`doc/antenna-guide-plan.md`), and a build with the guide saves its calibration
there. The console's `erase` clears both. The eraser file clears the whole area.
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
- **A message instead of the menu** ("No reference clock"): DipStick found
  that out as it started and stopped there, before measuring or saving
  anything and with its signal source off. It does not restart by itself.
  Switching off and on is safe. If the message comes back every time, send
  the firmware file again as under *Install*; if it still does, please open
  an issue. The USB console still answers while the message shows.
- **"No reading" where a result should be:** readings failed, four points in
  a row or more than one point in ten of a sweep, and DipStick shows no
  result rather than one made of the rest. A calibration step that gets no
  reading is not taken. Switch off and on. A single point that fails takes
  its neighbour's reading and the sweep counts. A reading the hardware
  layer marks as doubtful (clipped, or with a weak reference signal) is
  shown like any other: nothing on the screens says so yet.
- **"Not saved" after a calibration:** the screen says why: the jog was held
  when it was time to save, saving is off after the console's `erase`, or
  what was written did not read back right.

## USB console

A serial port (it reports itself as AetherVNA's, since that code is unchanged).
`help` lists the commands: `version` (the version and the exact build, as
under *Building*), `capture` (the screen as text, in the
format AetherVNA's `host/screenshot.py` turns into a PNG), `erase`,
`bootloader`, `reset`. `erase` clears everything DipStick has saved and the
area set aside for the Antenna Guide: 66 sectors, about 3 s (worked out, not
timed on a unit), after which it answers `erased; nothing is saved until the
unit is switched off and on`. From then until it is switched off, DipStick
writes nothing to flash: no setting, no band, no calibration (its last
screen says "saving is off"), no result. So the unit starts as new at the
next switch-on whatever was done in between. With the jog held, or held
within 20 ms of the command, `erase` does nothing and says so, as
`bootloader` and `reset` do. The jog is asked once, before the erase
begins: keep your hands off it for the three seconds. While it erases, the
picture stands still and jog and touch are not read. AetherVNA's measurement
commands are not here: for those, run AetherVNA itself.

## Building

Needs only `arm-none-eabi-gcc` (and `awk`, which comes with any POSIX shell,
for the checks at the end of the build with the guide).

```
sh LITEVNA64/compile.sh        # or: make -C LITEVNA64
```

gives `LITEVNA64/build/LiteVNA64_DipStick-V0.2-m1-<id>.bin` and its SHA-256
beside it, in a file of the same name with `.sha256` added. That build has
the Antenna Guide in it (about 200 KB) and its id ends in `-guide`; `GUIDE=0 sh
LITEVNA64/compile.sh` builds the firmware without the guide, with an id that
ends in `-noguide` (about 123 KB; 74 KB of the 96 KB of RAM), and the two
never share a file name. In the guide, What is this antenna
measures and Tune an antenna is not built yet (see the Antenna Guide below). If the
compiler is not on the PATH, set `CROSS` to
its prefix, for example `CROSS=~/.platformio/packages/toolchain-gccarmnoneeabi/bin/arm-none-eabi-`.

`V0.2-m1` is the version, which the About screen shows. `<id>` says which
build exactly: the git short hash with its letters in upper case, `-dirty`
when `LITEVNA64` or `vna_modules` hold a change or a new file that is not
committed (`nogit` when git cannot say), then the kind of file: `-guide` or
`-noguide` for the firmware, `-eraser`, `-info`. For example
`LiteVNA64_DipStick-V0.2-m1-1A2B3C4-guide.bin`. (A file made before there was
a guide ends in `-fw`; `lv_flash.py` still calls it firmware.) Both are inside the file, in the
line the console's `version` prints, and `lv_flash.py check` reads them from
there. The file holds no date or time: the same commit built again gives the
same bytes. `VERSION` (11 characters at most) and `BUILD_ID` can be set in the
environment; a `BUILD_ID` set there must end in the kind being built, and if
it begins with seven hex digits they must be the commit that is checked out,
with `-dirty` when the sources hold changes (where git can say). A build
first removes the files of the same name, so a build that stops at an error
leaves no file from an earlier state of the sources. The About screen shows
the version and, under it, `build <id>`.

`python tools/check_lv_flash.py` checks, without a unit, what `lv_flash.py`
says about a file and what it refuses, and the build ids `compile.sh` refuses.
`tools/sim/check_lv.sh` (Linux or WSL) runs the port's own code on a stand-in
board in the PC simulator and ends in PASS or FAIL.

### The Antenna Guide

**What is this antenna works from end to end in the PC simulator. On a unit
it has calibrated and measured two antennas so far. Build 25DBC9A picked the
wrong dip of the first, which is corrected since (F067E00). Every figure that decides a
verdict is a starting guess.** `doc/antenna-guide-plan.md` is the plan.

The main menu's first row, Antenna Guide > What is this antenna, asks what
the connector and the shape are, and says when an adapter is needed (a HOLE
with a loose nut screws on and does not connect). The first time, it then
makes a calibration of its own: OPEN, SHORT, LOAD and at last nothing on
PORT 1, each begun by MEASURE, about half a minute each for the three parts
by the simulator's figures. It says when a part reads like another one. It
is kept over power-off and is separate from the calibrations of the Calibrate
menu, which it does not touch. Then the antenna goes on, MEASURE sweeps
100 MHz to 6 GHz in about 15 s with a three-second HANDS OFF before it, and
the graph numbers the dips. A hold to the right looks closer at one and then
says what the antenna is tuned for and how sure that is, or why nothing can
be said: no contact, a short, no dip, a load, a cable. Any press or tap stops
a measurement, and nothing of it is kept.

**Tune an antenna is not built**: its row leads to "Not in this build yet",
and so do the parts that go with it. The screens of it exist and are drawn
only in the simulator, from made-up measurements put in through one test
entry that the firmware is never built with (`DT_GUIDE_TEST`).

The measurements are jobs that the main loop runs a piece at a time
(`guide_port.c`), with the wait for the jog to be let go, a time limit on
every phase, and the USB and battery rules. The calibration is kept as read,
in one of two banks of flash; a new one goes into the other bank and counts
only once its header, written last, is there, so one that is stopped, fails
or loses power leaves the one before in use. `tools/sim/lv_sim_job.c` runs
all of it on a made-up board, with the power cut in every write: that shows
the code does what was meant, and nothing about the unit. One line,
`#define GUIDE_MEASURES` in `guide_port.c`, switches it: at 0 the guide
measures nothing, and `compile.sh` then stops if the image can measure or
write after all. The plan's sections 3c and 3d list what was decided on the
way.

Two safeguards go with it. The guide's functions
that fill a text buffer have a guard word in their stack frame; if one is
found changed, the screen says GUIDE STOPPED and G-04 and the unit waits to
be switched off and on, restarting nothing. `compile.sh` stops unless every
function marked for the guard has it in the image, and unless what is called
then is that one screen; the screen is run in the simulator, the compiler's
call of it has never run. And the guide notes which of
its screens a press is being handled on, in memory that a restart leaves
alone: after a restart in the middle of one, the guide's first screen says
"Last run stopped in step N". `compile.sh` prints the ten largest stack
frames of the guide's code and the deepest the stack can get, worked out
from the image by `stack_bound.awk` (which says how), against the 12 KB kept
for the stack. Those figures are worked out, not measured on a unit.

`tools/sim/check_lv.sh` (it needs `python3` as well as `gcc`) goes every row,
every key and BACK of every guide screen by the jog alone and by touch alone,
against a table written from the plan, checks every text of every screen and
saves the screens; `python tools/sim/lv_sheets.py` (needs Pillow) then lays
them out as contact sheets in `tools/sim/out_lv/sheets/`, eight screens to a
page, each screen under the plan's name for it and a line on how it is
reached. `doc/guide-headlines.md` says in a sentence what each headline,
heading and stop code means; the check holds it to the firmware's own table.

The guide's maths is written too (`../vna_modules/dt_guide_math.c`): the
correction from the three calibration readings and its self-checks, SWR and
the dips of a trace, the verdict of What is this antenna, and what a tuning
reading leads to, with the amount to cut. All but that last part is in use;
the linker drops what nothing calls. Every number that decides an outcome is a
row of one table, `../vna_modules/dt_guide_tab.h`, and
`doc/guide-thresholds.md` lists the rows with where each value comes from;
most are starting values to be set at the unit in M2 to M5. The same file is
compiled for the PC by `tools/sim/check_lv.sh` and run through
`tools/sim/gm_test.c`: named cases built from models of antennas, cables and
the calibration kit, and made-up inputs by the hundred thousand. It is
written to give the same numbers on the PC and on the unit (single
precision, nothing from the maths library, the square root as the
processor's own instruction, no fused multiply and add), and `compile.sh`
holds the object to that; no ARM code has been run, so that is argued, not
shown. A model on a PC says nothing about the unit. What was decided while
it was written, where the plan leaves it open, is in the plan (section 2b)
and in `doc/guide-thresholds.md`.

The guide's code and tables are linked after everything else
(`.guide_text`, `.guide_rodata` in `link.ld`), and the build stops if the code
from before the guide no longer ends below `0x08020000`. Its short texts
(headings, rows and their notes) are string constants and lie among the other
strings. With the guide in it the compiler makes other choices about what to
fold into what in the existing code too (it is one source file to the
compiler): the two builds do not share their code byte for byte.

## How it is put together

| File | What it is |
|---|---|
| `aether/` | AetherVNA's files, unchanged, from commit `552a04f` (GPL-3.0-or-later, see `aether/LICENSE`): `main.c` (start-up, clocks, watchdog, boot guard, main loop), `usb.c`, `vna.c` (signal sources, sampling), `lcd.c` (screen, touch controller), `gpio.c`, `font5x7.c` and headers |
| `board.c`, `board.h` | The only code that touches AetherVNA's: one raw S11 reading at a frequency, the screen turned upright, jog, touch, battery, flash. It also supplies the two functions AetherVNA's main loop calls for its own screens, which is how DipStick gets to run |
| `dipstick.c` | The NanoVNA-D names DipStick is written against (sweep, one-port calibration, storage, input), after `NANOVNA_F_V2/dipstick.c` |
| `lv_input.c` | The jog and the touch panel: click, hold and tap, from the levels the board reports, and the wait for the jog to be let go before a hold is acted on. Part of `dipstick.c`, which includes it; kept apart so the PC simulator runs the same code |
| `console.c` | The USB console |
| `lv_flash.py` | Says what a firmware file is, and sends it through Zeenko's bootloader |
| `guide_port.c` | What the Antenna Guide needs of the port (only with `GUIDE=1`): its measurement job, its part of flash, the USB and battery rules, GUIDE STOPPED. Part of `dipstick.c`. `GUIDE_MEASURES` in it is 0: the firmware measures nothing with it yet |
| `guide_grid.h` | The 767 frequencies of the guide's survey, a table inside `guide_port.c`. Printed by the simulator (`lv_sim_job --grid`), and `tools/sim/check_lv.sh` holds it to that |
| `stack_bound.awk` | For `compile.sh`: the guide's largest stack frames and a bound for the stack, from the compiler's figures and the linked image, and what else the image of a build with the guide is held to (what the guide can call, where its code lies, its stack guards). `tools/sim/check_stack_bound.sh` holds it to made-up images whose answer is known |
| `../vna_modules/dt_guide.c`, `dt_guide_scr.c`, `dt_guide.h` | The Antenna Guide (only with `GUIDE=1`): the table of its steps with their texts and the flow through them, part of `dt_ui.c`; the drawing of a step, part of `dt_screens.c`; and what the two share |
| `../vna_modules/dt_guide_math.c`, `dt_guide_math.h`, `dt_guide_tab.h` | The Antenna Guide's maths (only with `GUIDE=1`), a compilation unit of its own with no screen, no board and no memory of its own, and the one table of every threshold and band it decides by. Not called yet. `tools/sim/gm_test.c` is its harness on the PC |
| `doc/antenna-guide-plan.md`, `doc/guide-headlines.md`, `doc/guide-thresholds.md` | The guide's plan, what each of its headlines and stop codes means, and the table of thresholds and bands with where each value comes from |
| `dt_port_arrow.h` | The calibration wizard's "PORT 1" heading |

AetherVNA's own calibration, screens, SD card and console are left out; the
linker drops what `vna.c` then no longer needs. To move to a newer AetherVNA,
copy the same files over `aether/` and rebuild.

Shared code changed for this port, under `DT_LITEVNA`, in `vna_modules/`:
in `dt_ui.c` the About screen's version line and build id, the Settings rows
that read differently here (Screen, Touch calibration, Firmware update and
the page it opens), the name of a "this band only" calibration, what the
screens do while a sweep of the band they name is not in yet or gave no
reading, what the help pages and the charts' note say about the jog, that
the band picked with the arrows is not saved while the jog is held, that
Settings > Touch calibration does not write the settings a second time
when it returns, that BACK from the main menu and from a calibration step
puts the band's own sweep range and calibration back, that Tune Mode takes
no frequency below 50 kHz, and why a calibration was not saved; in
`dt_screens.c` and `dt_screens.h` the words for those, the About credits,
the "Not saved" texts and Antenna Check's MODE row. Two changes in
`dt_screens.c` are for every device (commit f0e0117). The lines Antenna
Check and Tune Mode make from a reading are written with a length limit,
and a band edge whose SWR is 1000 or more reads HI. And `dt_fmt_fixed`
shows a number too large for 32 bits as the largest there is and
not-a-number as 0, by rule (in C that conversion was undefined). Compiled
alone with each device's own flags, `dt_screens.c` grew by 183 bytes for
the H4 (-O2; the commit's message says 154 at -Os, which is not the H4's
level) and by 559 for the NanoVNA-F V2. The other SWR rows of these screens
read HI from 10:1 up; the band edges' 1000 is not the same rule, and which
of the two it should be is open.

## What to test first

1. It starts and shows the main menu the right way up, colours right (yellow
   on black), text not mirrored.
2. Touch lands where you tap; a click of the jog moves, and a hold selects
   or goes back once the jog is let go (items 14 to 18).
3. Calibrate HF (OPEN, SHORT, LOAD), then Antenna Check on a known antenna or
   a 50 ohm load (SWR close to 1.0) and an open port (SWR off the scale).
4. The same on VHF/UHF, where the second pair of signal sources takes over
   at 100 MHz.
5. Settings survive a restart.

V0.2 changes how the existing screens behave in these places. All of it
has run in the PC simulator (`tools/sim/check_lv.sh`) and, as this source
stands, none of it on a unit, so at the first flash of a V0.2 file check
these too. Every time given here is the simulator's or worked out, never
measured on a unit: note the real ones. Items 21 to 24 are the ones to do
first; then go down the list.

6. Rest a finger on Settings > Theme for five seconds, shift it about, then
   lift it: the theme changes once. The next tap anywhere works. Quick taps
   on DOWN each move the highlight, and quick taps on rows and on the
   keypad's digits are each taken once, none missed and none doubled (a tap
   waits 20 ms for the jog).
7. Hold a finger on the panel while switching on: nothing opens, and after
   it has lifted, taps work. Push the jog to a side just after the screen
   has come up (never while switching on) and hold it: nothing opens; after
   letting go, the first click and the first tap each act once.
8. Rest a finger on the panel through a few sweeps in Antenna Check: the
   readings should be the same as with the hands off, and the sweeps must
   keep completing (a panel that reads a finger as jumping about could hold
   them up).
9. Switched on with no USB cable, the DipStick screen comes up at once.
   Switched on while plugged into a computer, the screen may stay blank for
   up to 1.5 s first (3 s at the very most) while the computer sets up USB.
   Note how long it is, and whether the computer then shows the serial port.
10. Pick a band: Antenna Check says "Sweeping..." until that band's first
    sweep is in, then shows its result. The same after changing Settings >
    Reference, and after Cable Check. Note how long the wait is.
11. "No reading" should not appear in ordinary use, on any band. If it
    does, note the band, the screen and what was on PORT 1. With PORT 1
    open, or the cable moved during a sweep, the screens may say "No load";
    jog and touch must stay alive. (A fault in the signal source would more
    likely show as wrong figures than as "No reading": the hardware
    layer's own marks of a doubtful reading are not shown yet. If "Signal
    source does not answer" ever shows at switch-on, trust no figure after
    it.)
12. Settings > Firmware update reads "from a computer" and opens a page of
    text; BACK returns, and the unit does not restart. Settings > About
    shows, under the version, `build` and the id that `lv_flash.py check`
    printed for the file you sent.
13. With Settings > Screen turned, the power-on screen is turned too.

The jog's hold, the wider erase and the words that go with them are new
after that, and have likewise run only in the simulator:

14. On the main menu, hold the jog right. After a good half second the keys
    along the bottom turn into one bar that says LET GO, in the colour of
    the highlighted key (yellow with black letters in the DT theme), and
    nothing else changes for as long as you hold. Let go while it shows: the
    highlighted row opens. Hold left the same way: it goes back. Try it in
    Antenna Check while it sweeps (MODE steps, after you let go) and on a
    calibration step (the measurement begins after you let go). Look at the
    bar in each theme. In Multi-band Scan the bar can take several seconds
    to come up: the jog is not read while a scan runs, as before.
15. Hold the jog right and keep it there for five seconds. LET GO shows for
    about two seconds, then the keys come back and nothing has opened. Let
    go: still nothing. The next click moves as usual. The same to the left.
16. Hold the jog past LET GO again, keep holding, and tap a row with the
    other hand: nothing opens. Lift the finger, let go of the jog, tap the
    row: it opens. Once more, but this time let go of the jog while the
    finger is still on the row: the row opens then. In Antenna Check, tap an
    arrow for another band, hold the jog at once for ten seconds, let go,
    wait for one more sweep, and switch off and on: it starts on that band.
    In Settings > Touch calibration, touch the three crosses and, with the
    finger still on the third, click the jog to a side or hold it there:
    taps land as they did before, whether the jog is let go before the
    finger lifts or after. Then run it again with the jog left alone, lifting
    the finger fully between crosses: it is taken, and still there after
    off and on. A finger that stays down for five seconds after a cross has
    turned green ends it with nothing changed; so does the jog at any moment.
17. Short clicks, one after another: each moves one row, and LET GO never
    flashes up. Click right ten times at about three a second and count the
    rows moved (in the simulator, where a full redraw takes 0.31 s, every
    second click is lost at that pace and none at one every 0.4 s). Then
    hold steadily for about half a second, twenty times: the highlight must
    never move before LET GO shows, and each hold must select exactly once
    after you let go, never twice and never nothing. Do the same in Cable
    Check: the coax type must not change under a hold. (A contact lost for
    less than 20 ms under a steady hold is now taken as the same hold. A
    hold that sometimes does nothing, with no LET GO bar, would mean the
    other direction read falsely during the press; one that shows LET GO
    and then does nothing, that it read falsely during the wait. Say so if
    you see either.) Leave the jog alone for a minute in Antenna Check:
    the sweeps keep completing and taps are taken at once.
18. Settings > Screen, to turn the picture, and turn the unit to match. A
    click towards the right of the picture as you now see it moves down the
    list; a hold that way selects; a hold towards the left of the picture
    goes back. LET GO shows along the bottom of the turned picture, the
    right way up. Settings > Jog direction swaps the two clicks and leaves
    the holds as they are. Turn the picture back afterwards.
19. Tap the ? beside MAIN MENU: the first paragraph tells of clicks, of LET
    GO and of letting go, and all of the page is above the BACK key. In
    Antenna Check the row reads MODE (TAP OR HOLD RIGHT), clear of its value
    in every mode.
20. From a computer whose console opens: `erase`, with your hands off the
    jog and the panel. The picture stands still for about three seconds,
    with no sweep and with jog and touch not read, and then carries on; the
    console answers `erased; nothing is saved until the unit is switched
    off and on` after that (note how long it took; if the picture stands
    still much longer, or the unit restarts, report that before trying
    anything else). The unit does not restart. Now pick another band with
    the arrows, change the theme and wait ten seconds; then switch off and
    on: it starts as new, on the first band and in the first theme, because
    nothing was written after the erase. Sent with the jog held, `erase`
    answers with an error and clears nothing.

Found in review of the above, and likewise run only in the simulator. Do
these four first:

21. After the restart that follows `flash`, with your hands off the jog
    until the menu shows: Settings > About names the build you sent (item
    12). If it does not, stop and say so.
22. The band Antenna Check names is the band it measured. In Antenna Check
    on a calibrated band press BAND and pick a band with no calibration
    (Calibrate opens), then go back twice (hold left twice, or the BACK key
    twice). Antenna Check opens under the new band's name and sweeps that
    band, with NO CAL at the top and BAND NOT CALIBRATED: never the earlier
    band's chart and figures under the new name. Do the same after finishing a
    calibration (BACK from its last screen, then BACK from the menu) and
    after opening a calibration step and leaving it with BACK: Antenna
    Check sweeps the band it names with that band's calibration, and the
    main menu still shows the calibrations that are saved (not NO CAL, not
    Calibrate NEEDED).
23. Nothing is saved with the jog held. Calibrate HF, and while LOAD is
    being measured (about five seconds) push the jog to a side and keep it
    there. When the measuring ends the keys turn into LET GO; keep holding:
    about two seconds later the screen says "Not saved" and "Measured, but
    the jog was held". Let go, press REDO, and measure the three parts with
    the jog left alone: "Calibrated", and still there after off and
    on. Once more with the jog held during LOAD, but let go as soon as LET
    GO shows: it is saved. Note how long one part takes to measure.
    The same rule holds for a setting: change the theme with a hold and
    push the jog again in the same instant, a few times, then switch off
    and on. A change made that way may come back as it was before (it is
    saved with the next change of any setting); if a setting is ever lost
    in ordinary use, say so.
24. Before every `flash`: `lv_flash.py --list` shows `04b4:0008` once, with
    no other analyzer plugged in (every NanoVNA V2 type unit shows that id).
    If it shows `2e3c:df11` the jog was to a side as the unit was switched
    on: send nothing, switch off, unplug USB and start again with the jog
    pushed straight in.

Then:

25. Tune Mode: press FREQ and type 20 kHz. The keypad says "Too low: 50 kHz
    or more" and the frequency stays as it was; 50 kHz is taken. Step the
    frequency quickly with the jog: "best" never shows the SWR of the
    frequency before. Time one update (0.57 s in the simulator).
26. Time these, which the simulator only assumes: from letting go on LET GO
    to the row opening; "Sweeping..." after a band change (one sweep, 4 to
    5 s worked out); `erase` (item 20).
27. USB and power. On battery with no cable, and on a charger, a power bank
    or a charge-only cable: watch for a blank screen at switch-on and for
    the picture standing still with the jog dead for more than a few
    seconds; unplugging should bring it back. A computer that sees the unit
    but never sets up its port sends it to the bootloader after 10 s (blank
    screen; AetherVNA's own rule, with no look at the jog): keep off the
    jog on such a port. Plug into the computer while a LET GO bar shows,
    and while a calibration part is being measured: the unit must not
    restart.
28. If the eraser file is ever sent: it erases as it starts, about four
    seconds, without asking the jog. Keep your hands off the jog from the
    moment the flasher says it is done until the screen says "Saved data
    erased", and photograph that screen.

With the Antenna Guide (a `-guide` file), check these as well. On a unit the
guide has calibrated and measured two antennas; the rest has not been gone
through:

29. At switch-on with no calibration saved, the highlight is on the first
    row, Antenna Guide, not on Calibrate; Calibrate says "none yet" and the
    status bar has no NO CAL cell on the main menu. The note under the list
    says "New here: open Antenna Guide". All ten rows and the two lines of
    the note are above the keys, and the note changes with the highlight.
30. The other nine rows open what they opened before, by the jog and by a
    tap. They are each one row lower: a tap lands on the row under the
    finger.
31. Antenna Guide opens by a hold to the right and by one tap. Inside it,
    a click moves the highlight, a hold to the right chooses, a hold to the
    left goes back; a tap highlights a row and a second tap chooses it.
    Nothing happens while the jog is still held: only after LET GO and
    letting go. A tap on a guide screen that has only just come up (for
    about 0.7 s after it is drawn) does nothing, so that two quick taps on
    one row do not also answer the next question: tap a row twice quickly,
    on several screens, and see that the guide goes one screen on, not two,
    and that an unhurried tap never feels ignored. The 0.7 s is a figure
    from the simulator, where a redraw takes 0.31 s.
32. What is this antenna > I have the three parts > PIN, loose nut > any
    shape leads to the guide's calibration. Time one part, and write down
    anything it stops with (`STOPPED G-nn`). With the SHORT still on for the
    LOAD it must say "That reads like a SHORT". After the empty port it goes
    on to the antenna. Switch off and on: the guide's first screen says
    "Calibrate again", so the calibration was kept, and Saved Results and
    Calibrate read as before. If the empty port leads to "Check the three
    parts" although nothing was on PORT 1, photograph it, then use Keep it
    all the same.
33. With the calibration made, measure in this order and photograph the
    graph and the screen after it: nothing on PORT 1 (NO CONTACT), the SHORT
    (READS AS A SHORT), the LOAD (READS AS A LOAD), then an antenna whose
    band you know. Compare its frequency with Antenna Check on that band. A
    step in the trace every 96 points, or noise above 3 GHz that makes dips
    of its own, is worth a photograph. While the guide is open the unit does
    not sweep in the background; after it, Antenna Check says Sweeping...
    until its own first sweep. A click, a hold or a tap stops a measurement
    at once.
34. The [?] in the status bar of a guide screen, and the row How to use,
    open the guide's help page; BACK returns to the screen it was opened
    from.
35. BACK leads to the screen before, whichever way it was reached: Tune an
    antenna > Start > Sealed stick > What is this antenna, then BACK twice,
    is What kind is it? again, and a kind chosen there goes on to the
    connector and then to Tune it for what?. From Set it up for real, BACK
    is the last question asked (the coil question, or the length with its
    figure as it was left).
36. On a unit with no band chosen yet, Antenna Check opens the band groups,
    and BACK from there returns to the Antenna Check row, not to the guide's
    row above it.

Do not try switching on with the jog held to one side: on this board that
starts the ROM loader, not DipStick (blank screen; switch off, unplug USB
and switch on with the hands off the jog, and send nothing to that loader).

Not for this unit, but changed by the same work: on an H4, V2_2 or
NanoVNA-F V2 the band edges read HI from an SWR of 1000, the lines made from
a reading are cut to their buffer, and `build_check` and `build_tune` use 8
to 24 bytes more stack. None of that has run on those units. An H4 owner
should run `dtstack` in Antenna Check and in Tune Mode before a release
that carries it.

## Licence and credits

GPL v3 or later. DipStick by HamRadioDude, on NanoVNA-D by DiSlord, from the
original NanoVNA by edy555. The hardware layer is AetherVNA, Copyright (C)
2026 the AetherSDR project. Not affiliated with Zeenko.
