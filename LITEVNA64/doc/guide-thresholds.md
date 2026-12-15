# Antenna Guide: the thresholds and the band table

Every number that decides an outcome of the guide's maths is a row of one table,
`vna_modules/dt_guide_tab.h`, and is written nowhere else. The maths
(`vna_modules/dt_guide_math.c`), the PC harness (`tools/sim/gm_test.c`) and this
document all read that table. The two tables below are printed from it:

    tools/sim/gm_test --print-doc

and the harness, which `tools/sim/check_lv.sh` runs, fails when a row here is
missing, is there twice, or differs from the table in any character. So: change
a value in `dt_guide_tab.h`, print the tables again, paste them here.

**Nothing in this document has been measured on a unit.** The guide of
V0.2-m1 decides with these values, on the unit as in the simulator. Each
value is a starting value until the milestone named beside it has set it from
bench data.

## Where a value comes from

| Word | Meaning |
|---|---|
| plan | `antenna-guide-plan.md` gives the value, in the section named |
| physics | it follows from physics, or from the hardware as read in `aether/`, as said |
| notes | the working notes behind the plan give it; it has not been tried |
| guess | a starting value chosen here, to be set from bench data in the milestone named (M2 to M5) |

A milestone after another word ("notes; M3") says where the value is to be
checked. A value from the plan is changed in the plan first.

## Units

Frequencies are whole kHz. A level is "how far down": the return loss in
0.01 dB, so 1000 is 10 dB and a larger number is a better match. "Size" is the
size of the reflection, 0 to 1 (1: all of it comes back). SWR is held times 100.
Lengths are in 0.1 mm where the unit says so. A "ratio" is a plain number, a
part of whatever its row names. Values are shown to six figures; the table
holds single-precision numbers, so 0.9 here is the nearest such number to 0.9.

## The thresholds

