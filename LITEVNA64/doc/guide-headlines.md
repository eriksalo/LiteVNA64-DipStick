# Antenna Guide: headlines, headings and stop codes

Every headline the Antenna Guide can show (the large line at the top of a result
screen), the heading of every screen that states something and asks nothing, and
every stop code, with the screen it is on and what it means in one sentence. The
simulator compares these tables with the firmware's own table, both ways: a
headline or heading without a row here, or a row here that the guide does not
show, fails `tools/sim/check_lv.sh`. The questions (`What shape is it?` and the
like) are not listed: their rows say what they mean.

The first column is the screen's name on the contact sheets
(`tools/sim/lv_sheets.py`). The second is the headline as the simulator draws it
with its made-up measurement: a frequency, a length or a percentage in it stands
for whatever was measured.

Two frequencies in a headline share one unit: `2.4 AND 5.5 GHz`,
`868 - 915 MHz`. When one is below 2 GHz and the other above, both are in whole
MHz: `915 AND 2440 MHz`.

## What is this antenna

| Screen | Headline | Meaning |
|---|---|---|
| `I7` | `915 MHz` | The frequency the antenna is tuned for; under TUNED FOR it is one frequency, a range (`868 - 915 MHz`) or two (`2.4 AND 5.5 GHz`). |
| `I7w` | `915 MHz` | Under WEAK DIP AT: the best frequency found, where still more than a tenth of the signal comes back. |
| `I8a` | `NO DIP FOUND` | Nearly all of the signal came back at every frequency; one more reading, with the antenna unscrewed, tells why. |
| `I8b` | `NO CONTACT` | The reading is the same with the antenna screwed on and off: a joint does not touch. |
| `I8c` | `NO DIP FOUND` | The antenna does connect, but it takes no frequency from 100 MHz to 6 GHz: broken, or made for another range. |
| `I8d` | `READS AS A SHORT` | The centre pin is joined to the metal shell at every frequency. |
| `I8e` | `NO CLEAR DIP` | The best spot is too shallow to call the antenna tuned for it. |
| `I8f` | `READS AS A LOAD` | Almost nothing comes back at any frequency: a dummy load, an attenuator or a very long thin cable. |
| `I8g` | `IT IS THE CABLE` | The curve goes up and down in even steps, which a length of cable does and an antenna does not. |
| `I8h` | `CALIBRATE AGAIN` | The reading cannot be right with the guide calibration in use, so the antenna was not judged. |
| `I8j` | `BELOW 100 MHz` | The dips are echoes of a main dip below 100 MHz, where the guide cannot look. |
| `I8k` | `NO SINGLE DIP` | Much of the signal is taken in near one frequency, but there is no dip there that a band could be read from. |

## Tune an antenna

| Screen | Headline | Meaning |
|---|---|---|
| `T6_cut` | `CUT 1.5 mm` | Cut this much off the tip, then measure again. |
| `T6_each_leg` | `EACH LEG 1.5 mm` | Shorten both legs of a dipole by this much each. |
| `T6_shorten` | `SHORTEN 4%` | A slide type is too long: slide it in by about this share of its length. |
| `T6_lengthen` | `LENGTHEN 4%` | A slide type is too short: slide it out by about this share of its length. |
| `T6_all_the_way_in` | `ALL THE WAY IN` | A slide type whose dip cannot be seen: make it as short as it goes, then lengthen it in the live view. |
| `T6_calibrate_again` | `CALIBRATE AGAIN` | The reading cannot be right with the guide calibration in use, so nothing is advised. |
| `T6_no_dip` | `NO DIP FOUND` | Nothing dips anywhere near the target. |
| `T6_not_steady` | `NOT STEADY` | Two readings one after the other differ, so nothing is advised until they agree. |
| `T6_third_mode` | `FAR TOO LONG` | The antenna is about three times too long: the dip near the target is its third mode. |
| `T6_too_long_to_see` | `TOO LONG TO SEE` | The antenna's main dip is below 100 MHz, where the guide cannot look. |
| `T6_wrong_way` | `WRONG WAY` | After the last change the dip moved away from the target. |
| `T6_did_not_move` | `DID NOT MOVE` | After the last cut the dip is where it was. |
| `T6_far_off_target` | `FAR OFF TARGET` | The dip is more than a quarter below the target: too far for small cuts. |
| `T6_on_target` | `ON TARGET` | The dip is at the target and the SWR there is GOOD. |
| `T6_right_length` | `RIGHT LENGTH` | The dip is at the target but the SWR stays high: no longer a matter of length. |
| `T6_too_short` | `TOO SHORT` | The dip is above the target: the antenna is already too short and must not be cut. |
| `T6_good_enough` | `GOOD ENOUGH` | The SWR at the target is 2 or less and the next cut would be smaller than a hand can make. |
| `T6_close_as_it_gets` | `CLOSE AS IT GETS` | The length is as near as cutting by hand allows, and the SWR is still high. |
| `T6_on_frequency` | `ON FREQUENCY` | The dip is at the target, measured through a cable: the guide stops there, as it cannot judge the SWR. |
| `T8_quiet` | `QUIET` | Holding the cable (or the tester) did not move the dip: it is not part of the antenna. |
| `T8_not_quiet` | `NOT QUIET` | Holding the cable moved the dip: the cable works as part of the antenna, so readings cannot be trusted. |
| `T8_cannot_tell` | `CANNOT TELL` | Both readings are too flat to compare. |
| `T8_no_steady_dip` | `NO STEADY DIP` | The test needs a dip that stays put, and there is none. |
| `T9` | `FINISHED` | The summary of a tuning run: target, dip, SWR, where it started and what was cut. |

