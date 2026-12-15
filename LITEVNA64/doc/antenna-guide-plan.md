# Antenna Guide for the LiteVNA 64 DipStick port: plan (draft 4)

Two guided modes for a non-expert, on the user's fork of DipStick for the Zeenko LiteVNA 64:

1. **What is this antenna** (identify): a few questions, one measurement, a graph, a verdict.
2. **Tune an antenna**: measure, cut or slide a little, measure again, until it sits on the target.

Work happens on the branch `antenna-guide`, cut from `litevna64`. It is merged into `litevna64` and released as port version V0.2 once it has run on the unit (M6). Status: the first step is built (section 7, M0: the build switch and the skeleton, every screen with its wording and nothing that measures); it runs in the PC simulator only and has not been on the unit.

Draft 4 = the merged design, corrected by a six-reviewer stress test against the source code, improved by a study of the sibling project EasySA (section 10), then re-checked by three reviewers for lost fixes and contradictions. Nothing in it has been built or run on the unit.

## 0. How to read this plan

Detail (exact screen text, family table, threshold values, test-case lists) is in the working notes `antenna-guide-docs/`. They are kept outside this repository (raw review output, not cleaned for publication); the parts that matter are summarised in this plan:

| File | What it is |
|---|---|
| `d_ux.md`, `d_ux_detail.md`, `d_ux_flows.md` | The base design (screen-by-screen text and logic) |
| `d_rf*.md`, `d_eng*.md` | The two other designs (the family table in use is in `d_rf_detail.md`) |
| `judges.md` | Three judgements on the designs |
| `stress-test.md` | Six reviews of draft 1 against the source, with evidence |
| `easysa-lessons.md` | Five studies of EasySA, each checked by a sceptic |
| `draft3-check.md` | Three reviews of draft 3 (58 findings, all folded into this draft) |
| `research/` | Research reports on the hardware, firmware and RF side |

**Where this plan differs from those files, this plan wins.** Superseded parts of the base design:

| Base design says | This plan says |
|---|---|
| 573-point grid, 96 points per octave | 767 points, 0.5% steps to 3 GHz and 1% above (D2) |
| Error terms stored at 0x08071000, scratch sectors | Raw standards, two banks from 0x08060000 (D2, D9) |
| 4,584 B float survey buffer | int16 trace, cap 1,280 points (D2, D3) |
| Blocking sweep loops with their own cancel polling | Measurement jobs run in passes from the main loop (D8, section 3) |
| Separate "measuring", graph and close-up screens | One graph kind with a state line (D8) |
| Graph x = grid index | x from log f, one mapping function (D6) |
| Pin test by 120 ps delay threshold | Antenna-off comparison at the plane in use (D4) |
| "Made for", "takes in 97%", "works 898-934 MHz" | "TUNED FOR", SWR with GOOD / OK / HIGH and "3% bounces back", "2:1 WIDTH" (D5) |
| "How much came off" as its own screen | Rows on the advice screen (D7) |
| "Jog left stops", "about 10 seconds", POINTS 573 | "Tap the screen to stop"; durations generated from the table constants |
| Calibration gate before the questions (tune flow) | Gate after the questions that can end the flow (section 5) |
| State sector at 0x08070000, rewritten whole | Alternating sectors at 0x08074000, facts only (D9) |

## 1. Feasibility verdict

It fits this hardware. Every number below was recomputed from `link.ld`, the newest map file, `board.c` and `aether/vna.c`, twice, by separate reviewers.

| Resource | Limit | Used today | This feature | Left after |
|---|---|---|---|---|
| Program flash, whole image (must end below 0x08050000) | 311,296 B | 123,276 B | 35-55 KB | 133-153 KB |
| Program flash, code below the zero-wait limit 0x08020000 | 39,892 B free | - | 20-30 KB of guide code | 10-20 KB |
| Data flash (write-fenced area, free part) | 151,552 B | 0 | 90,112 B (two 20-sector banks + 4 state sectors) | 61,440 B |
| Static RAM (96 KB link, 12 KB stack reserve) | 11,540 B spare | - | 4.4 KB at 767 points, up to 6.5 KB at the 1,280 cap | 5.0-7.1 KB |
| Frequency | radio 50 kHz-6.3 GHz; DipStick 3 GHz | - | guide's own path to 6 GHz | - |

The first, second and fourth rows are those of the M0 source after its review (a build with a ten-character build id); when the plan was written they were 118,616 B used, 42,970 B free and 11,572 B spare, so the changes to the existing screens have cost 3,078 B of the second row. The flash and RAM figures for the feature are estimates from existing function sizes, not a build. The second row is the tight one (the existing UI costs about 900 B per screen), so guide code size is printed at every build from M0 on.

What the device cannot do, and the design works around:

- **Slow sweeps on a single thread.** 12.3 ms per point at one capture, 24.6 ms at two (computed from the capture constants, never timed on a unit). A 767-point survey is 9.4 s. A full redraw is about 0.3 s.
- **Two-direction jog, no push, no auto-repeat, no sound.** Three gestures only: click (move), hold right (do it), hold left (back). Every step must work with those, and by touch.
- **No calibration ships with the unit**, and the existing range presets leave 475-800 MHz and everything above 3 GHz uncovered.
- **No console from Windows 11.** Evidence from the real unit is photos of the screen unless the console probe in M0.5 works.
- **No fallback firmware.** Stock could not be restored on this unit; a reset with the jog held sideways enters a ROM loader that must never be written to.

Nothing on the unit has been timed or checked above 1 GHz. Every threshold in this plan is provisional until the bench sessions.

**Most likely way this project fails:** thresholds never converge, because each change costs a flash and a bench session and the only evidence is photographs. M0.5 therefore tests the cheap way out (the console), and M2 has a photographable numeric page as the fallback.

## 2. Key decisions

**D1. Reach: 100 MHz to 6 GHz for identification, 100 MHz to 3 GHz for tuning.**
Below 3 GHz a 5 GHz antenna and a missing centre pin look the same (both read as an open). The guide gets its own sweep path in uint32 kHz through one new `board.c` function (`lv_measure_s11_khz`, calling `measure_point(0, (uint64_t)khz*1000)`). `freq_t`, `FREQUENCY_MAX`, all stored formats and `aether/` stay untouched. The top frequency is a table constant: M1 measures raw levels above 3 GHz, M2 decides (fallback 3 GHz, wording "5 GHz not checked"). Above 3 GHz verdicts are capped at LIKELY and strong/moderate are merged.