| Name | Value | Unit | What it decides | Where the value comes from |
|---|---|---|---|---|
| `z0_ohm` | 50 | ohm | The reference of the guide's calibration and of every figure it shows. | plan D5; the LOAD of the kit |
| `split_khz` | 3000000 | kHz | Below it and from it up the guide judges differently: open-like, over-unity, the confidence word, the merging of strong and moderate dips. | plan D1, D4 |
| `swr_good_x100` | 150 | SWR x 100 | SWR up to this is GOOD; at the target it is ON TARGET. | plan D5, D7 |
| `swr_ok_x100` | 200 | SWR x 100 | SWR up to this is OK, above it HIGH; the level of the 2:1 width; at the target, above it the SWR is 'stuck high'. | plan D5, D6, D7 |
| `swr_floor_x100` | 120 | SWR x 100 | A better SWR than this is shown as 'SWR 1.2 or better'. | plan D5 |
| `pct_floor` | 1 | % | Less coming back than this is shown as 'under 1% bounces back'. | plan D5 |
| `cal_distinct_min` | 0.25 | ratio | A point of the calibration is used only if OPEN, SHORT and LOAD read this far apart there: the smallest of their three distances against the larger of OPEN-LOAD and SHORT-LOAD. | guess, M2 |
| `wp_top_khz` | 1500000 | kHz | Wrong-part check: only points below this vote. | plan D2 |
| `wp_sum_ratio` | 0.9 | ratio | Wrong-part check after SHORT: |O+S| up to this much of |O-S| is not clearly wrong. | notes: dt_cal_check of the existing wizard, from H4 units to 1 GHz; M2 |
| `wp_same_ratio` | 2 | ratio | Wrong-part check after SHORT: sizes within this factor and pointing the same way are the same part twice. | notes: dt_cal_check; M2 |
| `wp_near` | 0.25 | ratio | Wrong-part check after LOAD: closer than this part of the way from OPEN to SHORT is that part again. | notes: dt_cal_check; M2 |
| `wp_pair` | 0.4 | ratio | Wrong-part check after LOAD: |O+S| up to this much of |O-S| means OPEN and SHORT were a clear pair. | notes: dt_cal_check; M2 |
| `empty_top_khz` | 1500000 | kHz | Empty-port check: only points below this say which way the reading points. | guess, M2 (the bare port is not the OPEN of the kit: its plane differs) |
| `empty_cos_min` | 0.7 | cosine | Empty-port check: pointing within this of +1 reads as open, of -1 as OPEN and SHORT swapped. | guess, M2 |
| `offgrid_max` | 0.02 | ratio | Off-grid self-test: a reading half-way between two grid points may differ this much from their mean, as a part of |OPEN-SHORT|. | guess, M2 |
| `agree_rel` | 0.02 | ratio | Two captures of one point agree if they differ by no more than this part of their size. | notes; M2 |
| `agree_floor` | 0.05 | ratio | ... and for a small reading, by no more than that part of this much of a full reflection (a full reflection reads half of |OPEN-SHORT|; while those two are not stored, what is read is itself one). | notes; M2 |
| `outlier_min` | 0.08 | ratio | A point this far from both its neighbours, as a part of a full reflection, may be an outlier (it is then measured again). | notes; M2 |
| `outlier_skip` | 0.5 | ratio | ... if its neighbours are closer to each other than this part of the smaller of those two distances. | notes; M2 |
| `over_unity_lo` | 1.2 | size | Calibrate again: a reflection larger than this below 3 GHz cannot be. | plan D4 (above the 1.16 a kit can do, section 8); set in M2 |
| `over_unity_hi` | 1.25 | size | The same from 3 GHz up. That zone alone never decides: it only marks the reading as rough there. | plan D4; set in M2 |
| `over_unity_pct` | 3 | % | Calibrate again needs this share of the points of one zone over the limit. | plan D4 |
| `over_unity_min_points` | 2 | points | ... and never fewer points than this: one point never decides. | plan D4 |
| `zone_1_khz` | 187500 | kHz | End of the first zone of the over-unity test (the zones are the stretches between the frequencies where the hardware changes its divider). | physics: aether/vna.c, plan D2 |
| `zone_2_khz` | 375000 | kHz | End of the second zone. | physics: aether/vna.c, plan D2 |
| `zone_3_khz` | 750000 | kHz | End of the third zone. | physics: aether/vna.c, plan D2 |
| `zone_4_khz` | 1500000 | kHz | End of the fourth zone. The fifth ends at split_khz; the top zone is all above that. | physics: aether/vna.c, plan D2 |
| `dip_min_cdb` | 400 | 0.01 dB | A dip is a candidate from this depth. | plan D4 |
| `dip_prom_cdb` | 300 | 0.01 dB | ... if it stands this far out of the curve on both sides. | plan D4 |
| `dip_window` | 1.25 | ratio | How far to each side, as a frequency ratio, the curve is searched for that. | notes (base design: 25 %); M3 |
| `dip_fit_cdb` | 100 | 0.01 dB | The centre of a dip is fitted through all points within this of its deepest one. A dip where the trace ends has its bottom in sight only if the curve has come back up by this much before the end. | plan D4; the rule for the end of the trace is new here, M3 |
| `fit_gap_min` | 0.25 | ratio | A point closer to the last one taken than this part of the widest step nearby is left out of that fit (beside each frequency where the hardware changes something the grid has points close together, which would pin the centre there). | guess, M3; the grid is plan D2 |
| `fit_gap_reach` | 3 | steps | ... 'nearby' being this many steps to each side of the deepest point. | guess, M3 |
| `dip_cap_cdb` | 4000 | 0.01 dB | Deeper than this counts as this deep: below it the reading is noise. | notes; M2 |
| `dip_moderate_cdb` | 600 | 0.01 dB | From this depth a dip is moderate (a verdict), below it weak. | plan D4 |
| `main_rel_cdb` | 1000 | 0.01 dB | The dip named is the lowest of those a verdict can be about, unless the deepest is deeper than it by more than this. | guess, after a 915 MHz stick on a unit: 6.9 dB at 820 MHz, 12.7 dB at 3584 MHz; M4 |
| `dip_strong_cdb` | 1000 | 0.01 dB | From this depth a dip is strong. Only a strong dip has echoes. | plan D4 |
| `closeup_shift` | 0.006 | ratio | A close-up confirms a dip if its centre is within this of the survey's. | notes; M3 |
| `closeup_drop_cdb` | 300 | 0.01 dB | ... and it is no shallower than the survey's by more than this. | notes; M3 |
| `tol_read` | 0.003 | ratio | The reading tolerance of a dip's frequency: two readings this close agree; a dip this close to the target is on it; a dip more than this above the target is too short. | plan D7 |
| `steady_width` | 0.05 | ratio | Two readings also agree within this part of the dip's 2:1 width, if that is more. | plan D7 |
| `steady_rho` | 0.03 | size | ... but never if the reflection at the dip differs by more than this. | plan D7 |
| `echo_tol` | 0.07 | ratio | A dip within this of 3, 5, 7 ... times the lowest strong dip is its echo; a next dip within this of 5/3 times the one followed marks a 3/4-wave mode. | plan D4, D7 |
| `echo_first` | 3 | times | The first multiple of the lowest strong dip that is an echo; then every second one after it (a straight wire also works at 3, 5, 7 ... times its frequency). | physics; plan D4 |
| `echo_last` | 9 | times | The last multiple for which echo_tol is taken as a part of the multiple. Higher up those stretches would run together and every dip would be an echo: there a dip is an echo only among evenly spaced dips of one antenna, and no further from an odd multiple than it may be at this one. | guess, M3 (the plan gives no end) |
| `pair_lo_a_khz` | 136000 | kHz | Never an echo: a dip in pair_hi with the lowest strong dip in pair_lo (the 2 m and 70 cm pair of a handheld radio's antenna). Start of pair_lo. | plan D4; edges from the notes |
| `pair_lo_b_khz` | 174000 | kHz | End of pair_lo. | plan D4; edges from the notes |
| `pair_hi_a_khz` | 400000 | kHz | Start of pair_hi. | plan D4; edges from the notes |
| `pair_hi_b_khz` | 480000 | kHz | End of pair_hi. | plan D4; edges from the notes |
| `pair_window_khz` | 400000 | kHz | Never an echo either: a dip in the band that makes a pair with the lowest strong dip's band (mobile phones, low and high), if its 2:1 width is at least this. A whip's echo is narrower. | plan D4 names the exception; the width is from the notes, M3 |
| `comb_min_dips` | 3 | dips | 'Main dip below 100 MHz' needs this many evenly spaced dips. | guess, M3 |
| `comb_at_below` | 1.5 | ratio | ... with the lowest at this many times their spacing (the echoes at 3, 5, 7 times of a main dip that is out of sight), | physics; plan D4 |
| `comb_below_most` | 3 | echoes | ... or at one or two spacings more, up to this many places in all, if the echo below the lowest dip would itself be below 100 MHz (a main dip below 33 MHz has its echo at 3 times out of sight too). | physics; the count is a guess, M3 |
| `comb_at_antenna` | 0.5 | ratio | ... while the lowest at this many times their spacing is one antenna and its echoes. | physics; plan D4 |
| `comb_ratio_tol` | 0.1 | ratio | How near the lowest must be to either, as a part of comb_at_antenna or of comb_at_below times the spacing. | guess, M3 |
| `even_cv` | 0.2 | ratio | Dips are evenly spaced if their spacings scatter by less than this (standard deviation over mean). | notes; M3 |
| `even_span` | 8 | dips | ... judged on this many of the lowest dips that are not at an edge (low down the points lie closest together against any spacing; high up a long cable's ripple is finer than the points). | guess, M3 |
| `ripple_min_dips` | 4 | dips | 'It is the cable' needs this many evenly spaced dips, | notes; M3 |
| `ripple_depth_cdb` | 600 | 0.01 dB | ... all within this of one another in depth, | notes; M3 |
| `ripple_spacing_khz` | 150000 | kHz | ... and closer together than this, unless the shape answer was 'on a cable'. | plan D4; value from the stress test, M3 |
| `open_cdb_lo` | 200 | 0.01 dB | Open-like: less than this far down | plan D4 |
| `open_pct_lo` | 97 | % | ... at this share of the points below 3 GHz, | plan D4 |
| `open_cdb_hi` | 300 | 0.01 dB | ... and less than this far down | plan D4 |
| `open_pct_hi` | 95 | % | ... at this share of the points from 3 GHz up, and no dip candidate. | plan D4 |
| `short_top_khz` | 375000 | kHz | Reads as a short: judged on the points below this, | notes (base design); M2 |
| `short_cos` | 0.5 | cosine | ... whose mean must point within this of -1, | notes (base design: beyond 120 degrees); M2 |
| `short_pct` | 80 | % | ... and this share of them, each on its own, too (a length of cable open at its far end points at -1 on the average, but not at most points). | guess, M2 |
| `absorb_cdb` | 1000 | 0.01 dB | Reads as a load: this far down or more | notes; M3 |
| `absorb_pct` | 60 | % | ... at this share of all points. | notes; M3 |
| `same_top_khz` | 1500000 | kHz | No contact: the reading is compared with the antenna-off or the empty-port reading on the points below this. | guess, M2 |
| `same_diff` | 0.15 | size | ... a point is the same if the two differ by no more than this, | guess, M2 |
| `same_pct` | 75 | % | ... and the readings are the same if this share of the points is. | guess, M2 |
| `dip_wide_ratio` | 2 | ratio | A dip whose 2:1 width reaches this far, top over bottom, is no dip to name: it is a slope or a match over a wide range (a long thin cable, a wide-band antenna). No verdict is made on it, and no band counts as wholly inside it. | guess, M4 |
| `score_window` | 60 | points | Measurement score of a family whose whole band lies inside the dip's 2:1 width. | notes (d_rf_detail); M4 |
| `score_centre` | 45 | points | ... whose band holds the dip's centre. | notes; M4 |
| `score_near` | 30 | points | ... whose nearer band edge is within near_rel of the centre. | notes; M4 |
| `score_far` | 15 | points | ... within far_rel. | notes; M4 |
| `near_rel` | 0.03 | ratio | See score_near. | notes; M4 |
| `far_rel` | 0.06 | ratio | See score_far. | notes; M4 |
| `score_ground` | 25 | points | ... of a family whose antennas need a ground, with the centre up to ground_rel above the band (it reads high off its radio). | notes; M4 |
| `ground_rel` | 0.1 | ratio | See score_ground. | notes; M4 |
| `mult_moderate_pct` | 75 | % | A moderate dip scores this part (below 3 GHz; from there up moderate counts as strong). | notes; plan D1 for the merging; M4 |
| `mult_weak_pct` | 40 | % | A weak dip scores this part. | notes; M4 |
| `score_composite` | 10 | points | Added when the family's partner band has a dip too. | notes; M4 |
| `score_meas_max` | 60 | points | The most a measurement scores. | plan D4 |
| `prior_length` | 15 | points | A length that fits adds this, one that does not takes it off. | plan D4 |
| `prior_shape_hi` | 10 | points | A shape typical of the family adds this. | plan D4 |
| `prior_shape_lo` | 5 | points | A shape common in the family adds this. | plan D4 (0 to 10); M4 |
| `list_min` | 15 | points | A family is listed only with this measurement score or more. | plan D4 |
| `very_total` | 75 | points | VERY LIKELY needs this total, | plan D4 |
| `very_lead` | 15 | points | ... this lead over the next family, | plan D4 |
| `very_meas` | 45 | points | ... and this measurement score. | plan D4 |
| `likely_total` | 55 | points | LIKELY needs this total, and a clue that is not the frequency. | plan D4 |
| `also_within` | 25 | points | 'Could also be' names the family with the most points after the first, if it is within this of the first. | notes; M4 |
| `uhf_lo_khz` | 440000 | kHz | A dip from here | plan D4 |
| `uhf_hi_khz` | 480000 | kHz | ... to here lists 70 cm first, then the region's own radio service. | plan D4 |
| `wifi5_lo_khz` | 5000000 | kHz | 'No dip seen from 5 to 6 GHz' is said of a 2.4 GHz verdict with no dip from here | plan D5 |
| `wifi5_hi_khz` | 6000000 | kHz | ... to here, if the survey went that far. | plan D5 |
| `tune_lo_khz` | 100000 | kHz | The lowest target, and the lowest frequency the guide looks at. | plan D1 |
| `tune_hi_khz` | 3000000 | kHz | The highest target. | plan D1, D7 |
| `find_lo` | 0.6 | ratio | The find window begins at this times the target (never below tune_lo). | plan D7 |
| `find_hi` | 1.4 | ratio | ... and ends at this times the target (never above tune_hi). | plan D7 |
| `third_reach` | 5.5 | ratio | The look further down goes to the target divided by this. | plan D7 |
| `third_min_khz` | 300000 | kHz | From this target up a dip at a third of the one followed can be seen. | plan D7 |
| `fifth_min_khz` | 500000 | kHz | From this target up one at a fifth. | plan D7 |
| `third_mult` | 3 | times | 'About 3 times too long': the dip followed is this many times a deeper-lying one, | physics; plan D7 |
| `fifth_mult` | 5 | times | ... or this many times. | physics; plan D7 |
| `mode_ratio` | 1.66667 | ratio | TOO LONG TO SEE: the next dip up is this many times the one followed (5/3: the 5/4-wave mode over the 3/4-wave mode). Tested for a target below third_min_khz, and whenever a third of the dip followed is below tune_lo_khz. The other way up too: a comparable dip further down at one over this of the dip followed, if a fifth of the dip followed is below tune_lo_khz. | physics; plan D7 |
| `third_rel_cdb` | 600 | 0.01 dB | Such a dip counts if it is no shallower than the one followed by more than this, | guess, M5 (the plan says 'comparable') |
| `third_abs_cdb` | 600 | 0.01 dB | ... or if it is this deep whatever the one followed reads (the main dip of a wire is a real dip, and its third mode can be far deeper). | guess, M5 |
| `wire_mm_mhz` | 71250 | mm MHz | Length of a plain quarter-wave wire times its frequency: cut = this / dip - this / target. | plan D7 |
| `cut_first` | 0.6 | ratio | The advice is this part of what is reckoned, | plan D7 |
| `cut_learned` | 0.8 | ratio | ... or, for plain wire and two legs, this part once the wire's own figure has been learned. An antenna with a coil stays at cut_first. | plan D7; that a coil stays at cut_first is decided here |
| `cut_round_mm10` | 5 | 0.1 mm | A cut is rounded down to a multiple of this. | plan D7 |
| `min_step_lo_mm10` | 10 | 0.1 mm | The smallest cut advised, for a target below min_step_khz. | plan D7 |
| `min_step_hi_mm10` | 5 | 0.1 mm | The smallest cut advised from there up. | plan D7 |
| `min_step_khz` | 1000000 | kHz | See min_step_lo_mm10. | plan D7 |
| `tol_cut_mm10` | 5 | 0.1 mm | The cutting tolerance: how exactly a person cuts. | guess, M5 (the plan names it without a figure) |
| `learn_shift_x` | 10 | times | The learned figure counts once the dip has moved this many reading tolerances in all, | plan D7 |
| `learn_cut_x` | 5 | times | ... and this many cutting tolerances have been cut in all. | plan D7 |
| `plaus_lo_plain` | 0.7 | ratio | After a cut of plain wire or two legs the dip must have moved at least this part of what was predicted (else DID NOT MOVE). | plan D7 |
| `plaus_lo_loaded` | 0.4 | ratio | The same for an antenna with a coil; and what its learned figure reckons is never taken to be more than the entered-length estimate divided by this. | plan D7 |
| `plaus_hi` | 2.5 | ratio | ... and at most this many times what was predicted (else the learned figure is dropped and nothing is advised). | plan D7 |
| `far_off` | 0.25 | ratio | FAR OFF TARGET: the dip is more than this part below the target. | plan D7 |
| `slide_round_pct10` | 5 | 0.1 % | SHORTEN and LENGTHEN are rounded down to a multiple of this. | guess, M5 |
| `slide_min_pct10` | 5 | 0.1 % | ... and a move smaller than this is not advised. | guess, M5 |
| `touch_shift` | 0.01 | ratio | Touch and grip test: NOT QUIET if the dip moved by more than this, | notes; M5 |
| `touch_swr_x100` | 30 | SWR x 100 | ... or the SWR at the target changed by more than this. | notes; M5 |
| `cut_max_part` | 0.9 | ratio | A confirmed cut of this part of the element or more is refused as impossible: nothing is reckoned from it. | arithmetic safety, not from the plan |
| `len_min_mm` | 10 | mm | The shortest length that can be entered for an antenna with a coil. | plan D7 (steps of 10 mm and 1 mm) |
| `len_max_mm` | 3000 | mm | The longest. | guess, M5 |

## The bands and families

One row for each band the verdict can name. The first twenty are the rows whose
names the guide's screens already hold (`gd_families` in `vna_modules/dt_guide.c`,
same order: the harness checks it); row 20 is new and is shown by nothing yet.

- **Edges**: the band, and a second stretch where there is one. **In Region 1**:
  the narrower band that applies there.
- **Regions**: where the band is in use (1, 2, 3: the ITU regions the guide asks
  for). A band not used in the chosen region is still listed if the dip is
  there, with one line more ("another region's band"); it never disappears.
- **Marks**: `ground`: its antennas need a ground, and read high off their
  radio (see `score_ground`); `75 ohm`: made for 75 ohm, never more than LIKELY;
  `uhf-first`: listed first for a dip from `uhf_lo_khz` to `uhf_hi_khz`;
  `service`: the region's own radio service, listed after 70 cm there;
  `foreign-line`: gets the extra line when it is not the region's band;
  `wifi24`: the row that 'No dip seen from 5 to 6 GHz' is said of.
- **Pair with**: the row whose band, with a dip of its own, makes this a
  two-band antenna (`score_composite`).
- **Length fits / does not**: the lengths that add `prior_length` and the ones
  that take it off.
- **Connector points**: added for the answer to "which connector", in the order
  pin and nut, hole and nut, hole and thread, pin and thread, other.
- **Shapes typical / common**: add `prior_shape_hi` and `prior_shape_lo`.

| # | Band | Use | Edges, kHz | In Region 1 | Regions | Marks | Pair with | Length fits / does not | Connector points | Shapes typical / common | Where it comes from |
|---|---|---|---|---|---|---|---|---|---|---|---|
| 0 | `118-137 MHz` | aircraft radio | 118000-137000 | - | 123 | ground | - | 20-50 cm, over 50 cm / under 8 cm | 3, -8, 15, 0, 10 | - / stub, whip | notes; edges are the band's |
| 1 | `144-148 MHz` | 2 m ham radio | 144000-148000 | 144000-146000 | 123 | ground | 5 | 8-20 cm, 20-50 cm, over 50 cm / under 8 cm | 3, -8, 15, 0, 10 | stub / whip, coil, magnet whip | notes; Region 1 ends at 146 MHz |
| 2 | `150-162 MHz` | business, marine and weather radio | 150000-162550 | - | 123 | ground | - | 8-20 cm, 20-50 cm, over 50 cm / under 8 cm | 3, -8, 15, 0, 10 | stub / whip, coil, magnet whip | plan D4 (to 162.55 MHz) |
| 3 | `174-240 MHz` | DAB radio, VHF TV, for 75 ohm | 174000-240000 | - | 123 | 75 ohm | - | 20-50 cm, over 50 cm / under 8 cm | 0, 0, 0, 0, 10 | - / whip | plan D4 (new row, 75 ohm, never more than LIKELY) |
| 4 | `222 MHz` | 1.25 m ham radio | 222000-225000 | - | 2 | ground | - | 8-20 cm, 20-50 cm / under 8 cm | 3, -8, 15, 0, 10 | stub / whip | notes; Region 2 only |
| 5 | `430-450 MHz` | 70 cm ham radio | 420000-450000 | 430000-440000 | 123 | ground uhf-first | 1 | 8-20 cm, 20-50 cm / - | 3, -8, 15, 0, 10 | stub / whip, magnet whip | notes; Region 1 is 430-440 MHz |
| 6 | `433 MHz` | LoRa, remote controls, sensors | 433050-434790 | - | 123 | - | - | under 8 cm, 8-20 cm, 20-50 cm / over 50 cm | 8, 0, 0, 0, 0 | coil / stub, whip | notes |
| 7 | `446 MHz` | PMR446 walkie-talkies | 446000-446200 | - | 1 | ground service | - | under 8 cm, 8-20 cm / over 50 cm | 3, -8, 15, 0, 10 | stub / - | notes; plan D4 for its place in Region 1 |
| 8 | `462-467 MHz` | GMRS and FRS radios | 462550-467725 | - | 2 | ground service | - | under 8 cm, 8-20 cm / - | 3, -8, 15, 0, 10 | stub / whip, magnet whip | notes; plan D4 for its place in Region 2 |
| 9 | `470-694 MHz` | TV, for 75 ohm | 470000-694000 | - | 123 | 75 ohm | - | 8-20 cm, 20-50 cm, over 50 cm / under 8 cm | 0, 0, 0, 0, 10 | - / whip | notes (75 ohm, never more than LIKELY) |
| 10 | `617-960 MHz` | mobile phones, low bands | 617000-960000 | - | 123 | - | 16 | under 8 cm, 8-20 cm / over 50 cm | 10, -5, 0, 0, 0 | blade / magnet whip | notes |
| 11 | `868 MHz` | LoRa, Meshtastic, sensors | 863000-870000 | - | 1 | foreign-line | - | under 8 cm, 8-20 cm / - | 5, 3, 0, 0, 0 | - / stick, coil | notes; plan D4 for the region |
| 12 | `915 MHz` | LoRa, Meshtastic | 902000-928000 | - | 23 | foreign-line | - | under 8 cm, 8-20 cm / - | 5, 3, 0, 0, 0 | - / stick, coil | notes; plan D4 for the region |
| 13 | `978 and 1090 MHz` | aircraft tracking (ADS-B) | 1085000-1095000, 977000-979000 | - | 123 | - | - | under 8 cm, 8-20 cm / - | 5, 0, 0, 0, 0 | - / whip, magnet whip | notes |
| 14 | `1.2 GHz` | 23 cm ham radio, GPS L2 and L5 | 1164000-1300000 | - | 123 | - | - | under 8 cm, 8-20 cm / over 50 cm | 10, -5, 0, 0, 0 | - / - | notes |
| 15 | `1575 MHz` | GPS and other satellite positioning | 1559000-1610000 | - | 123 | - | - | under 8 cm / 20-50 cm, over 50 cm | 10, -5, 0, 0, 0 | - / dome | notes |
| 16 | `1.7-2.7 GHz` | mobile phones, high bands | 1710000-2690000 | - | 123 | - | 10 | under 8 cm, 8-20 cm / over 50 cm | 10, -5, 0, 0, 0 | blade / magnet whip | notes |
| 17 | `2.4 GHz` | WiFi, Bluetooth | 2400000-2483500 | - | 123 | wifi24 | 19 | under 8 cm, 8-20 cm / over 50 cm | 0, 15, -10, 5, 0 | - / stick, blade | notes |
| 18 | `3.5 GHz` | 5G, CBRS | 3300000-4200000 | - | 123 | - | - | under 8 cm, 8-20 cm / over 50 cm | 5, 0, 0, 0, 0 | - / blade | plan D4 (3300-4200 MHz) |
| 19 | `5 GHz` | WiFi, video links | 5150000-5945000 | - | 123 | - | 17 | under 8 cm, 8-20 cm / 20-50 cm, over 50 cm | 0, 15, -10, 5, 0 | dome / stick, blade | notes (WiFi 5150-5850 and video links 5645-5945 as one row) |
| 20 | `477 MHz` | UHF CB radio | 476400-477420 | - | 3 | ground service | - | under 8 cm, 8-20 cm / - | 3, -8, 15, 0, 10 | stub / whip, magnet whip | plan D4 names it as Region 3's service; the row and its edges are new here |

## What was decided here, where the plan leaves it open

Each of these is a choice made while writing the maths. The plan wins where it
speaks; these fill what it does not say. Where two readings of the plan were
possible, the one that tells a person less, or has them cut less, was taken.

Calibration and correction
- A point is corrected straight from the three stored readings of OPEN, SHORT
  and LOAD: nothing more need be stored, and the three standards come back as
  exactly +1, -1 and 0. The three error terms can be worked out as well
  (`gm_cal_terms`); the harness holds the two ways to each other.
- A point where the three readings lie too close together (`cal_distinct_min`)
  is refused, not guessed.
- A raw reading has a scale of its own, which only the unit knows. So "two
  captures agree" and "an outlier" are judged as parts of what a full
  reflection reads at that point: half of |OPEN - SHORT| where those two are
  stored, and the reading's own size while they are not (during the OPEN and
  SHORT steps what is read is itself a full reflection).
