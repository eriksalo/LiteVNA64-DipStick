/*
 * Antenna Guide: THE table. Every number that decides an outcome of the
 * guide's maths (dt_guide_math.c) is a row here and is written nowhere else:
 * the thresholds, and the bands and families the verdict names.
 *
 * The rows are lists, so that the firmware, the PC harness
 * (tools/sim/gm_test.c) and the document LITEVNA64/doc/guide-thresholds.md all
 * read the same ones: the harness prints the document's tables from these
 * rows and fails when the document says anything else. A row's last three
 * texts are for that document only (unit, what it decides, where the value
 * comes from); the firmware does not keep them.
 *
 * Where a value comes from:
 *   plan    LITEVNA64/doc/antenna-guide-plan.md gives it, in the section named
 *   physics it follows from physics or from the hardware, as said
 *   notes   the working notes behind the plan give it; not yet tried
 *   guess   a starting value, to be set from bench data in the milestone named
 * Nothing here has been measured on a unit.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#pragma once

// F(name, value, unit, decides, source): a float.  I(...): a whole number.
#define GM_THRESHOLDS(F, I) \
  /* ---- the reading ---- */ \
  I(z0_ohm,            50,      "ohm",   "The reference of the guide's calibration and of every figure it shows.", "plan D5; the LOAD of the kit") \
  I(split_khz,         3000000, "kHz",   "Below it and from it up the guide judges differently: open-like, over-unity, the confidence word, the merging of strong and moderate dips.", "plan D1, D4") \
  I(swr_good_x100,     150,     "SWR x 100", "SWR up to this is GOOD; at the target it is ON TARGET.", "plan D5, D7") \
  I(swr_ok_x100,       200,     "SWR x 100", "SWR up to this is OK, above it HIGH; the level of the 2:1 width; at the target, above it the SWR is 'stuck high'.", "plan D5, D6, D7") \
  I(swr_floor_x100,    120,     "SWR x 100", "A better SWR than this is shown as 'SWR 1.2 or better'.", "plan D5") \
  I(pct_floor,         1,       "%",     "Less coming back than this is shown as 'under 1% bounces back'.", "plan D5") \
  /* ---- the calibration ---- */ \
  F(cal_distinct_min,  0.25f,   "ratio", "A point of the calibration is used only if OPEN, SHORT and LOAD read this far apart there: the smallest of their three distances against the larger of OPEN-LOAD and SHORT-LOAD.", "guess, M2") \
  I(wp_top_khz,        1500000, "kHz",   "Wrong-part check: only points below this vote.", "plan D2") \
  F(wp_sum_ratio,      0.9f,    "ratio", "Wrong-part check after SHORT: |O+S| up to this much of |O-S| is not clearly wrong.", "notes: dt_cal_check of the existing wizard, from H4 units to 1 GHz; M2") \
  F(wp_same_ratio,     2.0f,    "ratio", "Wrong-part check after SHORT: sizes within this factor and pointing the same way are the same part twice.", "notes: dt_cal_check; M2") \
  F(wp_near,           0.25f,   "ratio", "Wrong-part check after LOAD: closer than this part of the way from OPEN to SHORT is that part again.", "notes: dt_cal_check; M2") \
  F(wp_pair,           0.4f,    "ratio", "Wrong-part check after LOAD: |O+S| up to this much of |O-S| means OPEN and SHORT were a clear pair.", "notes: dt_cal_check; M2") \
  I(empty_top_khz,     1500000, "kHz",   "Empty-port check: only points below this say which way the reading points.", "guess, M2 (the bare port is not the OPEN of the kit: its plane differs)") \
  F(empty_cos_min,     0.7f,    "cosine", "Empty-port check: pointing within this of +1 reads as open, of -1 as OPEN and SHORT swapped.", "guess, M2") \
  F(offgrid_max,       0.02f,   "ratio", "Off-grid self-test: a reading half-way between two grid points may differ this much from their mean, as a part of |OPEN-SHORT|.", "guess, M2") \
  F(agree_rel,         0.02f,   "ratio", "Two captures of one point agree if they differ by no more than this part of their size.", "notes; M2") \
  F(agree_floor,       0.05f,   "ratio", "... and for a small reading, by no more than that part of this much of a full reflection (a full reflection reads half of |OPEN-SHORT|; while those two are not stored, what is read is itself one).", "notes; M2") \
  F(outlier_min,       0.08f,   "ratio", "A point this far from both its neighbours, as a part of a full reflection, may be an outlier (it is then measured again).", "notes; M2") \
  F(outlier_skip,      0.5f,    "ratio", "... if its neighbours are closer to each other than this part of the smaller of those two distances.", "notes; M2") \
  F(over_unity_lo,     1.20f,   "size",  "Calibrate again: a reflection larger than this below 3 GHz cannot be.", "plan D4 (above the 1.16 a kit can do, section 8); set in M2") \
  F(over_unity_hi,     1.25f,   "size",  "The same from 3 GHz up. That zone alone never decides: it only marks the reading as rough there.", "plan D4; set in M2") \
  I(over_unity_pct,    3,       "%",     "Calibrate again needs this share of the points of one zone over the limit.", "plan D4") \
  I(over_unity_min_points, 2,   "points", "... and never fewer points than this: one point never decides.", "plan D4") \
  I(zone_1_khz,        187500,  "kHz",   "End of the first zone of the over-unity test (the zones are the stretches between the frequencies where the hardware changes its divider).", "physics: aether/vna.c, plan D2") \
  I(zone_2_khz,        375000,  "kHz",   "End of the second zone.", "physics: aether/vna.c, plan D2") \
  I(zone_3_khz,        750000,  "kHz",   "End of the third zone.", "physics: aether/vna.c, plan D2") \
  I(zone_4_khz,        1500000, "kHz",   "End of the fourth zone. The fifth ends at split_khz; the top zone is all above that.", "physics: aether/vna.c, plan D2") \
  /* ---- dips ---- */ \
  I(dip_min_cdb,       400,     "0.01 dB", "A dip is a candidate from this depth.", "plan D4") \
  I(dip_prom_cdb,      300,     "0.01 dB", "... if it stands this far out of the curve on both sides.", "plan D4") \
  F(dip_window,        1.25f,   "ratio", "How far to each side, as a frequency ratio, the curve is searched for that.", "notes (base design: 25 %); M3") \
  I(dip_fit_cdb,       100,     "0.01 dB", "The centre of a dip is fitted through all points within this of its deepest one. A dip where the trace ends has its bottom in sight only if the curve has come back up by this much before the end.", "plan D4; the rule for the end of the trace is new here, M3") \
  F(fit_gap_min,       0.25f,   "ratio", "A point closer to the last one taken than this part of the widest step nearby is left out of that fit (beside each frequency where the hardware changes something the grid has points close together, which would pin the centre there).", "guess, M3; the grid is plan D2") \
  I(fit_gap_reach,     3,       "steps", "... 'nearby' being this many steps to each side of the deepest point.", "guess, M3") \
  I(dip_cap_cdb,       4000,    "0.01 dB", "Deeper than this counts as this deep: below it the reading is noise.", "notes; M2") \
  I(dip_moderate_cdb,  600,     "0.01 dB", "From this depth a dip is moderate (a verdict), below it weak.", "plan D4") \
  I(main_rel_cdb,      1000,    "0.01 dB", "The dip named is the lowest of those a verdict can be about, unless the deepest is deeper than it by more than this.", "guess, after a 915 MHz stick on a unit: 6.9 dB at 820 MHz, 12.7 dB at 3584 MHz; M4") \
  I(dip_strong_cdb,    1000,    "0.01 dB", "From this depth a dip is strong. Only a strong dip has echoes.", "plan D4") \
  F(closeup_shift,     0.006f,  "ratio", "A close-up confirms a dip if its centre is within this of the survey's.", "notes; M3") \
  I(closeup_drop_cdb,  300,     "0.01 dB", "... and it is no shallower than the survey's by more than this.", "notes; M3") \
  F(tol_read,          0.003f,  "ratio", "The reading tolerance of a dip's frequency: two readings this close agree; a dip this close to the target is on it; a dip more than this above the target is too short.", "plan D7") \
  F(steady_width,      0.05f,   "ratio", "Two readings also agree within this part of the dip's 2:1 width, if that is more.", "plan D7") \
  F(steady_rho,        0.03f,   "size",  "... but never if the reflection at the dip differs by more than this.", "plan D7") \
  F(echo_tol,          0.07f,   "ratio", "A dip within this of 3, 5, 7 ... times the lowest strong dip is its echo; a next dip within this of 5/3 times the one followed marks a 3/4-wave mode.", "plan D4, D7") \
  I(echo_first,        3,       "times", "The first multiple of the lowest strong dip that is an echo; then every second one after it (a straight wire also works at 3, 5, 7 ... times its frequency).", "physics; plan D4") \
  I(echo_last,         9,       "times", "The last multiple for which echo_tol is taken as a part of the multiple. Higher up those stretches would run together and every dip would be an echo: there a dip is an echo only among evenly spaced dips of one antenna, and no further from an odd multiple than it may be at this one.", "guess, M3 (the plan gives no end)") \
  I(pair_lo_a_khz,     136000,  "kHz",   "Never an echo: a dip in pair_hi with the lowest strong dip in pair_lo (the 2 m and 70 cm pair of a handheld radio's antenna). Start of pair_lo.", "plan D4; edges from the notes") \
  I(pair_lo_b_khz,     174000,  "kHz",   "End of pair_lo.", "plan D4; edges from the notes") \
  I(pair_hi_a_khz,     400000,  "kHz",   "Start of pair_hi.", "plan D4; edges from the notes") \
  I(pair_hi_b_khz,     480000,  "kHz",   "End of pair_hi.", "plan D4; edges from the notes") \
  I(pair_window_khz,   400000,  "kHz",   "Never an echo either: a dip in the band that makes a pair with the lowest strong dip's band (mobile phones, low and high), if its 2:1 width is at least this. A whip's echo is narrower.", "plan D4 names the exception; the width is from the notes, M3") \
  I(comb_min_dips,     3,       "dips",  "'Main dip below 100 MHz' needs this many evenly spaced dips.", "guess, M3") \
  F(comb_at_below,     1.5f,    "ratio", "... with the lowest at this many times their spacing (the echoes at 3, 5, 7 times of a main dip that is out of sight),", "physics; plan D4") \
  I(comb_below_most,   3,       "echoes", "... or at one or two spacings more, up to this many places in all, if the echo below the lowest dip would itself be below 100 MHz (a main dip below 33 MHz has its echo at 3 times out of sight too).", "physics; the count is a guess, M3") \
  F(comb_at_antenna,   0.5f,    "ratio", "... while the lowest at this many times their spacing is one antenna and its echoes.", "physics; plan D4") \
  F(comb_ratio_tol,    0.10f,   "ratio", "How near the lowest must be to either, as a part of comb_at_antenna or of comb_at_below times the spacing.", "guess, M3") \
  F(even_cv,           0.20f,   "ratio", "Dips are evenly spaced if their spacings scatter by less than this (standard deviation over mean).", "notes; M3") \
  I(even_span,         8,       "dips",  "... judged on this many of the lowest dips that are not at an edge (low down the points lie closest together against any spacing; high up a long cable's ripple is finer than the points).", "guess, M3") \
  I(ripple_min_dips,   4,       "dips",  "'It is the cable' needs this many evenly spaced dips,", "notes; M3") \
  I(ripple_depth_cdb,  600,     "0.01 dB", "... all within this of one another in depth,", "notes; M3") \
  I(ripple_spacing_khz, 150000, "kHz",   "... and closer together than this, unless the shape answer was 'on a cable'.", "plan D4; value from the stress test, M3") \
  /* ---- no dip ---- */ \
  I(open_cdb_lo,       200,     "0.01 dB", "Open-like: less than this far down", "plan D4") \
  I(open_pct_lo,       97,      "%",     "... at this share of the points below 3 GHz,", "plan D4") \
  I(open_cdb_hi,       300,     "0.01 dB", "... and less than this far down", "plan D4") \
  I(open_pct_hi,       95,      "%",     "... at this share of the points from 3 GHz up, and no dip candidate.", "plan D4") \
  I(short_top_khz,     375000,  "kHz",   "Reads as a short: judged on the points below this,", "notes (base design); M2") \
  F(short_cos,         0.5f,    "cosine", "... whose mean must point within this of -1,", "notes (base design: beyond 120 degrees); M2") \
  I(short_pct,         80,      "%",     "... and this share of them, each on its own, too (a length of cable open at its far end points at -1 on the average, but not at most points).", "guess, M2") \
  I(absorb_cdb,        1000,    "0.01 dB", "Reads as a load: this far down or more", "notes; M3") \
  I(absorb_pct,        60,      "%",     "... at this share of all points.", "notes; M3") \
  I(same_top_khz,      1500000, "kHz",   "No contact: the reading is compared with the antenna-off or the empty-port reading on the points below this.", "guess, M2") \
  F(same_diff,         0.15f,   "size",  "... a point is the same if the two differ by no more than this,", "guess, M2") \
  I(same_pct,          75,      "%",     "... and the readings are the same if this share of the points is.", "guess, M2") \
  /* ---- the verdict ---- */ \
  F(dip_wide_ratio,    2.0f,    "ratio", "A dip whose 2:1 width reaches this far, top over bottom, is no dip to name: it is a slope or a match over a wide range (a long thin cable, a wide-band antenna). No verdict is made on it, and no band counts as wholly inside it.", "guess, M4") \
  I(score_window,      60,      "points", "Measurement score of a family whose whole band lies inside the dip's 2:1 width.", "notes (d_rf_detail); M4") \
  I(score_centre,      45,      "points", "... whose band holds the dip's centre.", "notes; M4") \
  I(score_near,        30,      "points", "... whose nearer band edge is within near_rel of the centre.", "notes; M4") \
  I(score_far,         15,      "points", "... within far_rel.", "notes; M4") \
  F(near_rel,          0.03f,   "ratio", "See score_near.", "notes; M4") \
  F(far_rel,           0.06f,   "ratio", "See score_far.", "notes; M4") \
  I(score_ground,      25,      "points", "... of a family whose antennas need a ground, with the centre up to ground_rel above the band (it reads high off its radio).", "notes; M4") \
  F(ground_rel,        0.10f,   "ratio", "See score_ground.", "notes; M4") \
  I(mult_moderate_pct, 75,      "%",     "A moderate dip scores this part (below 3 GHz; from there up moderate counts as strong).", "notes; plan D1 for the merging; M4") \
  I(mult_weak_pct,     40,      "%",     "A weak dip scores this part.", "notes; M4") \
  I(score_composite,   10,      "points", "Added when the family's partner band has a dip too.", "notes; M4") \
  I(score_meas_max,    60,      "points", "The most a measurement scores.", "plan D4") \
  I(prior_length,      15,      "points", "A length that fits adds this, one that does not takes it off.", "plan D4") \
  I(prior_shape_hi,    10,      "points", "A shape typical of the family adds this.", "plan D4") \
  I(prior_shape_lo,    5,       "points", "A shape common in the family adds this.", "plan D4 (0 to 10); M4") \
  I(list_min,          15,      "points", "A family is listed only with this measurement score or more.", "plan D4") \
  I(very_total,        75,      "points", "VERY LIKELY needs this total,", "plan D4") \
  I(very_lead,         15,      "points", "... this lead over the next family,", "plan D4") \
  I(very_meas,         45,      "points", "... and this measurement score.", "plan D4") \
  I(likely_total,      55,      "points", "LIKELY needs this total, and a clue that is not the frequency.", "plan D4") \
  I(also_within,       25,      "points", "'Could also be' names the family with the most points after the first, if it is within this of the first.", "notes; M4") \
  I(uhf_lo_khz,        440000,  "kHz",   "A dip from here", "plan D4") \
  I(uhf_hi_khz,        480000,  "kHz",   "... to here lists 70 cm first, then the region's own radio service.", "plan D4") \
  I(wifi5_lo_khz,      5000000, "kHz",   "'No dip seen from 5 to 6 GHz' is said of a 2.4 GHz verdict with no dip from here", "plan D5") \
  I(wifi5_hi_khz,      6000000, "kHz",   "... to here, if the survey went that far.", "plan D5") \
  /* ---- tuning ---- */ \
  I(tune_lo_khz,       100000,  "kHz",   "The lowest target, and the lowest frequency the guide looks at.", "plan D1") \
  I(tune_hi_khz,       3000000, "kHz",   "The highest target.", "plan D1, D7") \
  F(find_lo,           0.6f,    "ratio", "The find window begins at this times the target (never below tune_lo).", "plan D7") \
  F(find_hi,           1.4f,    "ratio", "... and ends at this times the target (never above tune_hi).", "plan D7") \
  F(third_reach,       5.5f,    "ratio", "The look further down goes to the target divided by this.", "plan D7") \
  I(third_min_khz,     300000,  "kHz",   "From this target up a dip at a third of the one followed can be seen.", "plan D7") \
  I(fifth_min_khz,     500000,  "kHz",   "From this target up one at a fifth.", "plan D7") \
  I(third_mult,        3,       "times", "'About 3 times too long': the dip followed is this many times a deeper-lying one,", "physics; plan D7") \
  I(fifth_mult,        5,       "times", "... or this many times.", "physics; plan D7") \
  F(mode_ratio,        1.6666666f, "ratio", "TOO LONG TO SEE: the next dip up is this many times the one followed (5/3: the 5/4-wave mode over the 3/4-wave mode). Tested for a target below third_min_khz, and whenever a third of the dip followed is below tune_lo_khz. The other way up too: a comparable dip further down at one over this of the dip followed, if a fifth of the dip followed is below tune_lo_khz.", "physics; plan D7") \
  I(third_rel_cdb,     600,     "0.01 dB", "Such a dip counts if it is no shallower than the one followed by more than this,", "guess, M5 (the plan says 'comparable')") \
  I(third_abs_cdb,     600,     "0.01 dB", "... or if it is this deep whatever the one followed reads (the main dip of a wire is a real dip, and its third mode can be far deeper).", "guess, M5") \
  F(wire_mm_mhz,       71250.0f, "mm MHz", "Length of a plain quarter-wave wire times its frequency: cut = this / dip - this / target.", "plan D7") \
  F(cut_first,         0.6f,    "ratio", "The advice is this part of what is reckoned,", "plan D7") \
  F(cut_learned,       0.8f,    "ratio", "... or, for plain wire and two legs, this part once the wire's own figure has been learned. An antenna with a coil stays at cut_first.", "plan D7; that a coil stays at cut_first is decided here") \
  I(cut_round_mm10,    5,       "0.1 mm", "A cut is rounded down to a multiple of this.", "plan D7") \
  I(min_step_lo_mm10,  10,      "0.1 mm", "The smallest cut advised, for a target below min_step_khz.", "plan D7") \
  I(min_step_hi_mm10,  5,       "0.1 mm", "The smallest cut advised from there up.", "plan D7") \
  I(min_step_khz,      1000000, "kHz",   "See min_step_lo_mm10.", "plan D7") \
  I(tol_cut_mm10,      5,       "0.1 mm", "The cutting tolerance: how exactly a person cuts.", "guess, M5 (the plan names it without a figure)") \
  I(learn_shift_x,     10,      "times", "The learned figure counts once the dip has moved this many reading tolerances in all,", "plan D7") \
  I(learn_cut_x,       5,       "times", "... and this many cutting tolerances have been cut in all.", "plan D7") \
  F(plaus_lo_plain,    0.7f,    "ratio", "After a cut of plain wire or two legs the dip must have moved at least this part of what was predicted (else DID NOT MOVE).", "plan D7") \
  F(plaus_lo_loaded,   0.4f,    "ratio", "The same for an antenna with a coil; and what its learned figure reckons is never taken to be more than the entered-length estimate divided by this.", "plan D7") \
  F(plaus_hi,          2.5f,    "ratio", "... and at most this many times what was predicted (else the learned figure is dropped and nothing is advised).", "plan D7") \
  F(far_off,           0.25f,   "ratio", "FAR OFF TARGET: the dip is more than this part below the target.", "plan D7") \
  I(slide_round_pct10, 5,       "0.1 %", "SHORTEN and LENGTHEN are rounded down to a multiple of this.", "guess, M5") \
  I(slide_min_pct10,   5,       "0.1 %", "... and a move smaller than this is not advised.", "guess, M5") \
  F(touch_shift,       0.01f,   "ratio", "Touch and grip test: NOT QUIET if the dip moved by more than this,", "notes; M5") \
  I(touch_swr_x100,    30,      "SWR x 100", "... or the SWR at the target changed by more than this.", "notes; M5") \
  F(cut_max_part,      0.9f,    "ratio", "A confirmed cut of this part of the element or more is refused as impossible: nothing is reckoned from it.", "arithmetic safety, not from the plan") \
  I(len_min_mm,        10,      "mm",    "The shortest length that can be entered for an antenna with a coil.", "plan D7 (steps of 10 mm and 1 mm)") \
  I(len_max_mm,        3000,    "mm",    "The longest.", "guess, M5")