**D2. One dedicated guide calibration, outside the five slots.**
One pass serves identify, close-ups, tuning and the live view: OPEN, SHORT, LOAD, then "take the LOAD off, leave PORT 1 empty" (four MEASURE presses, three screw-ons; the LOAD has to come off anyway). Sweeping time 4 x (3 s countdown + 18.9 s) = about 90 s; about 3 minutes with part changes.
- **Grid:** constant fractional steps, 0.5% from 100 MHz to 3 GHz and 1% from 3 to 6 GHz, with a forced pair of points either side of each hardware step (divider edges 187.5/375/750/1500/3000 MHz, IF-gain steps 2.8 and 5.3 GHz): 767 points. Chosen over the base design's 573 because 0.5% keeps a worst-placed sample at 4 dB or more for matched dips up to Q 326 (GPS patch at Q 150 reads 9 dB). Point cap, trace size and bank size are one constant, 1,280, so a denser grid is a constant change, not a layout change.
- **Storage:** RAW standards (8 B per point per standard) plus the kHz grid table. Two banks of 20 sectors: A at 0x08060000, B at 0x0806A000. Bank layout: header sector (written last), grid and three standards packed (18 sectors at the cap), baseline area (1 sector, decimated, own record header with magic, bank sequence and checksum). A redo writes the inactive bank and switches by writing its header, so a cancelled redo never destroys a good calibration.
- **No new RAM for collection:** each chunk is measured into the unused `measured[1]` buffer (1,608 B), checked, then written.
- **Hygiene:** two captures per point, retake if they disagree; isolated-outlier test; bad-point bitmap; per-point validity where OPEN and SHORT are too close to solve.
- **Wrong-part check (new function):** `dt_cal_check`'s thresholds applied to the stored raw standards, majority vote below 1.5 GHz, shown through the existing warning box. Run on the first chunk too: a clearly wrong part stops that standard at once instead of after 19 s (it never passes early). The existing function cannot be reused (it reads the 201-point slot arrays).
- **Empty-port step doubles as the kit check:** the bare port must read close to +1. Close to -1 means OPEN and SHORT were swapped; far from |1| means the LOAD was misplaced. It also stores the no-adapter baseline for D4.
- **Off-grid self-test** runs during the SHORT sweep (measured raw value at segment midpoints against its interpolation, normalised by |open - short|). No extra user step.
- **Accuracy:** re-reading the same three parts shows repeatability, not accuracy. Kit error (open fringing, load return loss) is 20-30 dB larger than interpolation error. M2 reads it from the numeric page (an adapter alone, open-ended: reflection size against frequency). The fallback for poor accuracy is a three-number kit model applied to the stored raw standards, not a denser grid.
- Header carries grid id, capture revision, stimulus settings, temperature, battery. Calibration is refused in the first minute after power-on and if more than 10 minutes pass between standards.
- **Every failure says what was not changed:** "Not saved. Your earlier guide calibration is still in use." / "Not saved. No guide calibration yet." / "Battery too low to calibrate. Nothing was changed." The gate says "Your own calibrations (Calibrate menu) are not touched."
- Not a `properties_t` slot, so `dt_find_cal_slot`, Cable Check, Coax Test, Tune Mode and band screens cannot see it. `SAVEAREA_MAX` stays 5.

**D3. Survey.** Always on the calibration grid (exact correction, no interpolation): 767 points at one capture = 9.4 s. After RF-off the first point is measured twice and the first reading discarded. An isolated outlier is re-measured. Then up to four close-up sweeps (61 points) on the best candidates. Close-ups may interpolate between adjacent grid points of one segment only, and only in segments that passed the self-test. Result kept as an int16 trace (3.1 KB at 767 points). Back from the graph or verdict keeps the survey in RAM. A cancelled survey returns to the attach screen with "Stopped. Nothing was saved." and never shows a verdict.

**D4. Outcomes are decided by the measurement; answers only add context.**
Order of evaluation:
1. Calibration no longer fits: reflection size above the over-unity limit at 3% or more of the points of a zone (one point never decides). The limit must sit above what the kit alone does to a total reflection (section 8: up to 1.16 at 3 GHz), so it starts at 1.20 below 3 GHz and 1.25 above, both set in M2; the top zone alone never triggers it. Evaluated as soon as the first zone that can trigger it is complete, so the survey stops early. A second "Calibrate again" straight after a fresh calibration shows "Check the three parts".
2. Dip finder: candidates at 4 dB with 3 dB prominence, windows expressed as frequency ratios; dip centre by least-squares parabola over all points within 1 dB of the minimum; confirmed by close-up.
3. Odd-harmonic comb: any dip within 7% of an odd multiple (3, 5, 7, ...) of the lowest strong dip is tagged an echo (except the 2 m/70 cm pair and the cellular composite). If the lowest dip sits at 1.5 x the spacing, the fundamental is below 100 MHz and the screen says so.
4. Open-like: return loss under 2 dB at 97% of points below 3 GHz (3 dB at 95% above) AND no dip candidate. Then short-like, flat/absorbs everywhere, cable ripple (only when the spacing implies a real cable, or the shape answer was "on a cable").

Every band of "best match" has a screen: under 2 dB (open-like), 2-4 dB (NO CLEAR DIP), 4-6 dB (weak), 6 dB and up (moderate), 10 dB and up (strong).

**The pin test** is a comparison at the plane in use, not a threshold. On any open-like result with an adapter declared the screen offers one row: "Unscrew only the antenna, leave any adapter on: MEASURE" (every 8th point, about 1 s), drawn as a PORT 1 - ADAPTER - ANTENNA chain with the antenna box detached. Same as that reading = NO CONTACT at the antenna's connector. Different = signal goes in and all comes back (broken, or made for outside 100 MHz-6 GHz). With no adapter declared, the stored empty-port baseline gives the answer without the extra step. Every open-like, NO CLEAR DIP and weak-dip screen starts with the same line: "First check: PIN meets HOLE at every joint, screwed fully home."

**Classifier.** Family table in `dt_guide_math.c` with its own kHz edges and a regions bitmask (base: the 19 families of `d_rf_detail.md`, with three fixes: 3.5 GHz family to 3300-4200 MHz, marine to 162.55 MHz, a new "DAB radio / VHF TV 174-240 MHz" row with the 75 ohm flag, capped at LIKELY). Score 0-100: measurement 0-60, length class +/-15, connector -10..+15, shape 0..+10.
- A family is listed only with a measurement score of 15 or more.
- VERY LIKELY needs total 75 or more, a lead of 15 over the runner-up and measurement 45 or more.
- LIKELY needs total 55 or more AND at least one positive clue that is not the frequency (shape, connector or length).
- Whenever neither is reached (no such clue, or a total under 55), line two is a statement about the frequency, not about the object: "At 915 MHz usually: LoRa, Meshtastic". There is no BEST GUESS tier.
- **Region** (the existing Settings > ITU region) is a classifier input. It orders candidates, breaks ties and selects wording; it never removes a family. 868 first in Region 1, 915 first in Regions 2 and 3. A dip at 440-480 MHz lists 70 cm first, then the region's service (PMR446 / GMRS-FRS / UHF CB). A family foreign to the region adds one line ("915 MHz is the US and Australian band; in Europe it is 868 MHz"). Verdict small print: "Band names for: Americas. Change in Settings."

**D5. Verdict wording states the measured fact first, sized to the real fonts.**
Small label `TUNED FOR`, then the frequency alone in the title font (`915 MHz`, `868 - 915 MHz`, `2.4 AND 5 GHz`, `144 AND 430 MHz`: all under 284 px; two frequencies share one unit, and when one is below 2 GHz and the other above both are in whole MHz, `915 AND 2440 MHz`: decided in M0). Confidence word on its own line (`VERY LIKELY` / `LIKELY`), family name under it in the body font, frequency first with examples in brackets ("915 MHz (LoRa, Meshtastic)", "2.4 GHz (WiFi, Bluetooth)"; never "LoRa antenna"), then `Could also be`.
- Match is shown as `SWR 1.4 GOOD` with a plain sub-line "3% bounces back" (clamped: "SWR 1.2 or better", "under 1% bounces back"). Width is `2:1 WIDTH 898-934 MHz`, DipStick's existing label.
- Never "good antenna", "made for" or "2.4 only": absence above 3 GHz is worded "No dip seen from 5 to 6 GHz". With Settings > 75 ohm on, guide results say they are 50 ohm.
- Banned in guide strings (checked automatically): return loss, baseline, survey, gamma, harmonic, takes in. A harmonic is "echo of 915".
- The verdict has a row "What SWR means"; the same text is the guide's help page.
- **Result code.** Every result screen (verdicts, I8 screens, T6, T9, `STOPPED G-nn`) ends in a one-line result code in the small font that begins with the short milestone string (D10).