- The zones of the over-unity test are the stretches between the frequencies
  where the hardware changes its divider: a calibration that has drifted goes
  wrong one such stretch at a time. The zone from 3 GHz up only marks the
  reading as rough; it never sends anyone back to calibrate (plan D4: the kit
  alone can do 1.16 there).
- A figure is shown against 50 ohm unless the caller names another reference
  (the 75 ohm rows); the calibration itself is always against the LOAD. A
  reflection far too large to be one reads as 10,000, and one too large to
  square is refused, whatever the reference.
- The empty-port check judges the direction of the reading below
  `empty_top_khz` only: higher up the bare port's own length turns it.
- The checks that compare whole readings (reads as a short, the same reading
  as before, the empty port) refuse fewer than four points to judge by. That
  is a limit on what they accept, not a threshold: with the survey's grid
  there are always more.

Finding dips
- A dip where the trace ends is an edge dip only if its bottom is not in
  sight: the curve has not come up again by `dip_fit_cdb` before the trace
  ends. It is counted and listed, and never the dip a verdict is made on. A
  dip whose bottom is in sight is a dip like any other, though its far side
  is missing: a 5.8 GHz antenna must not go unnamed for being near 6 GHz.
- The centre is the top of a parabola through all points within
  `dip_fit_cdb` of the bottom, by least squares. Where the grid has points
  close together (it has two beside each frequency where the hardware changes
  something) only one of them is taken (`fit_gap_min`, `fit_gap_reach`), or
  the centre would hang on them. With fewer than three points that near the
  bottom, the centre comes from a curve through the deepest point and its two
  neighbours. A centre is never put outside the points it was fitted through.
  The edges of the 2:1 width are found between points on the size of the
  reflection.