// Shapes (the rows of "What shape is it?", dt_guide.c), connectors and lengths as the classifier knows them
#define GM_SHAPE_STICK    1
#define GM_SHAPE_STUB     2
#define GM_SHAPE_WHIP     3
#define GM_SHAPE_COIL     4
#define GM_SHAPE_BLADE    5
#define GM_SHAPE_DOME     6
#define GM_SHAPE_PUCK     7
#define GM_SHAPE_MAGNET   8      // a whip on a magnet base: on a cable
#define GM_SHAPE_OTHER    9
#define GM_SH(s) (1u << (s))
#define GM_LEN(l) (1u << (l))    // 1 under 8 cm, 2 8 to 20 cm, 3 20 to 50 cm, 4 over 50 cm (0: not asked, cannot say)
#define GM_R1 1u                 // ITU Region 1 (Europe, Africa), 2 (the Americas), 3 (Asia, Pacific)
#define GM_R2 2u
#define GM_R3 4u
#define GM_RALL 7u
// Family flags
#define GM_FF_OHM75   0x01       // made for 75 ohm: never more than LIKELY
#define GM_FF_GROUND  0x02       // its antennas need a ground: they read high off their radio
#define GM_FF_FOREIGN 0x04       // the guide has a line to add where the band is another region's
#define GM_FF_UHF     0x08       // 70 cm: listed first for a dip from uhf_lo to uhf_hi
#define GM_FF_SERVICE 0x10       // a region's own radio service there: listed second in its region
#define GM_FF_WIFI24  0x20       // the 2.4 GHz row: "No dip seen from 5 to 6 GHz" can be said of it