**D6. Graph.** Log-frequency axis, 100 MHz to 6 GHz across 296 px. One function pair maps kHz to x (from log f) and value to y; it is used by the live plot, the redraw, the landmark strip and the tap hit test. Dips go down; dashed "SWR 2" line; landmarks (144, 433, 868 or 915 by region, GPS, 2.4G, 5G).
- Up to four numbered dips, numbered left to right, the deepest preselected. Under the graph a table of the same numbers (number, MHz, SWR, GOOD / OK / HIGH) replaces a single-dip readout. Two candidates closer than 10 px: only the deeper one is numbered.
- Click moves the selection and wraps. Hold right opens the close-up of the selected dip; hold right on the close-up continues to the verdict. Tap selects, second tap opens.
- Drawing: each curve is at most 240 points (deepest value per group), sent as 32-point polylines that share their end point; nothing is drawn below 2 points. Budget 494 point values per curve, 988 on the tuning screen with two curves (limit 1,200).

**D7. Tuning runs on the guide calibration and the guide's own sweep path.**
Recipes: CUT (whip, wire, ground-plane element), SLIDE (telescopic, set screw, tunable tip: non-destructive, live view), TWO LEGS (wire dipole: fold first), CANNOT BE TUNED (sealed stick, rubber duck, board/chip: hands over to identify).
- **Estimate.** Plain wire: no length asked. Cut = 71,250/f_dip - 71,250/f_target mm (880 to 915 MHz = 3.10 mm). Loaded or coil types: length entered in coarse/fine steps (10 mm / 1 mm), then learn, under the same evidence floor as plain wire.
- **Advice.** 60% of the estimate, rounded down to 0.5 mm. If the estimate is at or above the minimum step (1 mm below 1 GHz, 0.5 mm above) but the fraction is below it, advise exactly the minimum step. Never above the estimate. Examples: 880 to 915 MHz shows `CUT 1.5 mm`; 900 to 915 MHz (estimate 1.30 mm) shows `CUT 1.0 mm`.
- **Learning may only make a cut smaller.** For plain wire and two legs, advice = min(learned-based advice, 0.8 x the formula estimate from the current dip). A learned value takes over only when the cumulative dip shift is at least 10 x the reading tolerance and the cumulative cut at least 5 x the cutting tolerance, fitted through all cuts so far. For loaded types the advice never exceeds 60% of the entered-length estimate until that floor is met.
- **Plausibility window.** Learned MHz-per-mm divided by predicted lies in 0.7-2.5 for plain wire and two legs, 0.4-2.5 for loaded types. Below it: `DID NOT MOVE`; opposite sign: `WRONG WAY` ("the dip moved away from the target"); above it: the learned value is dropped. None of these shows a cut amount.
- **Earned state expires.** A learned MHz-per-mm value and a touch-test result end with: a new target, a new kind, a new calibration, a resumed session, or a dip that left the plausibility window without a confirmed cut. On resume the first advice is again the 60% rule.
- **Third-mode check before the first advice.** The find sweep (0.6-1.4 x target, clipped to the grid) is extended down to max(100 MHz, target/5.5) on every second grid point (about 1.5 s). A comparable dip at one third (targets from 300 MHz) or one fifth (targets from 500 MHz) means "about 3 times too long: this dip is its third mode", not a cut amount and not TOO SHORT.
- **Targets below 300 MHz** (146, 156.8, 222): an element three times too long has its main dip at target/3, below the 100 MHz floor, where the third-mode check cannot look. For every such target, before any cut amount, TOO SHORT or LENGTHEN, the next dip up is tested: a ratio near 5/3 means the tracked dip is a 3/4-wave mode and the screen says `TOO LONG TO SEE` ("its main dip is below 100 MHz"). Below 167 MHz the find window itself is clipped at 100 MHz, so slide types also start with "push it all the way in, then lengthen".
- **Through a cable.** T4 asks whether a cable sits between PORT 1 and the antenna. If yes: SWR is labelled "through the cable: the real figure is worse", and the four SWR-based stops (ON TARGET, RIGHT LENGTH, GOOD ENOUGH, CLOSE AS IT GETS) are replaced by one: `ON FREQUENCY`, when the dip is within 0.3% of the target or the next cut is under the minimum step (2 dB of cable makes SWR 1.9 read 1.5). TOO SHORT is unchanged.
- **One function decides the outcome.** It is called only for a job that reached DONE. A tuning job that ends in STOPPED (cancel, deadline, USB) returns to T4 on the first round, otherwise to the previous advice screen unchanged, with "Stopped. Nothing was changed."; it never shows a cut amount. Order, first match wins, numbers always shown under the word: calibration invalid or rough; `NO DIP FOUND`; `NOT STEADY` (two readings differ by more than max(0.3%, 5% of the dip's SWR-2 width) or 0.03 in reflection size); third mode or `TOO LONG TO SEE`; `WRONG WAY` / `DID NOT MOVE`; `FAR OFF TARGET` (more than 25% below); `ON TARGET` (SWR at target 1.5 or less); `RIGHT LENGTH` (on frequency, SWR stuck above 2: not a length problem); `TOO SHORT` (dip above target by more than 0.3%: never cut); `GOOD ENOUGH` (SWR 2 or less, next cut under the minimum step) / `CLOSE AS IT GETS` (same, SWR still high); otherwise the cut amount. A cut amount also needs a cut-able type and no failed touch test.
- **Touch test and grip test** return QUIET / NOT QUIET / CANNOT TELL / STOPPED, decided by counting conclusive comparisons (two flat readings are CANNOT TELL, never QUIET). Only NOT QUIET blocks cut amounts, and only a later QUIET or the expiry rule lifts it; CANNOT TELL and STOPPED change nothing. The test refuses to start, with the reason, when there is no steady dip. T9 reports a pass only for QUIET.
- **Choosing.** On every guide choice, a tap on a row that is not highlighted only moves the highlight; a tap on the highlighted row or hold right chooses. A tap is not taken until a new guide screen has been on the panel for 0.7 s, so the second of two quick taps on one row does not answer the next question unread; the tap that stops a measurement is taken at once (decided in M0 from the simulator's nominal timing; M1 tries the figure on the unit). On steps that record something (cut confirmation, keeping a failed calibration, Stop here) the first choice only arms it and shows "again to confirm".
- **Cut confirmation** rows: `I cut that much: measure` (default), `I cut a different amount`, `Stop here`.
- **Live view (slide types):** 21-point sweep; only a band of the screen is redrawn, so it updates as fast as the strip redraw allows (expected about three a second; M1 measures it). It ends after the current sweep on a jog click, a jog hold or a tap on the drawn DONE key; a tap anywhere else is ignored (the user handles the unit while it measures). Text: "Adjust, let go, read". The GOOD / OK / HIGH word, the direction cue and "Best so far" change only when two consecutive updates agree.
- A new session highlights the last target. Kind and identify answers are never pre-selected.
- Target presets are one list for all regions; the region only reorders, with two exceptions: in Region 1 the 2 m row is 145 MHz (146 is the band edge there), and in Region 3 the 915 row is "915-928 MHz" with target 921.5 MHz. No 446 or 477 preset.
- Tuning above 3 GHz is refused honestly (1 mm is 84 MHz at 2.4 GHz already).

**D8. UI and code structure.**
- **Step engine.** One new view `V_GUIDE`, one new screen type `DT_SCR_GUIDE` with three kinds: CHOICE (rows plus a note that follows the highlight), CARD (info, warning, verdict, number entry, Unit check, numeric page), GRAPH with a state line (HANDS OFF n, MEASURING n / N, LOOKING CLOSER, READY). Measuring is a state of the graph screen, not a screen of its own: the model points at the trace and a count of valid points, so any full redraw reproduces the partial trace and direct `lv_fill` drawing is only the per-point fast path. OPEN/SHORT/LOAD reuse the existing `DT_SCR_CAL_STEP` drawing (hard-wired to three steps); the empty-port step and the "nothing else fitted" text are guide cards.
- **Measurement jobs, not blocking loops.** A measurement is a job {phase, point index, deadline} owned by `guide_port.c`. While the guide owns the radio, `dipstick_poll` calls `gd_poll()` in place of the background `sweep(true)`. `gd_poll` measures from the saved index until the phase ends or input is seen, then returns to the main loop. It returns on input as the existing sweep does (the `input_poll()` call at the end of each point in `sweep`, `dipstick.c`), but unlike that sweep it resumes; the existing one restarts at point 0. Every pass that measures therefore begins with `lv_sweep_begin()` (the main loop's temperature tick reconfigures the ADC between passes), and `completed` is forced false while the guide owns the radio.
  - Phases: WAIT_RELEASE, COUNTDOWN, SURVEY, RETAKE, CLOSE-UP 1-4, SECOND_READ, FIND, THIRD_MODE, PIN_CHECK, LIVE, CAL_CHUNK (measure, check and flash write in one pass), DONE, STOPPED.
  - `dt_ui_input` stays the only decoder of jog and touch. In a busy phase every guide handler means cancel. The guide's hook in `dt_touch` is its first statement, ahead of the title-tap help test (`dt_ui.c:2006`) and the key-row test: while a job is busy a tap anywhere on the panel is a cancel and help does not open. LIVE is the one exception (D7).
  - Decided in M0, proven in M1. If M1 shows a problem, calibration passes alone fall back to a blocking loop that keeps every rule of section 3 inside it: raw-level jog test and enumeration wait before every point, cancel on a new press, a deadline at every point, and on every exit the input state is re-armed (`key_wait_up`, `touch_down`) so the cancelling press is not read again as a select.
- **One leave point.** Every step change goes through `gd_set_step()`: it ends a running job, switches RF off and sets averaging back to automatic (the setting is global; a missed path would silently change Antenna Check). The "guide owns the radio" flag survives opening help and is cleared in `dt_go` when leaving for any other view. `dipstick_erase_all` (console `erase`) first ends a running job as STOPPED and marks the guide calibration and both state records as absent in RAM, then erases.
- **Fonts** (our font file is byte-identical to EasySA's, so no regeneration):

  | Text | Font | Rule |
  |---|---|---|
  | Headline, frequency, D7 outcome names | title 28 px | letters, digits, space, `% - . :` only; 284 px at most |
  | Question and instruction headings, the whole state line, "Check the three parts", `GUIDE STOPPED` | big | full ASCII, so `?` and `/` are allowed |
  | Family name, Could also be, 2:1 WIDTH, body text | body | wrapped by `gd_wrap()` |
  | Soft keys, "DIP 1 OF 2", dip numbers, Unit check rows | bold body | upper case and digits only |
  | Legend line, small print, result code | small | - |

  Fixed headlines are checked at the font they are drawn in, without fallback. Every run-time composed line goes through `gd_fit(text, width, font, fallback)`, which falls back to the smaller font when a glyph is missing or the text is too wide. Body text is one constant string per step with `\n` between paragraphs, drawn by `gd_wrap()` (27 lines adapted from EasySA). Guide code formats text only through one bounded helper (pointer plus end).
- **Banner.** One warn-coloured line above the legend, filled by one function for action-needed conditions only, in this order: USB state that will refuse the next measurement, battery below the calibration threshold, calibration aged or temperature moved. Result qualifiers (75 ohm, through the cable, rough calibration) stay as fixed lines of the result screens.
- **Legend and help.** Every guide screen draws one small legend line above the keys ("Jog: click = move . hold right = OK . hold left = back"); while a measurement runs the same line reads "Tap the screen to stop" (a jog click also stops it but is not advertised). The existing help page is wrong for this unit (it describes a push and auto-repeat) and gets a corrected paragraph under `DT_LITEVNA`. Guide screens leave the status-bar calibration cell hidden. With the screen turned half a turn, the hold direction is flipped to match (one port line in `btn_check`, checked on the unit in M1).
- **Connection picture.** I3, the calibration gate and the pin-test row show a chain of three boxes, PORT 1 - ADAPTER - ANTENNA (about 25 primitives, pattern from EasySA). The connector-end pictures on I1 are drawn from scratch.
- **Partial redraw.** `gd_render_rows(y0, y1)` re-renders one band of rows after a full render of the same step; used for the live view and the state line. The band's position is one pair of constants shared by the drawing code and the caller.
- **Files.** `vna_modules/dt_guide.c` (flow, included by `dt_ui.c`), `dt_guide_scr.c` (drawing, included by `dt_screens.c`), `dt_guide_math.c` (pure C, a separate compilation unit: correction, dip finder, classifier, cut arithmetic, all thresholds in one table), `dt_guide.h`, `LITEVNA64/guide_port.c` (grid, jobs, flash; included in `dipstick.c`), `LITEVNA64/lv_input.c` (the existing jog and touch helpers `btn_check`, `btn_wait_release`, `touch_sample`, `touch_check`, `input_poll` moved out of `dipstick.c`, written against `lv_keys`, `lv_touch_raw`, `lv_ms` and `lv_sleep_ms` only, so the simulator compiles the real ones; included in `dipstick.c`, like `guide_port.c`). Feature macro `DT_GUIDE`.
- **Build switch.** `compile.sh` takes `GUIDE=0|1` (default 1); `DT_GUIDE` and the guide sources are added only with `GUIDE=1`. Output names carry the variant and build id, so no build overwrites another. Changes that also alter the existing screens (the let-go wait, the half-turn line, the corrected help paragraph, the `stop()` text, the wider `erase`, the move to `lv_input.c`, build identity) are separate commits before the first guide commit and are in both variants. Everything else outside the new files is inside `#ifdef DT_GUIDE`. The `GUIDE=0` image is the rebuildable fallback; the recovery known-good stays the released V0.1 file.
- **Shared-file diff:** about 19 hook sites and 60-70 lines in `dt_ui.c` (five are edits to literal tables: `labels[]`, `dt_menu_notes[]`, the `M_` enum, the START HERE expressions, `dt_ui_enter`; these are the expected rebase conflicts; also the guide help case, the busy-tap line in `dt_touch` and the region texts), about 15 lines in `dt_screens.c/.h`, 4 lines in `dt_gfx.c/.h` (usage counters).
- **Port changes outside the new files** (named by function, since line numbers move): `dipstick_poll` in `dipstick.c` (job hook, at its `sweep(true)` call), `dipstick_erase_all` (erase the guide range too), `stop()` text (it still points to stock firmware); `board.c` gains `lv_measure_s11_khz` (also returns the reference level), `lv_rf_off`, `lv_usb_state` and `lv_temp_mv`.
- **Main menu:** new first row `Antenna Guide` (10 rows keeps two note lines). Four guarded changes: the first-run note says "New here: open Antenna Guide"; whenever no range calibration exists (fresh unit, or only a guide calibration) the Calibrate row shows a neutral value in the normal colour instead of START HERE, and the status-bar NO CAL cell is hidden on the menu; the power-on highlight is Antenna Guide when no range calibration exists.

**D9. Persistence.** Guide region: bank A 0x08060000, bank B 0x0806A000, state 0x08074000-0x08075FFF. `config_t`, `properties_t`, `dt_saved_t`, band indices and `STORE_SIZE` unchanged, so existing calibrations, saved results and the touch map stay valid. A downgrade to V0.1 ignores the area.
- **State records** (last result; tuning session) each use two alternating sectors with a sequence number, written with the same header-last helper as the calibration banks. A power cut leaves the previous record valid. Written at the end of a result or a cut step, never on every change.
- **Facts, not conclusions.** The last-result record stores dips in kHz, depths, widths and the answers; no family id and no confidence word. The family line is recomputed on display with the current table and region. The session stores recipe id, target, cuts and readings, never a step number.
- **Validated on load.** Magic, checksum, record version, table revision, then the range of every field. The table revision (`GUIDE_TABLE_REV`) covers every list a record indexes (shape, connector and length answers, recipes); a `_Static_assert` on each list's row count forces a bump when rows change. Any mismatch reads as "none" (no last result, session not offered); never a wrong verdict.
- `guide_port.c` reaches flash only through two wrappers that refuse any address outside [GUIDE_BASE, GUIDE_END). `_Static_assert`s tie GUIDE_BASE to the end of the slots and GUIDE_END to the fence. The existing fence alone would not stop guide code erasing the user's slots.

**D10. Build identity.** Today six different images all show "V0.1" on About, the data-eraser build among them, and `lv_flash.py` neither identifies nor verifies what it sends.
- About shows a short milestone string (`V0.2-m1`, 11 characters at most, enforced by a `_Static_assert`; one source in `compile.sh`) and, since the review of M0, the build id on a line under it, because until M1 there is no Unit check to show it and the console does not open from Windows 11. The console tag and Unit check add the git short hash, a dirty mark and the variant (`-guide`, `-noguide`, `-eraser`, `-info`). Dirty is tested with `git status --porcelain -- LITEVNA64 vna_modules`, which also counts new untracked files.
- Unit check shows `BUILD ...` and `IMAGE CRC ...` (CRC32 the unit computes over its own image), plus `BOOT CRC`, the bootloader vectors and the option bytes as this unit's fingerprint. The row font has upper case only, so all hex is printed in upper case and `lv_flash.py` prints the same form.
- `compile.sh` writes a `.sha256` beside each image; `flash` verifies it when present and refuses on a mismatch.
- `lv_flash.py` gains `check --file` and `--list`: it reads the tag inside the file and prints tag, kind, size, CRC32 and SHA-256; refuses eraser and unknown images without an explicit flag; prints the port's VID:PID before sending anything and refuses any port that is not the bootloader's. Recorded from the test unit: bootloader `04b4:0008`, running firmware `1209:0001`; `--force-port` is the way round for a unit that shows another id. The six pre-V0.2 files (released V0.1, build V0.1, V0.1-2g4, edgefix-test, Info, Eraser) all carry the same tag, so they are named from a SHA-256 table inside the script; an untagged file that is not in the table is unknown.
- **Evidence.** A bench session counts as evidence only if its first photo is Unit check with a BUILD line that carries a hash and no dirty or `nogit` mark; the milestone string in each later result code ties that photo to the session's build.

## 3. Safety rules built into the code

1. **Every action runs with the jog released.** The wait is in the port's `btn_check`: at 600 ms it draws a small "let go" cue and waits, with a deadline, for the jog to read released. Released in time: it returns the select or back event. Deadline passed: it returns nothing and stays disarmed until the jog has been let go, so nothing ever runs with the jog held. One port-only change covers every select and back on every screen. (Hold-right fires while the jog is still held; a fault at that moment is the ROM-loader path.)
   Job work is covered separately: `gd_poll` tests the raw jog level (never `input_poll()`, which hides a jog still held from the starting hold) at the top of every pass and before every point, erase, write and DONE-phase computation, and returns at once while it is down.
2. **Before a measurement:** the jog release is never skipped (a WAIT_RELEASE that reaches its deadline ends in STOPPED, never in COUNTDOWN); touch release is awaited for at most 2 s, and a panel stuck "pressed" is ignored as a cancel source for that run. Then a "HANDS OFF 3" countdown: one per chained measurement, only for sweeps of more than 100 points (survey, calibration standards, find sweep; not the antenna-off check, close-ups or the live view).
3. **Cancel is a new press or tap** (an edge decoded by the existing input code), never a raw level; the live view is the one exception (D7). On screen: "Tap the screen to stop".
4. **Each job phase has a point counter and a deadline.** The deadline is checked before every point and inside every inner loop (enumeration wait, retries, retake, flash), and each of those loops also has its own iteration cap. A check per pass alone is not enough: one pass can last 9.4 s, and the watchdog is fed by every helper, so it cannot catch a hang in guide code.
5. **Breadcrumb.** A port-owned `.noinit` record (magic, step id, phase, point index) is set on entry to every `gd_poll` pass and every guide select, back and touch handler, and cleared when that call returns. It is never left set while control is in the main loop. If it is set at start-up, the guide home and Unit check show "Last run stopped in step N: switch off and on once".
6. **No guide error path resets the chip.** Two tiers, both switch RF off before drawing: (a) a deadline, a failed flash write or a failed self-check ends on a normal result screen `STOPPED G-nn` with BACK; (b) state that cannot be trusted (stack canary, internal assert) ends on a full screen drawn with the port's own text call (the display list cannot be trusted at that point), `GUIDE STOPPED` / `G-nn` / "Let go of the jog. Switch off and on.", and then loops feeding the watchdog. Guide functions that format text into local buffers carry a stack canary (`-fstack-protector-explicit` in the LiteVNA build only; handler adapted from EasySA, 15 lines). M0 link guard: the map shows `__stack_chk_guard` and `__stack_chk_fail` coming from `dipstick.o` and nothing from libssp or libc.
7. **RF output is on only while a job phase that measures is running.** DONE, STOPPED, every deadline or error exit and `gd_set_step` switch RF off and set averaging back to automatic. So RF is off on the READY graph, the advice screen and every question, instruction and verdict screen.
8. **USB.** The real hazards are (a) a host that was seen but never configured the device: the main loop hands over to the bootloader after 10 s, on any screen, with no jog check (`aether/main.c:183`); (b) the enumeration watchdog, which runs inside every helper and resets the chip after two failed restarts. The port keeps its own "ever configured" latch, set from `usb_configured()` at every `dipstick_poll` entry. Measurements are refused when a host has been seen and the latch is clear, or an enumeration is in progress (`lv_usb_busy()`), with the text "Switch off, unplug USB, switch on" (only a power cycle clears the host-seen flag). The gate is tested at job start and on every pass; if it turns true mid-job the job ends as STOPPED. While a host has been seen and the latch is clear, `dipstick_poll` does not return to the main loop while the jog is down. A configured host (PC charging) is allowed. Every guide sweep carries the same enumeration wait as the existing sweep.
9. **Battery gate.** Calibration is refused when the reading is above 0 and below `GUIDE_MIN_BATT_MV` (starts at 3500; a reading of 0 means unknown and does not block), checked before the first erase. Header-last writes make a power cut read as "not calibrated".
10. **Build guards.** `aether/` byte-identical and first in link order. Guide functions go in their own section after the existing code; the build asserts that the existing code still ends below 0x08020000 and that the stack reserve holds, and prints guide code size and the ten largest guide stack frames (`-fstack-usage`).
11. **Flashing routine for every build:** `check_lv.sh` prints PASS; `lv_flash.py check --file`; switch on with the jog pushed in and let go as soon as the bootloader port appears; `flash --dry-run`, `flash`; hands off until the menu shows; Settings > About must show the build id the script printed; from M1 on, photograph Unit check: BUILD and IMAGE CRC must equal what the script printed (pre-V0.2 files are confirmed by the name `check` printed and the screen named in M0.5). Never send anything to a device that shows up as 2e3c:df11.

### 3b. Port safety text (fixed strings, on the contact sheets)

- I0 and T0: "Take the antenna off its radio or router first. Never connect PORT 1 to a radio, a router, a TV socket or anything with power: it destroys the tester." and "The tester cannot tell if something is powered. It will not warn you."
- I3 shows both sentences in full whenever I0 was skipped in this run (a guide calibration exists). It shows the short form ("never a radio, a router or anything powered") only after I0 was shown.
- T4: "Unplug the antenna cable from the radio and put that end on PORT 1." and "Long wire or outdoor antenna: touch its centre pin to the metal shell first."
- No power, voltage or dBm figure anywhere: the LiteVNA's damage level is undocumented.

## 4. Identify flow

| # | Screen | What the user does |
|---|---|---|
| G0 | Guide home: What is this antenna / Tune an antenna / Calibrate again / Unit check / How to use. | Picks one. |
| I0 | You will need (only when no guide calibration exists): the three kit parts, an adapter if the plug has a hole; the port safety text; one sentence on the jog and on "tap twice to choose". Row "I do not have the three parts" names what to buy. | Reads. |
| I1 | Check its connector: picture rows, PIN or HOLE, nut or outside thread. Four outcomes: fits / HOLE with a nut = RP-SMA, needs an RP-SMA female to SMA male adapter ("It will not connect") / HOLE with outside thread = needs a male-male coupler / PIN with outside thread = needs a reverse adapter, never a coupler (pin against pin). Confirm rows read "I have the adapter". The RP-SMA warning also offers "Measure without it". No adapter = "Stop here for now". | Picks one. |
| I2 | What shape is it: stick, rubber stub, bare whip, coil, blade, mushroom, "on a cable: small puck or box (GPS)", "on a cable: whip on a magnet base", other. Puck = "Cannot test this one" (amplifier inside). | Picks one. |
| C | Calibration gate, only if none saved: OPEN, SHORT, LOAD, empty port. Nothing else on PORT 1. | Four MEASURE presses. |
| I3 | Screw it on PORT 1, with the box-chain picture and the port safety text. First line: "Look into both connectors: one side needs a PIN, the other a HOLE." Says when to fit the adapter. | Hold right = MEASURE. |
| I4 | The graph screen in its measuring states: HANDS OFF 3, MEASURING n / 767 with the trace growing, LOOKING CLOSER. About 15-21 s in all. | Watches. On screen: "Tap the screen to stop". |
| I5 | The same screen, READY: numbered dips, the table under the graph. | Click = next dip. Hold right = close-up, then verdict. |
| I6 | How long is it (length classes), only when it could change the answer. | Picks one. |
| I7 | Verdict: TUNED FOR / 915 MHz / VERY LIKELY / family / Could also be / what this cannot tell. Rows: Tune this antenna, Grip test, What SWR means, Measure again, Done. | - |
| I7w | Weak dip (4-6 dB): pin line first, then the frequency line, no confidence word. | - |
| I8a | NO DIP FOUND, before the comparison (adapter declared): pin line first. Row: "Unscrew only the antenna, leave any adapter on: MEASURE". | Hold right. |
| I8b | NO CONTACT (reads the same with the antenna off, or equals the stored empty port): pin first, then tightness, then bent pin. | Fix and measure again. |
| I8c | NO DIP FOUND, after the comparison (differs from antenna-off: signal goes in and all comes back; broken, or made for outside 100 MHz-6 GHz). | - |
| I8d-h | Reads as a short / NO CLEAR DIP / absorbs everywhere / "That is the cable" / Calibrate again. | - |
| I8i | Check the three parts (a second Calibrate again straight after a fresh calibration). | - |
| I8j | Main dip is below 100 MHz (comb seen, D4 step 3). | - |

Counts: on a calibrated unit with a plug that fits, 5 hold-rights to the graph (main menu row, G0 row, connector, shape, MEASURE) and 7-8 to the verdict; one more with an adapter. On a fresh unit, 12-13 (one more with an adapter) and seven screw operations.

## 5. Tune flow

| # | Screen | Notes |
|---|---|---|
| G0 | Guide home | as above |
| T0 | You will need (cutters or a file, a ruler, the mount; the kit parts if not calibrated); port safety text / resume a stored session | - |
| T1 | What kind is it | cut / slides / two legs / sealed / board or chip / not sure (three picture rows, then one of the kinds). Sealed and board end here, before any calibration. |
| I1 | Check its connector (skipped when arriving from an identify verdict) | same screen as identify |
| T2 | Tune it for what | preset rows (433, 868, 915, 1090, 2.4 GHz, 146 (145 in Region 1), 156.8, 462.6; order by region) or jog-walkable number pad, 100-3000 MHz |
| T3 | Any coil in it | plain = no length asked; coil = small steps, coarse/fine length |
| C | Calibration gate, only if none saved | - |
| T4 | Set it up for real. First line is the pin line. On its mount, with its ground. Asks: is there a cable in between? | - |
| T5 | Finding the dip (graph screen in its measuring states) | find window, third-mode check, close-up, second read |
| T6 | Advice: CUT 1.5 mm / EACH LEG 1.5 mm / SHORTEN 4% / one of the D7 outcomes | graph with target line and the previous curve under it |
| T7 | Live view (slide types) | D7 |
| T8 | Touch test (optional): hold the cable, measure again | NOT QUIET blocks cut amounts |
| T9 | Finished: target, dip now, SWR at target, started at, cuts | - |

## 6. Test strategy

1. **Simulator (WSL gcc, about 4 s per run).** New LiteVNA configuration that runs the real `dt_ui.c` flow, never hand-filled screen models. The real `guide_port.c` and the real `lv_input.c` are compiled against a stub board: raw-signal model with 1.13 ns delay, steps at the divider and gain edges, noise, spikes; RAM-backed flash that asserts the guide address range and cuts power after every write call of a redo; scripted key and touch levels against a clock that asserts no long gaps and no `gd_poll` work of any kind with the jog down. It asserts that averaging is automatic whenever the view is not the guide or no job is running, and that RF is off whenever the guide owns the radio and no job is in a measuring phase. The simulator steps `gd_poll`, so mid-sweep frames come through the normal path. The whole configuration is built with ASan and UBSan; that is the main defence against overruns in guide text code, the stack canary is the second. No `-m32` build is needed: `dt_ui.c` already sizes the display-list memory so the 64-bit simulator has exactly the unit's limits. The simulator passes a fixed build string and a placeholder hash that contains hex letters, so golden hashes do not change per commit and the glyph check exercises the letters.
2. **`dt_guide_math.c` harness.** Built with `-Wall -Wextra -Werror -Wdouble-promotion -Wfloat-conversion -fsingle-precision-constant -ffp-contract=off` and the sanitizers; the firmware compiles the same file with `-Wdouble-promotion -Wfloat-conversion -ffp-contract=off`, so both sides round alike. Named cases, fixed seed, one PASS/FAIL line each. Every entry point returns a status and leaves its outputs untouched on refusal; each refusal case asserts that. The harness includes the single threshold table, never a copied constant, and no case sits within one rounding step of a threshold.
3. **Synthetic cases.**
   - Identification: single resonances at 433/868/915/1090/1575/2440/5500 MHz, narrow 433 helical and GPS patch at Q 150 (must not read as open), dual-band, cellular, whips at 146, 433 and 750 MHz with their odd-harmonic combs, a 95 MHz whip with no fundamental in range, cable ripple, open, open with kit error to 1.16 (must reach the pin test, not Calibrate again), open behind an adapter, short, load, spike, survey cancelled at point 1, each wrong-part order (also caught at chunk 1), two classifier cases per region and "no family disappears when the region changes".
   - Tuning: converge, 880 to 915 (shows CUT 1.5 mm), 900 to 915 (minimum-step case), 842 to 915 with a cut smaller than confirmed, wrong way, not steady, too short, poor match, third mode at 915 and 2440, 146 MHz with a 1.2 m element, 222 MHz with a 1 m element, through a lossy cable with the dip on target, a pairwise conflict case for each neighbouring pair of outcomes, touch test with two flat readings, a find job stopped half-way.
   - Input: start by tap with the finger held, cancel by click, cancel by tap, tap on the title and tap between two keys during a survey (both stop it), panel stuck pressed, jog never released (deadline: nothing runs), host seen but not configured, battery reading 0, 3499 and 3500 mV.
4. **Automatic text checks** (a link-time wrapper around `dt_text` in the simulator; no edit to the graphics code). Per screenshot it counts characters whose glyph is missing, text that leaves the screen, and text below the key row. The run fails on any count for guide screens, over every run-time combination (confidence x family x frequency format) and with every optional line switched on. Every D7 outcome name is checked at 284 px in the title font without fallback. Also checked: legend line present, banned words absent, every headline and G-nn code listed in `LITEVNA64/doc/guide-headlines.md`.
5. **Display-list budget.** Each guide screen kind is rendered once in its fullest form; the run prints primitives / point values / text bytes and fails above 90% of 150 / 1,200 / 2,020.
6. **Contact sheets.** Screenshots are named by this plan's screen ids (`I1_connector`, `I5_graph_two_dips`, `T6_cut`), each tile labelled with id and build id; the LiteVNA golden file is keyed by the same names and the H4 golden file is untouched. A strip-updated frame is compared with a full redraw of the same state. Reviewed by the user before each flash.
7. **One script.** `tools/sim/check_lv.sh` runs every simulator, harness and text check and ends in one PASS/FAIL line. It is the only place the compiler flags are written.
8. **Other builds unchanged.** The `GUIDE=0` image is compared byte for byte with an image built in a separate git worktree from the reference commit (same toolchain, `SOURCE_DATE_EPOCH` set, build id forced to one fixed string for both; the console tag embeds date and time today). The reference commit is the last one before the first `DT_GUIDE` line; the port changes that touch existing screens are committed before it (D8). For each other build's flags, the shared units are compiled before and after without `-g` and the objects compared. Plus the H4 golden screens and the V2/FV2 simulator runs.
9. **On the unit: Unit check.** Numbered rows, one value per row, at most 14 rows per page (photos are referred to by row number): build, image CRC, boot CRC, bootloader vectors, option bytes, ms per point, full and strip redraw time, levels per octave to 6 GHz, stack high-water mark, largest display-list use and a sticky OVERFLOW flag, USB host / configured, battery in volts, breadcrumb. In M1 the values are raw; from M2 each row carries PASS / CLOSE / FAIL with a cause word. PASS means "parts read consistently, level above the floor", never "accurate".
10. **Numbers off the unit.** If the console is reachable, a console trace dump (refused while a job is running). Either way, M2 adds a numeric page that can be photographed and typed into simulator fixtures: for the last corrected survey, per octave the lowest and highest reflection size and the share of points under 2 dB, plus a 32-point decimated trace; M3 adds the dip table.

## 7. Milestones

| | Deliverable | User's part |
|---|---|---|
| M0 (PC only) | Base stays `litevna64`; rebase onto upstream is a separate change after release. Commits in order: 2.4 GHz band, simulator LiteVNA configuration, build identity (D10) with `lv_flash.py check` and `--list`, port changes that touch existing screens (`lv_input.c`, let-go wait, help paragraph, `stop()` text), then the guide with `GUIDE=0/1`. Step-engine skeleton with every screen as static text; job engine; stub board; the whole configuration under ASan/UBSan; math harness; text and budget checks; `guide-headlines.md` (one row per headline and G-nn code, grown with each milestone); flash wrappers and static asserts; link guards, canary, stack-usage report; named contact sheets; `check_lv.sh`; guide-off image proof. | Review the first contact sheets (wording, order of questions). Answer section 9. |
| M0.5 (no new code) | Recovery drill, console probe and bootloader backup, before any new code is flashed. | Calibrate one existing range. Free test first: open the COM port from Windows with no port set-up and send `version`. Then switch on with the jog pushed in, let go when the bootloader port appears, and write its COM port and VID:PID into this plan. `check`, `--dry-run`, `flash` the existing Info build: its screen cannot be mistaken for DipStick, so it proves the flash took. Photograph it (boot CRC, vectors, option bytes: this unit's fingerprint). Console probe on the Info build (it does not sweep): Windows first, then usbipd-win into WSL. If the console opens: dump the bootloader and option bytes; keep the file, outside the repository, only if its CRC32 equals the boot CRC on the Info screen. If the unit drops into Zeenko's bootloader after 10 s, power-cycle and retry. Bootloader again; `check`, `--dry-run`, `flash` `release/LiteVNA64_DipStick-V0.1.bin` (118,532 B, SHA-256 77785c1c...785b9 as in `release/SHA256SUMS.txt`; not the file of the same name in `LITEVNA64/build/`, which differs). Confirm the main menu shows and the calibration survived: that file, identified by its SHA-256, is then the known-good. |
| M1 | First new-code flash, kept small: Unit check page (raw values), `lv_measure_s11_khz`, raw survey to 6 GHz as a job with live trace, countdown and cancel; the let-go wait (rule 1), RF off outside measuring (rule 7), the USB refusal with its banner line (rule 8), breadcrumb; a marker record in the first state sector (0x08074000) written through the D9 wrappers under its own magic. Flashed in two variants in one session (with and without 40 KB of padding ahead of the fonts) to measure the redraw penalty of font data beyond 0x08020000. Gate: the same code passes `check_lv.sh` first. | Photograph Unit check with nothing, OPEN, SHORT, LOAD, and with USB plugged into the PC, hands off the jog (an unconfigured host restarts the unit after 10 s). Compare the battery row with a multimeter. Input checks: jog start/tap cancel, tap start/jog cancel, cancel by a held press, cancel during a redraw, hold right and keep holding (nothing may start), the same with the screen turned half a turn. Survey the LOAD twice, once untouched and once with a finger resting on the panel (one return to the main loop per point): Unit check shows the largest difference between the two traces. Re-flash and confirm the marker survived. |
| M2 | Guide calibration (storage, hygiene, wrong-part check, empty-port step, self-test), corrected survey, numeric page, Unit check with PASS / FAIL, battery gate (rule 9), first-minute and 10-minute refusals, the aged-calibration and temperature banner. Decision point: grid density, top frequency, open and over-unity thresholds, kit model yes or no. A repeat flash is expected. | Calibrate with a stopwatch. Swap parts on purpose to see each warning. Photograph graph and numeric page for: LOAD, OPEN, SHORT, empty port, the WiFi-looking stick with and without adapter, the adapter alone, one or two known antennas. |
| M3 | Identify, facts only: connector and shape questions, attach screen, graph with numbered dips and table, close-up, antenna-off check, the "At 915 MHz usually: ..." line from the band edges, dip table on the numeric page. No scoring yet. | Review the storyboard. Run it by jog only and by touch only on every antenna to hand, held and on a table: this is the bench corpus. |
| M4 | Classifier and verdicts, region wording, every branch, adaptive length question, last result (replaces the M1 marker), the "What SWR means" page. The rows "Tune this antenna" and "Grip test" stay hidden until M5 and M6. Thresholds set from M3 data; a repeat round is expected. | Identify 5-10 known antennas, including some not used to set thresholds; answer the connector question wrongly once; loosen the antenna; try the LOAD. |
| M5 | Tune: cut and slide recipes, target entry, find/third-mode/close-up, the outcome function, learning, live view with strip redraw, touch test. Two sessions. | Tune a sacrificial wire on an SMA plug to 915 or 433 MHz, then a second wire; try a telescopic whip at 146 MHz. |
| M6 | Two-legs recipe, grip test, session resume, help page. `LITEVNA64/doc/Antenna-Guide.md` with about 10 figures taken from the simulated flow. README: "Before you start" (connector table, the warning, what the guide never changes), the headline table from `guide-headlines.md`, "What the guide cannot tell you", "Reporting a problem" (a photo that includes the result-code line), what is kept over power-off, and a status line naming the last build that ran on the unit. V0.2 on the fork. | Full checklist; hand the unit to a non-expert and watch. Thresholds may still change after this. |
| M7 (optional) | Tuning below 100 MHz through the existing presets; cable-end calibration; lead-loss check; guide calibration as fallback for Antenna Check and Tune Mode; console screenshots (no live viewer, no remote control). | - |

Size: about 60 screen variants, a new calibration system and a classifier with no corpus yet. Expect 12-16 flashes and 10-12 bench sessions of 20-40 minutes.

Repository rules carried into M0: one change per commit; commit subject and "tested on" body in the repository's style; GPL header on each new file, with a credit line where code is adapted from EasySA (OE4JHW, GPL v3 or later); no local paths or personal details; a nested `LITEVNA64/.gitignore` with `!*.py` and `!doc/**/*.png` (the root file would silently drop new tooling and figures); `LITEVNA64/README.md` lines on the shared-file diff and the data-flash range updated.

## 8. Main risks

- **Bricking.** Covered by section 3 and M0.5. Not verified: which jog contact triggers the ROM loader (the push may be wired to BOOT0 and cannot be read by the port). A bootloader backup, if M0.5 gets one, helps only together with SWD access.
- **Above 3 GHz may be weak on this unit.** M1 measures it before anything depends on it; fallback is a 3 GHz top with honest wording.
- **Calibration accuracy is set by the kit, not the grid.** A cheap open and load make a total reflection read 0.86-1.16 at 3 GHz. M2 measures it; fallback is the kit model.
- **What an RP-SMA plug on the SMA port really reads is unknown.** The antenna-off comparison does not depend on it; M2 measures it anyway.
- **Wrong verdict stated too confidently.** No corpus exists yet. LIKELY needs a clue beyond the frequency; otherwise the screen only says what the frequency is usually used for.
- **A wrong cut cannot be undone.** Outcome order in D7; learning may only reduce a cut; third-mode and 5/3 checks; never above the estimate; sealed types refused; a stopped job never shows a cut.
- **Hand and ground effects** move ground-dependent antennas by several percent on a bare unit; mounting text, grip test and confidence caps, not eliminated.
- **Resumed measurement passes have no precedent in the port** (the existing sweep always restarts at point 0). The main loop's housekeeping between passes may disturb readings. M1 measures it with the two LOAD surveys; fallback is a blocking loop for calibration only.
- **Font data moves past the zero-wait limit** as the image grows; the read penalty is unmeasured. M1 measures it; fallback is placing the three text fonts directly after code.
- **Rebase conflicts.** The fork is 27 commits behind upstream; five literal-table edits in `dt_ui.c` are the expected conflict points.

## 9. Questions for the user

1. Is PORT 1 an SMA socket (thread outside, hole in the middle), is it marked on the case, and are the three kit parts SMA plugs with pins?
2. Which parts are to hand: RP-SMA female to SMA male adapter, SMA male-male coupler, known 433 / 868-915 / 2.4 / dual-band antennas, a handheld-radio antenna, a telescopic whip that reaches 146 MHz, a few SMA plugs with wire to sacrifice, a multimeter?
3. Is the WiFi-looking stick a bare RP-SMA plug (nut with a hole)?
4. Which firmware file is on the unit now, and was the V0.1-2g4 build ever flashed?
5. Length is asked only when it can change the answer (after the measurement). Acceptable, or always ask?
6. Tuning below 100 MHz (HF, CB, 6 m) in the first release, or later?
7. `Antenna Guide` as the first main-menu row and the power-on highlight?
8. Try the console in M0.5 (Windows, then the Info build, then usbipd-win, which needs admin)? It is the only way to save a copy of the bootloader and to get traces off the unit.

## 10. What EasySA changed in this plan

EasySA (github.com/AlpineRadioWaves/EasySA, by OE4JHW, GPL v3 or later, version 0.27) replaces the tinySA Ultra's menus with task screens "in the spirit of NanoVNA-DipStick". Its font file is byte-identical to ours and its graphics layer differs by about 15 lines, so it is 27 versions of experience inside exactly our font limits (and a smaller display list). Five readers studied it; a sceptic checked every recommendation against our source. Of 39 recommendations, 38 were adopted (37 of them only after correction) and one was rejected.

| Lesson | Where it landed |
|---|---|
| No measurement owns a wait loop; procedures advance one step per pass of the main loop | Measurement jobs (D8, section 3 rules 1-4) |
| "Measuring" is a state of the result screen; a direct draw is wiped by the next redraw | One graph kind with a state line, trace in the model (D8) |
| Opening the keypad keeps the task's hardware state; one leave point | `gd_set_step` and the radio flag (D8) |
| Peaks numbered on the trace with a table of the same numbers below | Dip table under the graph (D6) |
| Long traces as chunked polylines sharing their end point | Drawing rule and budget (D6) |
| Title font only for fixed strings and numbers; punctuation goes to the next font; fit or fall back | Font table and `gd_fit` (D8); no new font |
| `wrap()` with newlines, one string per screen | `gd_wrap` (D8) |
| Connection picture from boxes and one thick line | Box chain (D8) |
| Warning banner drawn as a layer above the keys | Banner (D8) |
| Strip-only redraw of the power-on greeting | `gd_render_rows` for live view and state line (D8) |
| Tap selects, second tap acts | Choosing rule (D7) |
| Self test stops at test 3 with "Cable connected?" | Wrong part caught at the first chunk (D2); survey stops as soon as the calibration is seen not to fit (D4 step 1) |
| Self test as a numbered pass/fail list with a cause | Unit check (section 6 item 9) |
| Fixed order of verdict overrides, numbers kept on screen; a proof expires | Outcome function and expiry of earned state (D7) |
| Its test reports OK from zero evidence (a trap) | Touch test counts conclusive comparisons; CANNOT TELL (D7) |
| No hysteresis on its verdict thresholds (a trap) | Live-view words change only when two updates agree (D7) |
| Label column headed USUALLY; the manual never claims what a signal is | "At 915 MHz usually: ..." unless a non-frequency clue exists (D4) |
| Region table with a bitmask; it first hid bands by region, then reversed that for 915 MHz and cellular | Region reorders and rewords, never hides (D4) |
| Bands renamed three times until named by frequency | Family names frequency first (D5) |
| Every failure says what stays unchanged | Fixed lines in D2, D3 and D7 |
| Input limit taught as consequence, order of connection, and "the warning comes too late" | Port safety text (section 3b) |
| Verdict tables and troubleshooting keyed to the exact screen text | `guide-headlines.md`, renamed headlines, G-nn codes (M0, M6, D7, section 3 rule 6) |
| Explanation page built from the value on screen | "What SWR means" row and "3% bounces back" (D5) |
| Stack canary that draws a message and loops, never resets | Section 3 rule 6 |
| Exact build on screen; flasher reads what is in the file before writing | Build identity and `lv_flash.py check` (D10) |
| Backup before the first flash | M0.5 bootloader dump |
| A connected host is a normal state | USB rule (section 3 rule 8) |
| Two builds from one tree, separate output names | `GUIDE=0/1` (D8) |
| Remembered band lost when the table changed | State stores facts, a record version and a table revision (D9) |
| Fixed figure names; .gitignore exceptions; build commands that drifted across five copies | Named screenshots, nested .gitignore, one `check_lv.sh` (sections 6 and 7) |
| Small pure-C module with a PC test | Math harness rules (section 6) |
| Manual figures from the simulator | `Antenna-Guide.md` at M6, figures from the real flow |
| Battery gate with a number and a guard for "no reading" | Section 3 rule 9 |

**Does not transfer, and why:** auto-repeat on a held jog and jog-press actions (our hold is select or back); interrupt-driven abort (no interrupts in the port); touch-only keys for confirmations; the WebUSB flasher and dfu-util backup (they use the chip's ROM loader, the one ours must never touch); the SD-card installer (needs SD and FatFs code and a flasher running from RAM); "flashing cannot damage the unit" (not true here); settings in battery-backed registers written on every change (ours is flash); the `-m32` simulator and lowered display-list limits (ours already matches the unit); hand-filled screen models as test input (its logic never runs on the PC; ours does); its cellular band rows (downlink only) and spot-frequency labels (kHz wide); quoting a damage limit as a number (ours is undocumented); landscape layouts.