- Echoes are counted from the lowest strong dip that is not at an edge. Up to
  `echo_last` times that dip, a dip within `echo_tol` of an odd multiple is
  an echo, as the plan says. Higher up those stretches run together and every
  dip would be an echo, so there a dip is one only if the dips are the evenly
  spaced dips of one antenna, and it is no further from the multiple than a
  dip at `echo_last` times may be.
- The mobile-phone exception to the echo rule needs the upper dip to be at
  least `pair_window_khz` wide (notes: a real high-band antenna is; a whip's
  third mode is not). The 2 m and 70 cm exception has no such condition (plan).
  A dip kept by either exception is named in the heading and is never the dip
  the verdict is made on.
- Even spacing (a comb, a cable's ripple) is judged on the lowest `even_span`
  dips: the survey's points lie closest together there against any spacing.
  It takes two spacings at least: one spacing cannot be even or uneven.
- 'Main dip below 100 MHz' is said only if the main dip the spacing points to
  would in fact lie below `tune_lo_khz`. The lowest dip in sight is then the
  echo at 3 times the main dip (one and a half spacings up) or, if that echo
  would itself be below the trace, the next or the one after
  (`comb_below_most` places in all). That covers main dips down to about
  14 MHz. Two dips at 5/3 of each other and nothing else are not taken as
  evidence of it: two dips do not make an even spacing.
- A cable's ripple also needs the dips alike in depth (`ripple_depth_cdb`,
  from the notes), so that a whip's comb is not taken for a cable.