// The bands and families, in the order of the names in dt_guide.c (gd_families; the harness
// compares the two), with one more at the end. A row:
//   X(band, use, name, lo, hi, lo2, hi2, r1_lo, r1_hi, regions, flags, partner,
//     length fits, length does not fit, connector points (pin and nut, hole and nut, hole and
//     outside thread, pin and outside thread, other), shapes typical, shapes common, source)
// name: the one frequency the band is called by, in kHz (0: it is called by its edges);
// lo-hi: the band's edges in kHz; lo2-hi2: a second stretch of it (0: none); r1_lo-r1_hi: the
// edges in Region 1 where they differ (0: the same); regions: where the band is in use;
// partner: the row whose band makes a pair with this one (two dips, one verdict), -1 none.
#define GM_FAMILIES(X) \
  X("118-137 MHz", "aircraft radio", 0, 118000, 137000, 0, 0, 0, 0, GM_RALL, GM_FF_GROUND, -1, \
    GM_LEN(3) | GM_LEN(4), GM_LEN(1),             3, -8, 15, 0, 10,  0, GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_STUB), "notes; edges are the band's") \
  X("144-148 MHz", "2 m ham radio", 0, 144000, 148000, 0, 0, 144000, 146000, GM_RALL, GM_FF_GROUND, 5, \
    GM_LEN(2) | GM_LEN(3) | GM_LEN(4), GM_LEN(1), 3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_COIL) | GM_SH(GM_SHAPE_MAGNET), "notes; Region 1 ends at 146 MHz") \
  X("150-162 MHz", "business, marine and weather radio", 0, 150000, 162550, 0, 0, 0, 0, GM_RALL, GM_FF_GROUND, -1, \
    GM_LEN(2) | GM_LEN(3) | GM_LEN(4), GM_LEN(1), 3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_COIL) | GM_SH(GM_SHAPE_MAGNET), "plan D4 (to 162.55 MHz)") \
  X("174-240 MHz", "DAB radio, VHF TV, for 75 ohm", 0, 174000, 240000, 0, 0, 0, 0, GM_RALL, GM_FF_OHM75, -1, \
    GM_LEN(3) | GM_LEN(4), GM_LEN(1),             0, 0, 0, 0, 10,    0, GM_SH(GM_SHAPE_WHIP), "plan D4 (new row, 75 ohm, never more than LIKELY)") \
  X("222 MHz", "1.25 m ham radio", 0, 222000, 225000, 0, 0, 0, 0, GM_R2, GM_FF_GROUND, -1, \
    GM_LEN(2) | GM_LEN(3), GM_LEN(1),             3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP), "notes; Region 2 only") \
  X("430-450 MHz", "70 cm ham radio", 0, 420000, 450000, 0, 0, 430000, 440000, GM_RALL, GM_FF_GROUND | GM_FF_UHF, 1, \
    GM_LEN(2) | GM_LEN(3), 0,                     3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_MAGNET), "notes; Region 1 is 430-440 MHz") \
  X("433 MHz", "LoRa, remote controls, sensors", 0, 433050, 434790, 0, 0, 0, 0, GM_RALL, 0, -1, \
    GM_LEN(1) | GM_LEN(2) | GM_LEN(3), GM_LEN(4), 8, 0, 0, 0, 0,     GM_SH(GM_SHAPE_COIL), GM_SH(GM_SHAPE_STUB) | GM_SH(GM_SHAPE_WHIP), "notes") \
  X("446 MHz", "PMR446 walkie-talkies", 0, 446000, 446200, 0, 0, 0, 0, GM_R1, GM_FF_GROUND | GM_FF_SERVICE, -1, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), 0, "notes; plan D4 for its place in Region 1") \
  X("462-467 MHz", "GMRS and FRS radios", 0, 462550, 467725, 0, 0, 0, 0, GM_R2, GM_FF_GROUND | GM_FF_SERVICE, -1, \
    GM_LEN(1) | GM_LEN(2), 0,                     3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_MAGNET), "notes; plan D4 for its place in Region 2") \
  X("470-694 MHz", "TV, for 75 ohm", 0, 470000, 694000, 0, 0, 0, 0, GM_RALL, GM_FF_OHM75, -1, \
    GM_LEN(2) | GM_LEN(3) | GM_LEN(4), GM_LEN(1), 0, 0, 0, 0, 10,    0, GM_SH(GM_SHAPE_WHIP), "notes (75 ohm, never more than LIKELY)") \
  X("617-960 MHz", "mobile phones, low bands", 0, 617000, 960000, 0, 0, 0, 0, GM_RALL, 0, 16, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             10, -5, 0, 0, 0,   GM_SH(GM_SHAPE_BLADE), GM_SH(GM_SHAPE_MAGNET), "notes") \
  X("868 MHz", "LoRa, Meshtastic, sensors", 868000, 863000, 870000, 0, 0, 0, 0, GM_R1, GM_FF_FOREIGN, -1, \
    GM_LEN(1) | GM_LEN(2), 0,                     5, 3, 0, 0, 0,     0, GM_SH(GM_SHAPE_STICK) | GM_SH(GM_SHAPE_COIL), "notes; plan D4 for the region") \
  X("915 MHz", "LoRa, Meshtastic", 915000, 902000, 928000, 0, 0, 0, 0, GM_R2 | GM_R3, GM_FF_FOREIGN, -1, \
    GM_LEN(1) | GM_LEN(2), 0,                     5, 3, 0, 0, 0,     0, GM_SH(GM_SHAPE_STICK) | GM_SH(GM_SHAPE_COIL), "notes; plan D4 for the region") \
  X("978 and 1090 MHz", "aircraft tracking (ADS-B)", 0, 1085000, 1095000, 977000, 979000, 0, 0, GM_RALL, 0, -1, \
    GM_LEN(1) | GM_LEN(2), 0,                     5, 0, 0, 0, 0,     0, GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_MAGNET), "notes") \
  X("1.2 GHz", "23 cm ham radio, GPS L2 and L5", 0, 1164000, 1300000, 0, 0, 0, 0, GM_RALL, 0, -1, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             10, -5, 0, 0, 0,   0, 0, "notes") \
  X("1575 MHz", "GPS and other satellite positioning", 0, 1559000, 1610000, 0, 0, 0, 0, GM_RALL, 0, -1, \
    GM_LEN(1), GM_LEN(3) | GM_LEN(4),             10, -5, 0, 0, 0,   0, GM_SH(GM_SHAPE_DOME), "notes") \
  X("1.7-2.7 GHz", "mobile phones, high bands", 0, 1710000, 2690000, 0, 0, 0, 0, GM_RALL, 0, 10, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             10, -5, 0, 0, 0,   GM_SH(GM_SHAPE_BLADE), GM_SH(GM_SHAPE_MAGNET), "notes") \
  X("2.4 GHz", "WiFi, Bluetooth", 0, 2400000, 2483500, 0, 0, 0, 0, GM_RALL, GM_FF_WIFI24, 19, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             0, 15, -10, 5, 0,  0, GM_SH(GM_SHAPE_STICK) | GM_SH(GM_SHAPE_BLADE), "notes") \
  X("3.5 GHz", "5G, CBRS", 0, 3300000, 4200000, 0, 0, 0, 0, GM_RALL, 0, -1, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(4),             5, 0, 0, 0, 0,     0, GM_SH(GM_SHAPE_BLADE), "plan D4 (3300-4200 MHz)") \
  X("5 GHz", "WiFi, video links", 0, 5150000, 5945000, 0, 0, 0, 0, GM_RALL, 0, 17, \
    GM_LEN(1) | GM_LEN(2), GM_LEN(3) | GM_LEN(4), 0, 15, -10, 5, 0,  GM_SH(GM_SHAPE_DOME), GM_SH(GM_SHAPE_STICK) | GM_SH(GM_SHAPE_BLADE), "notes (WiFi 5150-5850 and video links 5645-5945 as one row)") \
  X("477 MHz", "UHF CB radio", 0, 476400, 477420, 0, 0, 0, 0, GM_R3, GM_FF_GROUND | GM_FF_SERVICE, -1, \
    GM_LEN(1) | GM_LEN(2), 0,                     3, -8, 15, 0, 10,  GM_SH(GM_SHAPE_STUB), GM_SH(GM_SHAPE_WHIP) | GM_SH(GM_SHAPE_MAGNET), "plan D4 names it as Region 3's service; the row and its edges are new here")