## Screens that state something: their headings

| Screen | Heading | Meaning |
|---|---|---|
| `I0` | `You will need` | Before a unit's first guide calibration: the three parts, the time it takes, and how a row is chosen. |
| `I0_no_parts` | `The three parts` | What OPEN, SHORT and LOAD are, and that the guide cannot start without them. |
| `I1_hole_nut` | `It will not connect` | A reverse plug (RP-SMA): it screws on, but nothing touches in the middle, so it needs an adapter. |
| `I1_hole_thread` | `It needs a coupler` | The antenna ends in a socket, as PORT 1 does: a coupler with a pin at both ends joins the two. |
| `I1_pin_thread` | `It needs a reverse adapter` | A reverse socket (RP-SMA): it needs its own adapter, never a plain coupler. |
| `I1_other` | `Another connector` | Any other plug needs its own adapter to SMA male. |
| `I2_puck` | `Cannot test this one` | A puck on a thin cable nearly always has an amplifier in it, which hides the antenna: a reading would say nothing true. |
| `C_empty` | `Now nothing on PORT 1` | The last step of the calibration: a reading of the empty port. |
| `I3` | `Screw it on PORT 1` | Where the antenna goes on, with the two safety sentences. |
| `I8i` | `Check the three parts` | A calibration reading was unlike the part it should be of, so the calibration was not kept. |
| `T0` | `You will need` | What tuning needs, and the choice to start or to carry on a stored run. |
| `T1_sealed` | `Cannot be tuned` | A sealed stick or rubber stub has nothing to cut or slide. |
| `T1_board` | `Cannot be tuned` | A printed or chip antenna is tuned with small parts on its board, which the guide cannot do. |
| `T1_not_sure` | `How to tell` | How to tell the kinds of antenna apart. |
| `T4` | `Set it up for real` | The antenna must be where and how it will be used before it is measured. |
| `T8` | `Touch test` | Shows whether the cable works as part of the antenna; from a verdict it is `Grip test`, for the tester's case. |
| `X_guide_stopped` | `GUIDE STOPPED` | The guide found a fault in itself and shows no keys: switch the tester off and on. |
| `X_usb` | `Cannot measure now` | A computer was seen on the USB socket but has not set the link up; the tester can restart by itself in that state, so the guide does not measure. |
| `X_battery` | `Battery too low` | The battery is too low for what was asked; nothing was changed. |
| `X_not_yet` | `Not in this build yet` | A part of the guide that this build does not have. Nothing was measured. |

## When the guide stops itself

`STOPPED G-nn` is a result screen with BACK, which leads to where the
measurement was started: nothing else was changed and it can be tried again. `GUIDE STOPPED` has no keys: the tester is
switched off and on. In the firmware only `G-04` can come up so far, because nothing
in it measures yet: the measurement job that the other codes belong to is written, and
runs in the PC simulator only (`LITEVNA64/guide_port.c`).

| Screen | Headline | Meaning |
|---|---|---|
| `X_stopped` | `STOPPED G-01` | The screen for the codes below that are on `X_stopped`; the number in it is the code. |
| `X_stopped` | `G-01` | A step took longer than its time limit. |
| `X_stopped` | `G-02` | A write to the guide's own flash area failed or did not read back. |
| `X_stopped` | `G-03` | A check of the guide's own arithmetic on a known figure failed. |
| `X_guide_stopped` | `G-04` | The guard word in the stack frame of a guide function was found changed. |
| `X_guide_stopped` | `G-05` | Something the code takes for granted did not hold. |
| `X_stopped` | `G-06` | Too many points gave no reading: more than three in a row, or more than one in ten. |
| `X_stopped` | `G-07` | The measurement needs a part of the guide that is not built yet. |