Identifying
- The order is the plan's (D4 step 3): calibrate again, main dip below
  100 MHz, all comes back (short, no contact, open), reads as a load, the
  cable, a dip, a weak dip, no clear dip. The first that holds is the outcome.
- One outcome more than the plan names, the last in the order: the best spot
  is `dip_min_cdb` down or more, yet there is no dip to name
  (`GM_ID_DEEP_NO_DIP`). A long thin cable open at its end and an antenna
  matched over more than an octave read so. 'NO CLEAR DIP' would say that
  most of the signal comes back, which is not true of them. No screen says
  this yet: M4 writes it.
- A dip whose 2:1 width reaches `dip_wide_ratio` from bottom to top is no dip
  to name. No verdict is made on it, and no band counts as wholly inside it
  (a slope 2 GHz wide would otherwise hold every band there is).
- 'Reads as a short' needs the reading to point at -1 below `short_top_khz`
  on the average (`short_cos`) and at `short_pct` of the points each on its
  own. A length of cable open at its far end does the first, not the second.
- 'No contact' compares the reading with the one taken with the antenna off,
  or with the stored empty port when no adapter is on, at every eighth point
  below `same_top_khz`.
- 477 MHz UHF CB is a row of its own (row 20), since the plan names it as
  Region 3's radio service and the first twenty rows have none.
- For a dip from `uhf_lo_khz` to `uhf_hi_khz` the region's own service comes
  second whatever its points, as the plan says; it must still be listed
  (`list_min`).
- No confidence word when another family has as many points as the first, or
  more, unless the region tells the two apart (a band at home in the chosen
  region stands before one that is not). The list's own order never earns a
  word.
- 'Could also be' names the family with the most points after the first,
  wherever it stands in the list, if it is within `also_within` of the first.
- Never more than LIKELY: a band made for 75 ohm, a dip from 3 GHz up, and a
  two-band antenna whose other dip is from 3 GHz up (2.4 with 5 GHz). The
  reading is rough up there, and the pair's points lean on that dip.
- A plug with a hole and a nut (RP-SMA) measured with its adapter left off
  makes no contact with the port's own hole: whatever is read then gets no
  confidence word, and the result carries a flag for a reminder
  (`GM_G_NO_ADAPTER`). M4 writes the reminder.

Tuning
- The order is the plan's (D7). Where the plan is silent: 'all the way in'
  comes right after 'the calibration is rough'; a dip that moved more than
  `plaus_hi` times what the cut could do is shown as NOT STEADY and the
  antenna's own figure is dropped; on frequency with an SWR between
  `swr_good_x100` and `swr_ok_x100` is GOOD ENOUGH; the touch test's NOT QUIET
  is an outcome of its own, just before an advice to cut.
- The second reading is a close-up of its own. If it shows no dip, the outcome
  is NOT STEADY.
- A third or fifth mode counts as 'comparable' if the lower dip is
  `third_abs_cdb` deep, or within `third_rel_cdb` of the dip followed. The
  result says which of the two it is (`mult`: 3 or 5), for the screen.
- TOO LONG TO SEE is tested by the next dip up (at 5/3) for a target below
  `third_min_khz`, as the plan says, and also whenever a third of the dip
  followed would be below the trace, whatever the target. The find sweep
  must then go far enough up to see that dip: `gm_tune_window` gives where
  to (`up_khz`). The same is tested the other way up: a comparable dip
  further down at 3/5 of the dip followed, where a fifth of it would be below
  the trace, is the 3/4-wave mode under a 5/4-wave one.
- The antenna's own figure is learned as a line through all cuts so far, in
  the period of the dip (one over its frequency: what a wire's length is in
  proportion to), not in kHz to the mm. The kHz a mm is worth grow as an
  antenna gets shorter, so a line in kHz reckons too long a cut, the more so
  the further there is to go.
- Plain wire and two legs: with the figure learned, the advice is
  `cut_learned` times the smaller of the learned and the formula's estimate.
  Learning only ever makes a cut smaller.
- With a coil the length entered reckons too little (the coil is part of the
  antenna's length), so the learned figure may reckon more: up to the
  entered-length estimate divided by `plaus_lo_loaded`, never beyond. The
  part of it advised stays `cut_first`: it does not go up to `cut_learned`.
  Until the plan's floor is met the advice is `cut_first` of the
  entered-length estimate, as the plan says.
- The cutting tolerance is `tol_cut_mm10`: the plan names it without a figure.
- Slide types are advised in per cent of their length, rounded down
  (`slide_round_pct10`), never less than `slide_min_pct10`.
- A confirmed cut of `cut_max_part` of the element or more is refused as an
  argument that cannot be: nothing is reckoned from it.
- The history holds `GM_CUTS_MAX` cuts. What happens when it is full is M5's
  to say; the maths takes what it is given.

The numbers
- Single precision throughout. Nothing is taken from the maths library. The
  square root is the processor's own instruction on both sides (the file is
  compiled with `-fno-math-errno`, so the compiler puts the instruction in
  place of a call), and it gives the same bits on every machine that follows
  IEEE 754. Logarithms and powers are worked out in the file itself from
  additions, multiplications and divisions. The firmware and the harness both
  compile the file with `-ffp-contract=off`, and the firmware's build stops
  if the object asks for anything from outside itself (a library function, or
  one of the compiler's helpers for double precision, which this processor
  has no instructions for) or holds a fused multiply and add. A double that
  comes about without being asked for stops both builds as a warning.
- `gm_self_figure()` works the file's arithmetic through a fixed list of
  inputs and returns one number, `GM_SELF_FIGURE`. The harness holds the PC to
  it at two optimisation levels. No ARM code has been run: the Unit check of
  M1 can show the number, and that is the first time the unit's arithmetic is
  compared with the PC's.
- A cut that falls exactly on a rounding step can come out one step (0.5 mm)
  to either side of what exact arithmetic would give: a review found 2 such
  among 600,000 made-up inputs (157.5 mm for 157.0). The harness lets no
  named case sit that near a rounding step.

## What the harness found that the plan does not say

These are properties of the models in `tools/sim/gm_test.c`, not of a unit.
They are listed so that M2 to M5 look for them.

- The centre of a broad dip is pulled by what comes back from the LOAD of the
  kit: by about that reflection divided by the dip's Q, as a part of the
  frequency. A kit that reflects 0.07 at 3 GHz moves a Q-10 dip there by 0.7 %.
- A 50 ohm cable with nothing on its end shows no ripple: it reads as an open,
  or as a match with no dip to name if it is long and thin. The cable outcome
  needs a cable of another impedance, or a poor end. With a poorer kit and a
  warmed unit in the model, an open-ended cable of about 1.6 to 2 m can read
  as a weak dip above 3 GHz; it gets no confidence word.
- A cable whose lowest dip in range sits at one and a half times its ripple
  spacing (or two and a half, or three and a half, with the echo below it out
  of sight) reads as 'main dip below 100 MHz': the plan's order asks that
  first, and the two cannot be told apart from one trace.
- A short behind 5 cm of line still reads as a short. Behind 10 cm it does
  not: it asks for the reading with the antenna off, like any thing that
  sends all back.
- The empty-port check cannot see a LOAD that reflects 0.2. One that reflects
  0.5 is caught, through readings over 1.
- A very small antenna tuned above 6 GHz reads the same as an open port below
  `same_top_khz`, so it reads as NO CONTACT.
- Above about 1.5 GHz the survey's points are too far apart for the ripple of
  a long cable and for the comb of a whip made for below 100 MHz. That is why
  even spacing is judged low down.
- A dip so close to 6 GHz that the curve has not come up 1 dB again before the
  trace ends is an edge dip: no verdict is made on it. In the model that is a
  dip from about 5.93 GHz up, for a Q of 8.
- The survey reads the centre of a dip to within 0.2 % below 3 GHz and 0.5 %
  above with the model's noise, wherever the dip lies against the grid and
  the hardware's steps. The 2:1 width of a narrow dip (Q over 100) is 30 to
  50 % off until the close-up.
- The off-grid self-test (`offgrid_max`) fails the seven short segments that
  span a hardware step in the model, and no other. That rests on how far the
  raw reading turns with frequency, which the model takes from the simulator
  (1.13 ns) and only the unit knows: with twice that, no full segment from
  4.3 GHz up passes, and a close-up there has only the grid's own points (1 %
  apart) to go by. The harness has a case of each.
- With a poorer kit (OPEN and SHORT of different length, a LOAD that reflects
  0.05 at 3 GHz) and every stretch of the unit moved by 0.15 % since
  calibration, a dead short reads up to 1.27 above 3 GHz and 1.07 below: rough
  at the top, never 'calibrate again'. Antennas at 146, 915, 2440 and 5500 MHz
  are still named. Taking the hardware's steps, or that drift, out of the
  model makes named cases fail: they are not there for show.
- Cutting what is advised, with the dip read exactly: over 60,000 made-up
  plain wires and antennas with a coil none ends more than the reading
  tolerance above its target, except by the plan's own smallest cut (when the
  estimate is just the smallest step, the advice is all of it): then by under
  a quarter of that cut, 0.1 mm or so, on antennas of 20 to 30 mm.
- An antenna whose coil is worth more than about 1.2 times its length in wire
  moves less than `plaus_lo_loaded` of what its length predicts and is told
  DID NOT MOVE.

## How well the cases hold the table

The harness prints, for every boundary, the least distance its cases keep from
it: no case may sit within a rounding step of a threshold. The figures below
were tried in a scratch copy, not as part of any check.

- With each threshold in turn made 2.5 times larger and 2.5 times smaller,
  some case other than the comparison with this document failed for every one
  of the 130 rows in at least one direction, and for 108 of them in
  both. With a change of 40 % it was 90 rows both ways, 25 one
  way and 15 neither: the cases stand that far from those thresholds.
- A band's edges, Region 1's narrower 2 m band and which rows carry the
  75 ohm mark are held by named cases for the rows those cases use, and by
  this document for the rest.
- Of 190 changes made to the code of the maths one at a time (a rule left
  out, two outcomes in the other order, a sign turned), 186 made some case
  fail: 167 a named case, 18 only one of the cases with made-up inputs by the
  hundred thousand, 1 only `GM_SELF_FIGURE`. The other 4 change nothing that
  can be seen from outside: the far side of a flat bottom (its prominence
  rules it out anyway), a width test where no width is known, the sign of a
  term whose size alone is used, and a limit that the curve through three
  points cannot pass.
- The harness also runs with other made-up figures and other noise
  (`--seed N`); `check_lv.sh` runs two such besides the default. With some
  seeds a tuning case lands within a hundredth of a mm of a rounding step and
  the harness reports that as a failure, by its own rule; of the 21 tried, 5
  did, and nothing else failed.

## What only the unit can say

Every `guess` and every `notes` row. The scale of a raw reading, and how far
it turns with frequency (the off-grid self-test stands or falls with it).
Whether the kit's error stays under `over_unity_lo` on real units; how steady
two readings of a dip are (`tol_read`, `steady_rho`); how far a hand moves a
dip (`touch_shift`); how exactly a person cuts (`tol_cut_mm10`); whether the
plain-wire figure `wire_mm_mhz` holds for the wires people use; and how a
real antenna with a coil moves when it is cut.
