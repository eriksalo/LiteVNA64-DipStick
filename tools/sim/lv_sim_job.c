/*
 * The Antenna Guide's measurement job in the LiteVNA 64 simulator. Part of
 * lv_sim.c (included there after lv_sim_guide.c, in a build with DT_GUIDE and
 * -DGUIDE_MEASURES=1, as the firmware has it): the jobs of
 * LITEVNA64/guide_port.c on the stand-in board.
 *
 * Most sections start with a calibration of the model's own in flash
 * (j_give_cal). They start the survey by the jog and by a tap, and stop it in
 * every way there is; sections 84 and on make calibrations through the
 * screens, and follow surveys of known antennas to what the guide says of
 * them. The script
 * holds the job to the rules of the plan's section 3 (lv_sim.c,
 * sim_guide_rules, and the claims of the last section here), cuts the power
 * in every call to flash of the marker's write, and stops the unit inside
 * every handler to see the breadcrumb at the next start. With --fuzz it runs
 * made-up presses, taps and faults against jobs that are running.
 *
 * The board here is a model made up on a PC. What it shows is that the job
 * does what the plan says on that model, not what the unit measures: every
 * time printed is nominal, from the model's own constants.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
_Static_assert(GUIDE_MEASURES == 1, "lv_sim_job.c is for the build that measures");

//------------------------------------------------------------------------------
// A person at the unit, in the guide, by the jog
//------------------------------------------------------------------------------
static const char *j_at(void) { return !sim.powered || !U.active ? "off" : U.view == V_GUIDE ? gd_steps[G.step].name : view_name[U.view]; }
static int j_on(const char *name) { return !strcmp(j_at(), name); }
static void j_expect_at(const char *what, const char *name)
{
  char b[200];
  snprintf(b, sizeof b, "%s: %s (got %s)", what, name, j_at());
  expect(b, j_on(name));
}
static int j_row(const char *label)
{
  for (int i = 0; i < G.v.n_rows; i++) if (!strncmp(G.v.row[i]->label, label, strlen(label))) return i;
  return -1;
}
// Clicks to the row that begins with `label`, and a hold. 0: there is no such row, or the unit stopped
static int j_pick(const char *label)
{
  int i = sim.powered && U.view == V_GUIDE ? j_row(label) : -1;
  if (i < 0) return 0;
  for (int n = 0; n < GD_ROWS_MAX && G.sel != i && sim.powered; n++) click_right();
  if (!sim.powered || G.sel != i) return 0;
  hold_right();
  return sim.powered;
}
// From the guide's first screen to "Screw it on PORT 1"
static int j_walk_in(void)
{
  return j_pick("What is this antenna") && (!j_on("I0") || j_pick("I have the three parts")) && j_pick("PIN, loose nut") && j_pick("Stick in a plastic cover") && j_on("I3");
}
// From the main menu, as it is at switch-on, to there
static int j_walk(void)
{
  if (!sim.powered || U.view != V_MENU || U.sel != M_GUIDE) return 0;
  hold_right();
  return j_walk_in();
}

// The unit runs until `done` says so, or for `ms` at most. 1: it said so
static long j_arg;
static int j_until(int (*done)(void), long ms)
{
  uint64_t end = sim.us + (uint64_t)ms * MS;
  while (sim.powered && sim.us < end && !done()) { if (!poll()) break; sim_levels(0); }
  return sim.powered && done();
}
static void j_for(long ms) { run_until(sim.us + (uint64_t)ms * MS); }
static int j_counting(void)  { return gp.phase == GP_COUNTDOWN; }
static int j_surveying(void) { return gp.phase == GP_SURVEY; }
static int j_reading(void)   { return sim.gd_readings > j_arg; }
static int j_points(void)    { return gp.phase == GP_SURVEY && G.d.trace_n >= j_arg; }
static int j_over(void)      { return gp.phase == GP_IDLE; }          // ended, and the screen says how
static int j_ended(void)     { return !gp_running(); }                // ended: the screen may still follow
static int j_off(void)       { return !sim.powered; }

// What the survey draws for what is on PORT 1 at khz with no noise: how far the reflection is down, in 0.01 dB
static int j_model(uint32_t khz)
{
  double m = cabs(sim_port(khz * 1e3));
  int v = m > 1e-6 ? (int)lround(-2000.0 * log10(m)) : GM_DOWN_MAX;
  return v < GM_DOWN_MIN ? GM_DOWN_MIN : v > GM_DOWN_MAX ? GM_DOWN_MAX : v;
}
// How far the whole trace is from that, as a share of full reflection, in 0.0001
static int j_trace_off(void)
{
  double worst = 0;
  for (int i = 0; i < GP_GRID_POINTS; i++) {
    double d = fabs(pow(10.0, -gp_trace[i] / 2000.0) - cabs(sim_port(gp_khz[i] * 1e3)));
    if (d > worst) worst = d;
  }
  return (int)(worst * 1e4);
}
#define J_OFF 200     // what the model's noise comes to after the correction, at the most: 2 % of full reflection, above 5 GHz

// A calibration of the guide's, made here from the model's signal without noise, in bank A as the
// firmware writes one, and read as at switch-on
static void j_give_cal(void)
{
  static const int part[3] = {DEV_OPEN, DEV_SHORT, DEV_LOAD};
  int dev = sim.dev;
  uint32_t bank = LV_GUIDE_BANK_A;
  sim_flash_writable(1);
  memset(SIM_FLASH + (bank - LV_FLASH_BASE), 0xFF, LV_GUIDE_STATE - bank);          // (both banks)
  for (int k = 0; k < 3; k++) {
    sim.dev = part[k];
    for (int i = 0; i < GP_GRID_POINTS; i++) {
      double complex r = sim_raw_khz(gp_khz[i]);
      ((gm_c_t *)(uintptr_t)gp_std(bank, k))[i] = (gm_c_t){(float)creal(r), (float)cimag(r)};
    }
  }
  sim.dev = DEV_NOTHING;
  for (int i = 0; i < GP_DEC; i++) {
    double complex r = sim_port(gp_khz[i * GP_STRIDE] * 1e3);
    gm_q_of((gm_c_t){(float)creal(r), (float)cimag(r)}, (gm_q_t *)(uintptr_t)gp_empty(bank) + i);
  }
  sim.dev = dev;
  gp_cal_rec_t d = {gp_cal_sum(bank), gp_grid_sum(), GP_GRID_POINTS, GP_STRIDE, 3950, 1430, {0}};
  gp_head_t h = {GP_CAL_MAGIC, GP_CAL_VERSION, GUIDE_TABLE_REV, sizeof d, 1, 0};
  h.sum = gp_sum(&h, (const uint8_t *)&d);
  memcpy((void *)(uintptr_t)bank, &h, sizeof h);
  memcpy((void *)(uintptr_t)(bank + sizeof h), &d, sizeof d);
  sim_flash_writable(0);
  if (sim.powered) gp_cal_load();
}
// The number of the calibration in use, 0: none
static uint32_t j_seq(void) { return gp_cal.bank ? ((const gp_head_t *)(uintptr_t)gp_cal.bank)->seq : 0; }
// The grid as the plan has it (D2, D3), made here in floating point from its description and not
// with the firmware's whole numbers: 0.5 % steps to 3 GHz, 1 % above, the two ends, and a pair at
// 0.01 % to either side of each of the seven frequencies at which the hardware changes something
static int j_grid_like(const uint32_t *khz, int n)
{
  static const double edge[7] = {187500, 375000, 750000, 1500000, 2800000, 3000000, 5300000};
  int bad = 0, pairs = 0;
  if (n != 767 || khz[0] != 100000 || khz[n - 1] != 6000000) return 0;
  for (int i = 1; i < n; i++) {
    double step = (double)khz[i] / khz[i - 1] - 1;
    if (khz[i] <= khz[i - 1]) bad++;
    if (step > (khz[i - 1] < 3000000 ? 0.00502 : 0.01002)) bad++;      // never a wider step than the plan's
  }
  for (int e = 0; e < 7; e++) {
    int lo = 0, hi = 0;
    for (int i = 0; i < n; i++) {
      lo += fabs(khz[i] - edge[e] * 0.9999) <= 1;
      hi += fabs(khz[i] - edge[e] * 1.0001) <= 1;
    }
    pairs += lo == 1 && hi == 1;
  }
  return !bad && pairs == 7;
}

// The claims that hold after every section: nothing of the rules of section 3 was broken so far
static void j_rules(const char *where)
{
  char b[300];
  if (sim.gd_bad_s[0]) printf("       first: %s\n", sim.gd_bad_s);
  if (sim.acted_held_s[0]) printf("       first: %s\n", sim.acted_held_s);
  if (sim.flash_jog) printf("       first: %s\n", sim.flash_jog_s);
  snprintf(b, sizeof b, "%s: with the jog itself down no reading was begun, the job took no step and no erase or write was begun; "
           "the signal was never on outside a phase that measures, nor averaging set; the breadcrumb was never left set; "
           "every reading was made after the ADC was set up in that turn, at a frequency the board tunes to", where);
  expect(b, !sim.gd_jog_work && !sim.flash_jog && !sim.gd_rf_leak && !sim.gd_avg_leak && !sim.gd_crumb_left && !sim.gd_usb_back && !sim.gd_usb_boot && !sim.gd_flash_out &&
            !sim.gd_adc && !sim.gd_range && !sim.flash_bad && !sim.acted_held && !sim.acted_early);
}

#ifdef DT_GUIDE_TEST
static void j_section(const char *title, int saved) { section(title, saved); g_fixtures(); sim.gd_n_khz = 0; j_give_cal(); }
// A screen of the job: every text of it checked as the guide's own script checks them, and saved
static void j_shot(const char *name)
{
  idle(1);
  g_texts_bad(name, 0);
  shot(name);
}
// MEASURE on "Screw it on PORT 1": by a hold of the jog (0) or a tap on the key (1)
static void j_measure(int how)
{
  sim.gd_n_khz = 0;
  if (how) tap_key("MEASURE"); else hold_right();
}
// ... and the survey left alone until it is over. 1: it is, and the screen is the graph, READY
static int j_survey(int how)
{
  j_measure(how);
  return j_until(j_over, 120000) && j_on("I5") && G.d.phase == GD_PH_READY && G.d.trace_n == GP_GRID_POINTS;
}
static int j_count_shown(void)
{
  const char *p = strstr(sim_screen_text(), "MEASURING ");
  return p ? atoi(p + 10) : -1;
}

//------------------------------------------------------------------------------
static void j_first(void)
{
  char b[400];
  j_section("70. The survey, begun by a hold of the jog, with a calibration in flash", SAVED_ERASED);
  antenna(915e6, 12, 70);
  expect_view(V_MENU, M_GUIDE);
  idle(3);
  long sweeps = sim.sweeps;
  expect("on the main menu the unit sweeps in the background, signal on", sim.rf_on && sim.sweeps > 0 && !gp.owns);
  expect("the guide's part of flash holds a calibration and no marker", G.cal && gp_cal.bank == LV_GUIDE_BANK_A && flash_blank(LV_GUIDE_BANK_B, LV_GUIDE_END - LV_GUIDE_BANK_B) && !gp_mark.have);
  hold_right();
  j_expect_at("a hold on the first row opens the guide", "G0");
  sweeps = sim.sweeps;
  long readings = sim.readings + sim.gd_readings;
  j_for(1500);
  expect("in the guide the radio is the guide's: the signal went off as it opened, and nothing sweeps in the background",
         gp.owns && !sim.rf_on && sim.sweeps == sweeps && sim.readings + sim.gd_readings == readings && sim.avg == 0);
  expect("the walk to Screw it on PORT 1: no calibration is asked for, as there is one",
         j_walk_in());
  expect("nothing was measured on the way", sim.readings + sim.gd_readings == readings && !sim.rf_on && !G.d.have);

  // MEASURE
  uint64_t t_start = 0, t_two = 0, t_one = 0, t_first = 0, t_ready = 0;
  long calls = sim.flash_calls;
  j_measure(0);
  t_start = sim.us;
  j_expect_at("MEASURE leads to the graph", "I5");
  expect("which says HANDS OFF 3, and under it how to stop", says("HANDS OFF 3") && shown(GD_LEGEND_BUSY) == 1 && gd_busy());
  expect("the jog was let go and nothing touches the panel: the countdown runs within 0.1 s", j_until(j_counting, 100));
  expect("nothing is measured in it: no reading, signal off", sim.gd_readings == 0 && !sim.rf_on && sim.avg == 0);
  j_shot("J_I5_hands_off_3");
  while (sim.powered && gp.phase == GP_COUNTDOWN && sim.us < t_start + 10000 * MS) {
    poll(); sim_levels(0);
    if (!t_two && says("HANDS OFF 2")) t_two = sim.us;
    if (!t_one && says("HANDS OFF 1")) t_one = sim.us;
    if (sim.gd_readings || sim.rf_on) break;
  }
  uint64_t t_count = (uint64_t)gp.t0 * 1000;
  expect("HANDS OFF 2 and HANDS OFF 1 were each on the screen, a second apart",
         t_two && t_one && t_two - t_start > 600 * MS && t_two - t_start < 1500 * MS && t_one - t_two > 900 * MS && t_one - t_two < 1400 * MS);
  expect("three seconds after the countdown began the survey begins: MEASURING, with the signal still off until its first reading",
         gp.phase == GP_SURVEY && sim.gd_readings == 0 && !sim.rf_on && t_count - t_start > 2900 * MS && t_count - t_start < 3500 * MS);
  j_arg = 0;
  j_until(j_reading, 1000);
  t_first = sim.gd_rf_on_us;
  expect("then the signal is on, and averaging is the guide's one capture a point", sim.rf_on && sim.avg == GP_SURVEY_AVG && sim.gd_readings >= 1);

  // The trace grows on the screen: every picture of it comes from the normal redraw, and says how far it is
  int frames = 0, last = -1, ahead = 0, back = 0, shot_done = 0;
  while (sim.powered && gp.phase == GP_SURVEY && sim.us < t_start + 120000 * MS) {
    poll(); sim_levels(0);
    int n = j_count_shown();
    if (n < 0) continue;
    if (n != last) { frames++; if (n < last) back++; last = n; }
    if (n > G.d.trace_n) ahead++;
    if (!shot_done && n >= 380 && gp.phase == GP_SURVEY) { shot_done = 1; g_texts_bad("J_I5_measuring", 0); shot("J_I5_measuring"); }
  }
  snprintf(b, sizeof b, "while it measured the graph was drawn %d times, each time further on and never ahead of the job: the last said MEASURING %d / 767", frames, last);
  expect(b, frames >= 7 && frames <= 12 && !back && !ahead && last > 600 && shot_done);
  expect("the last point measured, the signal is off at once and averaging automatic again", gp.phase != GP_SURVEY && !sim.rf_on && sim.avg == 0);
  j_until(j_over, 5000);
  t_ready = sim.us;
  j_expect_at("it ends on the graph", "I5");
  expect("which says READY, shows the whole trace, and no longer how to stop", says("READY") && !gd_busy() && shown(GD_LEGEND) == 1 && G.d.trace_n == 767 && G.d.trace == gp_trace);
  expect("with the one dip numbered, at 915 MHz", !G.partial && G.d.n_dips == 1 && abs((int)G.d.dip[0].khz - 915000) < 5000);
  j_shot("J_I5_ready");
  snprintf(b, sizeof b, "nominal times, from the model's 12.3 ms a capture and 0.31 s a redraw: %.2f s from MEASURE to the first reading, "
           "%.2f s from there to the signal off, %.2f s in all", (t_first - t_start) / 1e6, (sim.gd_rf_off_us - t_first) / 1e6, (t_ready - t_start) / 1e6);
  printf("       %s\n", b);
  expect("the survey's 767 points took 9.4 s of captures and the pictures in between: under 13 s",
         sim.gd_rf_off_us - t_first > 9400 * MS && sim.gd_rf_off_us - t_first < 13000 * MS);

  // What was measured, and where
  int same = 1, rising = 1;
  for (int i = 2; i < sim.gd_n_khz; i++) rising &= sim.gd_khz[i] > sim.gd_khz[i - 1];
  for (int i = 0; i < 767 && i + 1 < sim.gd_n_khz; i++) same &= sim.gd_khz[i + 1] == gp_khz[i];
  expect("768 readings: the first frequency twice, its first reading thrown away, then every other point once, upwards",
         sim.gd_readings == 768 && sim.gd_n_khz == 768 && sim.gd_khz[0] == 100000 && sim.gd_khz[1] == 100000 && rising && same);
  expect("the grid is the plan's: 767 points from 100 MHz to 6 GHz, steps of 0.5 % to 3 GHz and of 1 % above, and a pair beside each of the seven edges",
         j_grid_like(gp_khz, 767) && G.d.trace_khz == gp_khz && G.d.trace_total == 767);
  { // The table the firmware holds in flash (guide_grid.h) against the arithmetic that made it
    static uint32_t one[GP_GRID_POINTS + 1];
    gp_grid_t g = {GP_F_LO, 0};
    int n = 0, as_made = 1;
    for (uint32_t f; n < 2000 && (f = gp_grid_next(&g)) != 0; n++) if (n < GP_GRID_POINTS) as_made &= gp_khz[n] == f;
    expect("the table in flash is, point for point, what the arithmetic gives: 767 points, and then no more", n == 767 && as_made && gp_grid_next(&g) == 0);
    memcpy(one, gp_khz, sizeof gp_khz); one[GP_GRID_POINTS] = 6000001;
    int whole = gp_grid_check(gp_khz, GP_GRID_POINTS), shorter = gp_grid_check(gp_khz, GP_GRID_POINTS - 1), longer = gp_grid_check(one, GP_GRID_POINTS + 1);
    one[400]++;
    int off = gp_grid_check(one, GP_GRID_POINTS);
    one[400]--; one[0] = 99999;
    expect("the check every job begins with says 767 for it, and refuses a table one point short, one point long, with one point 1 kHz off, and with another first point",
           whole == 767 && shorter == -1 && longer == -1 && off == -1 && gp_grid_check(one, GP_GRID_POINTS) == -1); }
  snprintf(b, sizeof b, "every point of the trace is what is on PORT 1 at its frequency (furthest off: %d of 10,000 of full reflection, noise and all)", j_trace_off());
  expect(b, j_trace_off() <= J_OFF);

  // The marker
  int ref_min = 0xFFFF;
  for (int i = 0; i < 767; i++) { int r = (int)sim_ref_khz(gp_khz[i]); if (r < ref_min) ref_min = r; }
  expect("the marker was written: three calls to flash, all in the guide's first state sector",
         sim.flash_calls == calls + 3 && sim.gd_flash_calls == 3 && !sim.gd_flash_out && gp_rec_at(LV_GUIDE_STATE, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t)) != NULL &&
         flash_blank(LV_GUIDE_STATE + LV_FLASH_SECTOR, LV_GUIDE_END - LV_GUIDE_STATE - LV_FLASH_SECTOR) && gp_cal_at(LV_GUIDE_BANK_A) && flash_blank(LV_GUIDE_BANK_B, LV_GUIDE_BANK_SIZE));
  snprintf(b, sizeof b, "and read back: survey 1, 767 points, the battery %d mV, the temperature reading %d mV, the weakest reference %d (the model's: %d)",
           gp_mark.m.batt_mv, gp_mark.m.temp_mv, gp_mark.m.ref_min, ref_min);
  expect(b, gp_mark.have && gp_mark.m.surveys == 1 && gp_mark.m.points == 767 && gp_mark.m.batt_mv == sim.vbat_mv && gp_mark.m.temp_mv == 1430 && gp_mark.m.ref_min == ref_min);
  expect("and no point with a warning of the board's, and no reading tried again", !gp_mark.m.clipped && !gp_mark.m.low_ref && !gp_mark.m.lost && !gp_mark.m.retried);

  // What it comes to
  hold_right();
  j_expect_at("the graph's own key looks closer at the dip", "I5_closeup");
  j_shot("J_I5_closeup");
  hold_right();
  j_expect_at("WHAT IS IT: its length could change the answer, so that is asked", "I6");
  expect("About a hand long", j_pick("About a hand long"));
  j_expect_at("and then", "I7");
  expect("915 MHz", says("915 MHz") && G.d.family == GD_FAM_915 && G.d.conf != GD_CONF_NONE);
  j_shot("J_I7_915");
  hold_left(); hold_left();
  j_expect_at("BACK twice", "I5");
  expect("with the trace still there", says("READY") && G.d.trace_n == 767 && !sim.rf_on);
  hold_left();
  j_expect_at("BACK from the graph", "I3");
  expect("which does not say Stopped: nothing was stopped", !says("Stopped."));

  // Again, and again: the marker's two sectors in turn
  long done = sim.gd_readings;
  expect("a second survey", j_survey(0) && sim.gd_readings == done + 768);
  const gp_head_t *a = gp_rec_at(LV_GUIDE_STATE, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
  const gp_head_t *c = gp_rec_at(LV_GUIDE_STATE + LV_FLASH_SECTOR, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
  expect("its marker went into the second state sector, the first left as it was: survey 2", a && c && a->seq == 1 && c->seq == 2 && gp_mark.have && gp_mark.m.surveys == 2);
  hold_left();
  expect("a third", j_survey(0));
  a = gp_rec_at(LV_GUIDE_STATE, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
  c = gp_rec_at(LV_GUIDE_STATE + LV_FLASH_SECTOR, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
  expect("back into the first: survey 3", a && c && a->seq == 3 && c->seq == 2 && gp_mark.m.surveys == 3);
  off_on();
  expect("switched off and on, the unit reads the newer of the two: survey 3", gp_mark.have && gp_mark.m.surveys == 3 && gp_mark.m.points == 767);
  j_rules("so far");
}


//------------------------------------------------------------------------------
// A new section, and from switch-on to "Screw it on PORT 1" by the jog
static void j_open(const char *title, int saved)
{
  j_section(title, saved);
  expect("from switch-on to Screw it on PORT 1, by the jog", j_walk());
}
// Back on "Screw it on PORT 1" from wherever the last survey left the unit. 1: there
static int j_again(void)
{
  if (!sim.powered) off_on();
  if (U.view == V_MENU) return j_walk();
  for (int n = 0; n < 6 && !j_on("I3") && sim.powered && U.view == V_GUIDE; n++) hold_left();
  return j_on("I3");
}
// The survey begun and left alone until `points` of it are on the trace
static int j_begin(int how, long points)
{
  j_measure(how);
  j_arg = points;
  return j_until(j_points, 60000);
}
// A press of the jog at a set time, for where the panel reads pressed throughout (the script's own presses wait for the finger)
static void j_jog(int mask, int ms)
{
  jog_at(300, mask, ms);
  j_for(300 + ms + 400);
}
// It was stopped by a press or a tap: back where it was begun, and nothing of it kept
static int j_by_hand(void)
{
  return j_on("I3") && says("Stopped. Nothing was saved.") && !G.d.have && gp.phase == GP_IDLE && !sim.rf_on && sim.avg == 0;
}
// It stopped itself: STOPPED and the code, the signal off, nothing kept
static int j_by_itself(int code)
{
  char s[16];
  snprintf(s, sizeof s, "STOPPED G-%02d", code);
  return j_on("X_stopped") && says(s) && says("Nothing was saved and nothing was changed.") && gp.phase == GP_IDLE && !sim.rf_on && sim.avg == 0 && G.d.trace_n == 0;
}

//------------------------------------------------------------------------------
static void j_taps(void)
{
  char b[300];
  int x = 0, y = 0;
  j_open("71. Begun by a tap: the finger lifted, left on the key, or never lifted", SAVED_ERASED);
  attach(DEV_OPEN);
  j_measure(1);
  expect("a tap on MEASURE: the graph, and the countdown within half a second of the finger lifting", j_on("I5") && j_until(j_counting, 500));
  expect("it runs to READY", j_until(j_over, 60000) && j_on("I5") && says("READY") && G.d.trace_n == 767);
  hold_left();

  // The finger stays on the key for a second and a half
  expect("MEASURE is a key of the bottom row", j_on("I3") && find_key("MEASURE", &x, &y));
  guide_read();
  long r = sim.gd_readings;
  uint64_t down = sim.us + 300 * MS;
  touch_at(300, x, y, 1500);
  j_until(j_counting, 6000);
  uint64_t count = (uint64_t)gp.t0 * 1000;
  snprintf(b, sizeof b, "a finger left on MEASURE for 1.5 s: HANDS OFF 3 stays, and the countdown begins when it has lifted (%.2f s after it came down)", (count - down) / 1e6);
  expect(b, gp.phase == GP_COUNTDOWN && !gp.touch_stuck && count >= down + 1500 * MS && count < down + 2000 * MS && sim.gd_readings == r);
  j_arg = 100;
  expect("it measures", j_until(j_points, 30000));
  tap(160, 130);
  expect("and a tap stops it", j_by_hand());

  // A panel that reads pressed for good: the finger never lifts
  guide_read();
  down = sim.us + 300 * MS;
  r = sim.gd_readings;
  sim_event(down, EV_TOUCH, x, y);
  j_until(j_counting, 8000);
  count = (uint64_t)gp.t0 * 1000;
  snprintf(b, sizeof b, "a panel that goes on reading pressed: waited for 2 s and no longer (the countdown began %.2f s after the tap)", (count - down) / 1e6);
  expect(b, gp.phase == GP_COUNTDOWN && gp.touch_stuck && count >= down + 2000 * MS && count < down + 2800 * MS);
  expect("the survey runs to its end with the panel still pressed", j_until(j_over, 60000) && j_on("I5") && says("READY") && G.d.trace_n == 767 && sim.gd_readings == r + 768 && sim.touch);
  j_jog(LV_KEY_LEFT, T_HOLD);
  j_expect_at("the jog still works: BACK", "I3");
  j_jog(LV_KEY_RIGHT, T_HOLD);
  j_arg = 150;
  expect("and begins another with the panel still pressed", j_on("I5") && j_until(j_points, 60000) && gp.touch_stuck && sim.touch);
  sim_event(sim.us + 10 * MS, EV_LIFT, 0, 0);
  j_for(300);
  expect("the finger lifts at last: that stops nothing", gp.phase == GP_SURVEY && !sim.touch);
  touch_at(50, 160, 130, 150);
  j_for(700);
  expect("nor does a tap after it, in this run: the panel is not believed", gp.phase == GP_SURVEY && gd_busy());
  click_right();
  expect("a click of the jog stops it", j_by_hand() && !gp.touch_stuck);
  expect("in the next run the panel is believed again", j_begin(0, 100));
  tap(200, 300);
  expect("a tap stops it", j_by_hand());

  // A finger that rests on the panel as the jog begins a survey, and lifts half a second on
  if (j_again() && find_key("MEASURE", &x, &y)) {
    guide_read();
    sim_event(sim.us + 300 * MS, EV_TOUCH, x, y);     // (to get it there: a tap on MEASURE that does not lift, as above)
    int resting = j_until(j_counting, 8000) && j_until(j_over, 60000) && sim.touch;
    j_jog(LV_KEY_LEFT, T_HOLD);
    resting = resting && j_on("I3") && sim.touch;
    uint64_t lift = sim.us + (300 + T_HOLD + 500) * MS;
    jog_at(300, LV_KEY_RIGHT, T_HOLD);
    sim_event(lift, EV_LIFT, 0, 0);
    int counting = j_until(j_counting, 4000);
    count = (uint64_t)gp.t0 * 1000;
    snprintf(b, sizeof b, "the jog begins a survey with a finger resting on the panel, which lifts half a second on: the countdown begins when it has lifted (%.0f ms after), "
             "and the panel is believed in this run", ((double)count - (double)lift) / 1e3);
    expect(b, resting && counting && !gp.touch_stuck && !sim.touch && count + 999 >= lift && count < lift + 100 * MS);
    j_arg = 100;
    expect("it measures", j_until(j_points, 30000));
    tap(160, 130);
    expect("and a tap stops it", j_by_hand());
  }
  j_rules("begun by a tap");
}

//------------------------------------------------------------------------------
static void j_cancels(void)
{
  static const char *const what[] = {"a click to the right", "a click to the left", "a tap on the trace", "a tap on the title", "a tap on the edge of the key row",
                                     "a tap where two keys meet on other screens", "a hold to the right, let go when LET GO shows", "a hold to the left",
                                     "a press that begins in a redraw and outlasts it"};
  char b[300];
  j_open("72. Stopped by a click, by a tap anywhere, by a held press, during a redraw, at the first point", SAVED_ERASED);
  antenna(2440e6, 9, 62);
  long calls = sim.flash_calls;
  for (int k = 0; k < 9; k++) {
    if (!j_again() || !j_begin(k & 1, 150 + 41 * k)) { printf("  FAIL %s: no survey was running\n", what[k]); sim.fails++; continue; }
    long r = sim.gd_readings, during = 0;
    uint64_t from = 0;
    int cues = sim.cue_n, tapped = k >= 2 && k <= 5;
    switch (k) {
      case 0: click_right(); break;
      case 1: click_left(); break;
      case 2: tap(160, 130); break;
      case 3: tap(60, 10); break;
      case 4: tap(1, DT_H - 1); break;
      case 5: tap(159, DT_KEYS_Y + 16); break;
      case 6: case 7:
        jog_at(1, k == 6 ? LV_KEY_RIGHT : LV_KEY_LEFT, T_HOLD);
        j_for(T_HOLD - 20);
        during = sim.gd_readings - r;
        run();
        break;
      case 8:
        sim.click_in_redraw = 1; sim.redraw_press_ms = T_FIRM;
        j_until(j_over, 5000);
        break;
    }
    from = tapped ? sim.touch_since : sim.keys_up_us;
    snprintf(b, sizeof b, "%s stops it: back on Screw it on PORT 1, which says Stopped. Nothing was saved. (signal off %.3f s after the %s)",
             what[k], ((double)sim.gd_rf_off_us - (double)from) / 1e6, tapped ? "finger came down" : "jog was let go");
    expect(b, j_by_hand() && sim.gd_rf_off_us > from && sim.gd_rf_off_us < from + 60 * MS && sim.flash_calls == calls && !gp_mark.have && sim.gd_readings < r + 120);
    if (k == 6 || k == 7) {
      snprintf(b, sizeof b, "while the jog was held nothing was measured (%ld readings after it went down), and LET GO came up", during);
      expect(b, during <= 2 && sim.cue_n == cues + 1);
    }
    if (k == 8) expect("that press was made", !sim.click_in_redraw);
    sim.redraw_press_ms = 0;
  }
  // What this port does on every screen: a click that begins and ends while a picture goes out is not read
  expect("once more", j_again() && j_begin(0, 150));
  sim.click_in_redraw = 1;
  j_for(1500);
  expect("a click that begins and ends inside one redraw (0.14 s of its 0.31 s) is not read, here as on every screen: the survey goes on",
         !sim.click_in_redraw && gp.phase == GP_SURVEY);
  click_right();
  expect("the next click stops it", j_by_hand());

  // At the first point
  for (int n = 1; n <= 2; n++) {
    j_measure(0);
    j_until(j_surveying, 6000);
    long r = sim.gd_readings;
    sim.jog_at_reading = r + n; sim.jog_at_ms = 150;
    j_until(j_over, 5000);
    snprintf(b, sizeof b, "a click as reading %d of the survey comes back: stopped, %d reading(s) made and no more", n, n);
    expect(b, j_by_hand() && sim.gd_readings == r + n);
    sim.jog_at_reading = 0;
  }

  // Held past LET GO
  expect("and once more", j_begin(0, 200));
  long r = sim.gd_readings;
  int cues = sim.cue_n;
  jog_at(1, LV_KEY_LEFT, 4000);
  j_for(3900);
  long during = sim.gd_readings - r;
  expect("a jog held past LET GO stops nothing, as it does nothing on any screen: the survey waits, with nothing measured meanwhile",
         gp.phase == GP_SURVEY && during <= 2 && sim.cue_n == cues + 1 && j_on("I5"));
  j_for(600);
  expect("let go, it goes on, to its end", sim.gd_readings > r + during && j_until(j_over, 60000) && says("READY") && G.d.trace_n == 767);
  j_rules("stopped by hand");
}

//------------------------------------------------------------------------------
static void j_boundaries(void)
{
  char b[500];
  j_open("73. The jog pushed at every boundary of the job", SAVED_ERASED);
  attach(DEV_LOAD);
  // As reading n of the survey comes back: the first forty, every 23rd, the last ten
  int made = 0, went_on = 0, stopped = 0, set_up = 0;
  for (int n = 1; n <= 768; n++) {
    if (n > 40 && n < 759 && n % 23) continue;
    for (int kind = 0; kind < 2; kind++) {
      if (!j_again()) continue;
      j_measure(0);
      long r = sim.gd_readings, calls = sim.flash_calls;
      uint64_t before = sim.jog_at_us;
      sim.jog_at_reading = r + n; sim.jog_at_ms = kind ? 150 : 3;
      j_until(j_over, 60000);
      run();
      set_up++;
      made += sim.jog_at_us != before;
      if (!kind) went_on += j_on("I5") && G.d.phase == GD_PH_READY && G.d.trace_n == 767 && sim.gd_readings == r + 768 && sim.flash_calls == calls + 3;
      else stopped += j_by_hand() && sim.gd_readings <= r + n + 1 && sim.flash_calls == calls;
      sim.jog_at_reading = 0;
    }
  }
  snprintf(b, sizeof b, "the jog down as a reading comes back, at %d different readings: a 3 ms bounce changes nothing (%d of %d surveys whole, 768 readings each, the marker written), "
           "a click stops it there (%d of %d, at most one more reading, nothing written)", set_up / 2, went_on, set_up / 2, stopped, set_up / 2);
  expect(b, set_up == 2 * 81 && made == set_up && went_on == set_up / 2 && stopped == set_up / 2);

  // At set times from the start of the countdown: each of its seconds, its end, the first readings
  static const int at_ms[] = {350, 500, 990, 1000, 1010, 1300, 1990, 2000, 2010, 2500, 2970, 2980, 2990, 2995, 3000, 3005, 3010, 3020, 3050, 3300, 3340, 3350, 3400};
  // A press of 0.4 s outlasts any redraw. A click of 0.15 s does not: one that begins and ends while a
  // picture goes out is never read (section 72), and then the survey runs on
  static const int len_ms[3] = {3, T_FIRM, 150};
  int n_at = (int)(sizeof at_ms / sizeof at_ms[0]), firm = 0, whole = 0, none = 0, late = 0, click_stops = 0, click_lost = 0;
  for (int i = 0; i < n_at; i++)
    for (int kind = 0; kind < 3; kind++) {
      if (!j_again()) continue;
      j_measure(0);
      j_until(j_counting, 500);
      long r = sim.gd_readings;
      uint64_t push = (uint64_t)gp.t0 * 1000 + (uint64_t)at_ms[i] * MS;
      if (push <= sim.us) { late++; printf("       %d ms after the countdown began is over before the script can press\n", at_ms[i]); continue; }
      sim_event(push, EV_KEYS, i & 1 ? LV_KEY_LEFT : LV_KEY_RIGHT, 0);
      sim_event(push + len_ms[kind] * MS, EV_KEYS, 0, 0);
      run();
      j_until(j_over, 60000);
      int is_whole = j_on("I5") && G.d.phase == GD_PH_READY && sim.gd_readings == r + 768, ok = 1;
      if (kind == 0) whole += ok = is_whole;
      else if (kind == 1) { firm += ok = j_by_hand(); none += at_ms[i] > 2970 || sim.gd_readings == r; ok &= at_ms[i] > 2970 || sim.gd_readings == r; }
      else { click_stops += j_by_hand(); click_lost += is_whole; ok = j_by_hand() || is_whole; }
      if (!ok) printf("       %d ms after the countdown began, down for %d ms: on %s, %ld readings\n", at_ms[i], len_ms[kind], j_at(), sim.gd_readings - r);
    }
  snprintf(b, sizeof b, "the jog down at %d set times from the start of the countdown (each of its seconds, its end, the first readings): "
           "a press of 0.4 s stops it every time (%d), with no reading at all when it came in the countdown (%d), and a 3 ms bounce never stops it (%d whole)", n_at, firm, none, whole);
  expect(b, !late && firm == n_at && none == n_at && whole == n_at);
  snprintf(b, sizeof b, "a click of 0.15 s at those times stops it (%d times) unless all of it falls into a redraw, where this port reads no press: then the survey is whole (%d times)",
           click_stops, click_lost);
  expect(b, click_stops + click_lost == n_at && click_stops >= n_at / 2);

  // Held past LET GO at a few of them: the survey waits, and is whole
  static const int held_at[] = {1, 2, 400, 767};
  int waited = 0;
  for (int i = 0; i < 4; i++) {
    if (!j_again()) continue;
    j_measure(0);
    long r = sim.gd_readings;
    sim.jog_at_reading = r + held_at[i]; sim.jog_at_ms = 5000;
    j_until(j_over, 90000);
    waited += j_on("I5") && G.d.phase == GD_PH_READY && G.d.trace_n == 767 && sim.gd_readings == r + 768 && sim.us > sim.jog_at_us + 5000 * MS;
    sim.jog_at_reading = 0;
  }
  expect("held for 5 s from reading 1, 2, 400 and 767: nothing is measured until it is let go, then the survey goes on and is whole", waited == 4);
  j_rules("the jog at every boundary");
}

//------------------------------------------------------------------------------
static int j_in_poll(void (*fn)(void));
static void j_pass(void) { gd_poll(); }
static void j_never_let_go(void)
{
  char b[300];
  int x = 0, y = 0;
  j_open("74. The jog pushed again as the job begins, and not let go", SAVED_ERASED);
  attach(DEV_LOAD);
  for (int how = 0; how < 2; how++) {
    if (!j_again() || !find_key("MEASURE", &x, &y)) continue;
    guide_read();
    long r = sim.gd_readings, calls = sim.flash_calls;
    int cues = sim.cue_n;
    uint64_t t = sim.us, held_to;
    if (!how) {       // a hold on MEASURE, let go, and 100 ms later, while the graph is being drawn, pushed again
      jog_at(300, LV_KEY_RIGHT, T_HOLD);
      jog_at(300 + T_HOLD + 100, LV_KEY_RIGHT, 20000);
      held_to = t + (300 + T_HOLD + 100 + 20000) * MS;
    } else {          // a tap on MEASURE, and the jog pushed while the finger is still on it
      touch_at(300, x, y, T_TAP);
      jog_at(350, LV_KEY_LEFT, 20000);
      held_to = t + (350 + 20000) * MS;
    }
    run_until(t + 6000 * MS);
    expect(how ? "begun by a tap, the jog pushed while the finger was still down, and held: 5.6 s on nothing has happened"
               : "begun by a hold, the jog pushed again 0.1 s after it was let go, and held: 4.4 s on nothing has happened",
           j_on("I5") && gp.phase == GP_WAIT_RELEASE && G.d.count == 3 && says("HANDS OFF 3") && sim.gd_readings == r && !sim.rf_on);
    expect("LET GO came up for that push, and it was not acted on", sim.cue_n >= cues + 1 && gd_busy());
    run_until(t + 8500 * MS);
    expect("6 s after MEASURE its time is up: the job has ended with the jog still down, and nothing ran",
           gp.phase == GP_STOPPED && gp.why == GD_STOP_DEADLINE && sim.gd_readings == r && !sim.rf_on && sim.avg == 0 && sim.keys);
    run_until(held_to - 500 * MS);
    expect("the screen waits for the jog: still the graph", j_on("I5") && sim.keys && gp.phase == GP_STOPPED);
    run();
    j_until(j_over, 2000);
    snprintf(b, sizeof b, "let go after 20 s: STOPPED G-01 (%.2f s after that)", ((double)sim.us - (double)held_to) / 1e6);
    expect(b, j_by_itself(GD_STOP_DEADLINE) && sim.gd_readings == r && sim.flash_calls == calls);
    hold_left();
    j_expect_at("BACK is where it was begun", "I3");
    expect("which no longer holds anything of it", !G.d.have && !G.partial);
  }
  // Pushed again and let go near the end of the 6 s: the jog must have read let go for 20 ms before they are up
  for (int late = 0; late < 2; late++) {
    if (!j_again()) continue;
    guide_read();
    long r = sim.gd_readings;
    uint64_t t = sim.us;
    jog_at(300, LV_KEY_RIGHT, T_HOLD);
    sim_event(t + (300 + T_HOLD + 100) * MS, EV_KEYS, LV_KEY_RIGHT, 0);   // pushed again while the graph is drawn, as above
    run_until(t + (300 + T_HOLD + 600) * MS);
    int waiting = gp.phase == GP_WAIT_RELEASE && sim.keys;
    uint64_t limit = (uint64_t)gp.deadline * 1000, up = limit - (late ? 10 : 100) * MS;
    sim_event(up, EV_KEYS, 0, 0);                                 // ... and the jog itself let go then
    if (!late) {
      int counting = j_until(j_counting, (long)((up - sim.us) / MS) + 200);
      uint64_t began = (uint64_t)gp.t0 * 1000 + 999;             // (the job's clock is in whole ms)
      snprintf(b, sizeof b, "pushed again and let go %d ms before the 6 s are up: the countdown begins, and not until the jog has read let go for 20 ms (%.0f ms after it was)",
               (int)((limit - up) / MS), ((double)gp.t0 * 1000 - (double)up) / 1e3);
      expect(b, waiting && counting && began >= up + 19 * MS && began < up + 60 * MS && sim.gd_readings == r);
      expect("and the survey runs", j_until(j_over, 120000) && j_on("I5") && says("READY") && G.d.trace_n == 767);
    } else {
      run_until(limit + 200 * MS);
      snprintf(b, sizeof b, "let go %d ms before they are up: too late to read let go in time. The job has ended, with no countdown and nothing measured", (int)((limit - up + 999) / MS));
      expect(b, waiting && !gp_running() && gp.why == GD_STOP_DEADLINE && G.d.count == 3 && sim.gd_readings == r && !sim.rf_on);
      j_until(j_over, 2000);
      expect("STOPPED G-01", j_by_itself(GD_STOP_DEADLINE) && sim.gd_readings == r);
    }
  }
  // The same let go at every millisecond of the last 60: whenever that is, no countdown begins at or after the limit
  int began = 0, too_late = 0, wrong = 0, wrong_at = -1;
  for (int before = 0; before <= 60; before++) {
    if (!j_again()) { wrong++; continue; }
    guide_read();
    long r = sim.gd_readings;
    uint64_t t = sim.us;
    jog_at(300, LV_KEY_RIGHT, T_HOLD);
    sim_event(t + (300 + T_HOLD + 100) * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    run_until(t + (300 + T_HOLD + 600) * MS);
    int waiting = gp.phase == GP_WAIT_RELEASE && sim.keys, counting = 0;
    uint32_t deadline = gp.deadline;
    uint64_t limit = (uint64_t)deadline * 1000;
    sim_event(limit - (uint64_t)before * MS - 500, EV_KEYS, 0, 0);    // (between two of the job's whole milliseconds)
    while (sim.powered && sim.us < limit + 300 * MS && gp_running() && !counting) { poll(); sim_levels(0); counting = gp.phase == GP_COUNTDOWN; }
    int ok = waiting && sim.gd_readings == r;
    if (counting) { began++; ok = ok && (int32_t)(gp.t0 - deadline) < 0; }
    else { too_late++; ok = ok && !gp_running() && gp.why == GD_STOP_DEADLINE && G.d.count == 3 && !sim.rf_on; }
    if (!ok && !wrong++) wrong_at = before;
    if (!counting) j_until(j_over, 2000);
  }
  snprintf(b, sizeof b, "let go 0.5 to 60.5 ms before the 6 s are up, 61 times a millisecond apart: a countdown began %d times, each before the limit, "
           "and %d times the job ended G-01 with none (first wrong: %d)", began, too_late, wrong_at);
  expect(b, !wrong && began + too_late == 61 && began >= 10 && too_late >= 20);

  // The countdown has the same 20 ms before it hands on to the survey: held from early in it, and let go at
  // every millisecond of the last 60 before its limit, the survey never begins at or after that limit
  began = too_late = wrong = 0; wrong_at = -1;
  for (int before = 0; before <= 60; before++) {
    if (!j_again()) { wrong++; continue; }
    long r = sim.gd_readings;
    j_measure(0);
    int counting = j_until(j_counting, 500), surveying = 0;
    uint32_t deadline = gp.deadline;
    uint64_t limit = (uint64_t)deadline * 1000;
    sim_event(sim.us + 1200 * MS, EV_KEYS, LV_KEY_LEFT, 0);
    sim_event(limit - (uint64_t)before * MS - 500, EV_KEYS, 0, 0);
    while (sim.powered && sim.us < limit + 300 * MS && gp_running() && !surveying) { poll(); sim_levels(0); surveying = gp.phase == GP_SURVEY; }
    int ok = counting && sim.gd_readings == r;
    if (surveying) { began++; ok = ok && (int32_t)(gp.t0 - deadline) < 0; }
    else { too_late++; ok = ok && !gp_running() && gp.why == GD_STOP_DEADLINE && !sim.rf_on; }
    if (!ok && !wrong++) wrong_at = before;
    if (!surveying) j_until(j_over, 2000);
  }
  snprintf(b, sizeof b, "the jog held in the countdown and let go 0.5 to 60.5 ms before its 7 s are up, 61 times: the survey began %d times, each before the limit, "
           "and %d times the job ended G-01 with nothing measured (first wrong: %d)", began, too_late, wrong_at);
  expect(b, !wrong && began + too_late == 61 && began >= 10 && too_late >= 20);

  // Held, and the contact opens for 4 ms now and then: that is not letting go
  if (j_again()) {
    guide_read();
    long r = sim.gd_readings;
    uint64_t t = sim.us, again = t + (300 + T_HOLD + 100) * MS;
    jog_at(300, LV_KEY_RIGHT, T_HOLD);
    sim_event(again, EV_KEYS, LV_KEY_RIGHT, 0);
    run_until(again + 2800 * MS);                     // (LET GO has come up for it and its 2 s are over)
    int waiting = gp.phase == GP_WAIT_RELEASE && sim.keys, open = 0;
    uint64_t limit = (uint64_t)gp.deadline * 1000;
    for (uint64_t at = sim.us + 50 * MS; at + 200 * MS < limit; at += 97 * MS, open++) {
      sim_event(at, EV_KEYS, 0, 0);
      sim_event(at + 4 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
      run_until(at + 50 * MS);
      waiting = waiting && gp.phase == GP_WAIT_RELEASE && G.d.count == 3;
    }
    snprintf(b, sizeof b, "pushed again and held, the contact open for 4 ms %d times, 97 ms apart: never taken for letting go. Still waiting, no countdown", open);
    expect(b, waiting && open > 10 && sim.keys && sim.gd_readings == r);
    run_until(limit + 200 * MS);
    expect("and when the 6 s are up the job ends, the jog still down", gp.phase == GP_STOPPED && gp.why == GD_STOP_DEADLINE && sim.keys && sim.gd_readings == r && !sim.rf_on);
    sim_event(sim.us + 100 * MS, EV_KEYS, 0, 0);
    run();
    j_until(j_over, 2000);
    expect("let go: STOPPED G-01", j_by_itself(GD_STOP_DEADLINE) && sim.gd_readings == r);
  }
  // A pass of the job that begins in such a moment. No turn of the main loop gives it one as things are (the
  // port's own look at the jog comes first, and takes 20 ms to believe that it is up), so the pass is called from here
  if (j_again()) {
    guide_read();
    long r = sim.gd_readings;
    uint64_t t = sim.us, again = t + (300 + T_HOLD + 100) * MS;
    jog_at(300, LV_KEY_RIGHT, T_HOLD);
    sim_event(again, EV_KEYS, LV_KEY_RIGHT, 0);
    run_until(again + 2800 * MS);
    int waiting = gp.phase == GP_WAIT_RELEASE && sim.keys;
    sim.keys = 0;                                     // the contact opens ...
    sim_event(sim.us + 6 * MS, EV_KEYS, LV_KEY_RIGHT, 0);   // ... for 6 ms
    int back = j_in_poll(j_pass);
    expect("a pass of the job begun while the contact is open for 6 ms: it does not take that for letting go either", waiting && back && gp.phase == GP_WAIT_RELEASE && G.d.count == 3 && sim.keys);
    sim_event(sim.us + 100 * MS, EV_KEYS, 0, 0);
    run();
    expect("let go for good, 4.5 s after MEASURE: the countdown, and the survey", j_until(j_over, 120000) && j_on("I5") && says("READY") && sim.gd_readings == r + 768);
  }
  j_rules("the jog never let go");
}

//------------------------------------------------------------------------------
static void j_usb(void)
{
  char b[300];
  j_open("75. A computer on USB", SAVED_ERASED);
  attach(DEV_SHORT);
  long r = sim.gd_readings, calls = sim.flash_calls;
  sim.usb_host = 1;
  j_for(700);
  expect("a computer was seen and has set nothing up: within 0.7 s the banner says what to do", says("USB: switch off, unplug it, switch on") && gp_usb_refuses());
  j_shot("J_I3_usb_banner");
  hold_right();
  j_expect_at("MEASURE measures nothing", "X_usb");
  expect("Cannot measure now, and why", says("Cannot measure now") && sim.gd_readings == r && !sim.rf_on && !G.d.have && gp.phase == GP_IDLE);
  hold_left();
  j_expect_at("BACK", "I3");
  sim.usb_conf = 1;
  j_for(700);
  expect("the computer sets the link up (one that charges the unit, or a console): the banner goes", !says("USB: switch off") && !gp_usb_refuses());
  expect("and the survey runs", j_survey(0));
  hold_left();
  sim.usb_conf = 0;
  j_for(700);
  expect("the link was set up once: later without it, the unit still measures (the port's own note of it, as the main loop keeps one)",
         !says("USB: switch off") && j_survey(0) && gp_usb_was_set_up && sim.main_conf);
  off_on();
  expect("switched off and on with that computer still there and setting nothing up: refused again", j_walk() && says("USB: switch off, unplug it, switch on"));
  hold_right();
  j_expect_at("MEASURE", "X_usb");

  // It turns up while the job runs
  sim.usb_host = 0;
  off_on();
  expect("without it: a survey begun", j_walk() && j_begin(0, 200));
  calls = sim.flash_calls;
  uint64_t at = sim.us + 50 * MS;
  sim.usb_host_at = at;
  int ended = j_until(j_ended, 400);
  snprintf(b, sizeof b, "a computer is seen 50 ms on and sets nothing up: the job ends before its next point, signal off %.3f s after", ((double)sim.gd_rf_off_us - (double)at) / 1e6);
  expect(b, ended && gp.why == GP_WHY_USB && !sim.rf_on && sim.gd_rf_off_us >= at && sim.gd_rf_off_us < at + 40 * MS);
  j_until(j_over, 2000);
  j_expect_at("the screen says why", "X_usb");
  expect("nothing of it is kept, and no marker written", !G.d.have && !G.partial && sim.flash_calls == calls);
  hold_left();
  j_expect_at("BACK from there", "I3");

  // A computer that sets the link up while the job runs
  sim.usb_host_at = 0;
  off_on();
  r = sim.gd_readings;
  expect("again without: a survey begun", j_walk() && j_begin(0, 200));
  long busy = sim.busy_readings, r1 = sim.gd_readings;
  uint64_t from = sim.us + 30 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 700 * MS;
  sim.usb_host_at = from; sim.usb_conf_at = from + 700 * MS;
  uint64_t turn = sim.us;
  poll();
  long r2 = sim.gd_readings;
  snprintf(b, sizeof b, "a computer begins to set the link up, 0.7 s of it: the job waits in its pass, as the sweep of the other screens does (that pass took %.2f s for %ld readings), "
           "and no reading is begun meanwhile", (sim.us - turn) / 1e6, r2 - r1);
  expect(b, gp.phase == GP_SURVEY && sim.us >= from + 700 * MS && sim.us < from + 760 * MS && r2 - r1 <= 4 && sim.busy_readings == busy);
  expect("the link is up as that pass ends, and nothing is measured before the main loop has had its look at it: the pass is over there", !gp_usb_was_set_up && !sim.main_conf);
  poll();
  expect("in the next turn the main loop has noted it, the port has too, and the survey goes on", sim.main_conf && gp_usb_was_set_up && sim.gd_readings > r2 + 50);
  expect("the link is up: the job goes on and is whole", j_until(j_over, 60000) && j_on("I5") && says("READY") && G.d.trace_n == 767 && sim.busy_readings == busy && sim.gd_readings == r + 768);

  // One that never finishes
  sim.usb_busy_from = sim.usb_busy_until = 0; sim.usb_host_at = sim.usb_conf_at = 0;
  off_on();
  expect("again without: a survey begun", j_walk() && j_begin(0, 200));
  from = sim.us + 30 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 6000 * MS;
  sim.usb_host_at = from;
  ended = j_until(j_ended, 5000);
  snprintf(b, sizeof b, "a computer that is still setting the link up after 3 s: the job ends (signal off %.2f s after it began)", ((double)sim.gd_rf_off_us - (double)from) / 1e6);
  expect(b, ended && gp.why == GP_WHY_USB && !sim.rf_on && sim.gd_rf_off_us >= from + 3000 * MS && sim.gd_rf_off_us < from + 3200 * MS);
  sim.usb_busy_from = sim.usb_busy_until = 0;
  j_until(j_over, 2000);
  j_expect_at("the same screen", "X_usb");

  // One that begins late in the countdown and does not finish: the countdown's time limit has room for
  // the wait, so the job ends as what it is, 3 s after the computer came, and not as "took too long"
  sim.usb_host_at = 0;
  off_on();
  r = sim.gd_readings;
  int counting = j_walk();
  j_measure(0);
  counting = counting && j_until(j_counting, 500);
  uint64_t c0 = (uint64_t)gp.t0 * 1000;
  from = c0 + 2500 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 6000 * MS;
  sim.usb_host_at = from;
  ended = j_until(j_ended, 6000);
  snprintf(b, sizeof b, "a computer begins to set the link up 2.5 s into the countdown and does not finish: the job waits for it, and ends 3 s after it came (%.3f s), "
           "inside the countdown's own limit of %.0f s", ((double)sim.us - (double)from) / 1e6, gp_phases[GP_COUNTDOWN].limit_ms / 1e3);
  expect(b, counting && ended && gp.why == GP_WHY_USB && sim.us >= from + 3000 * MS && sim.us < from + 3100 * MS && sim.us < c0 + gp_phases[GP_COUNTDOWN].limit_ms * MS &&
            sim.gd_readings == r && !sim.rf_on);
  sim.usb_busy_from = sim.usb_busy_until = 0;
  j_until(j_over, 2000);
  j_expect_at("the screen says why: the computer, not a time limit", "X_usb");

  // One that begins in the countdown's last moments and is done in 1.2 s
  sim.usb_host_at = 0;
  off_on();
  r = sim.gd_readings; busy = sim.busy_readings;
  counting = j_walk();
  j_measure(0);
  counting = counting && j_until(j_counting, 500);
  c0 = (uint64_t)gp.t0 * 1000;
  from = c0 + 2950 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 1200 * MS;
  sim.usb_host_at = from; sim.usb_conf_at = from + 1200 * MS;
  int surveying = j_until(j_surveying, 6000);
  uint64_t s0 = (uint64_t)gp.t0 * 1000;
  snprintf(b, sizeof b, "a computer begins to set the link up 2.95 s into the countdown and is done 1.2 s later: the job waits for it, and the survey begins (%.2f s after the countdown did)",
           ((double)s0 - (double)c0) / 1e6);
  expect(b, counting && surveying && s0 >= from + 1200 * MS && s0 < from + 1300 * MS && sim.gd_readings == r);
  expect("and is whole, with no reading begun while the link was being set up", j_until(j_over, 60000) && j_on("I5") && says("READY") && G.d.trace_n == 767 && sim.busy_readings == busy && sim.gd_readings == r + 768);

  // One that had the link set up, and sets it up anew for longer than 3 s
  sim.usb_busy_from = sim.usb_busy_until = 0; sim.usb_host_at = sim.usb_conf_at = 0;
  sim.usb_host = sim.usb_conf = 1;
  off_on();
  expect("with a computer that has set the link up: a survey begun", j_walk() && j_begin(0, 200) && gp_usb_was_set_up);
  busy = sim.busy_readings;
  from = sim.us + 30 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 6000 * MS;
  ended = j_until(j_ended, 5000);
  snprintf(b, sizeof b, "it begins to set the link up anew and is not done in 3 s: the job ends, though the link was set up before (signal off %.2f s after it began), and no reading was begun meanwhile",
           ((double)sim.gd_rf_off_us - (double)from) / 1e6);
  expect(b, ended && gp.why == GP_WHY_USB && !sim.rf_on && sim.gd_rf_off_us >= from + 3000 * MS && sim.gd_rf_off_us < from + 3200 * MS && sim.busy_readings == busy);
  sim.usb_busy_from = sim.usb_busy_until = 0;
  j_until(j_over, 2000);
  j_expect_at("the same screen", "X_usb");

  // The jog during such a wait, with the link set up before: the wait is left at once, and the press is not acted on
  hold_left();
  expect("another survey begun", j_on("I3") && j_begin(0, 200) && gp_usb_was_set_up);
  from = sim.us + 30 * MS;
  sim.usb_busy_from = from; sim.usb_busy_until = from + 700 * MS;
  uint64_t down = from + 150 * MS, back_at = 0;
  sim_event(down, EV_KEYS, LV_KEY_RIGHT, 0);
  sim_event(down + T_FIRM * MS, EV_KEYS, 0, 0);
  long acted = 0, r_down = 0, r_held = 0;
  int cues = sim.cue_n;
  while (sim.powered && sim.us < from + 700 * MS) {
    poll();
    if (!back_at && sim.us > down) { back_at = sim.us; r_down = sim.gd_readings; acted = sim.acted_n; }
    if (sim.keys) r_held = sim.gd_readings;
    sim_levels(0);
  }
  snprintf(b, sizeof b, "the jog pushed 0.15 s into 0.7 s of a link being set up: the pass that waits for it is over %.1f ms later, and no reading is begun with the jog down or the link busy",
           ((double)back_at - (double)down) / 1e3);
  expect(b, back_at && back_at < down + 60 * MS && r_held == r_down && r_down > 0 && sim.busy_readings == busy);
  expect("that press, 0.4 s long and over before the link is up, is not acted on: the job is still running", gp.phase == GP_SURVEY && sim.acted_n == acted && sim.cue_n == cues && j_on("I5"));
  expect("and the survey is whole", j_until(j_over, 60000) && j_on("I5") && says("READY") && G.d.trace_n == 767 && sim.busy_readings == busy);
  sim.usb_busy_from = sim.usb_busy_until = 0;
  sim.usb_host = sim.usb_conf = 0;

  // Not back to the main loop with the jog down, while a computer was seen that set nothing up
  sim.usb_host_at = 0;
  for (int set_up = 0; set_up < 2; set_up++) {
    sim.usb_host = 1; sim.usb_conf = set_up;
    off_on();
    hold_right();
    j_expect_at("the guide's first screen", "G0");
    int cues = sim.cue_n, back = 0;
    uint64_t t0 = sim.us, longest = 0;
    long gone = sim.main_handovers;
    jog_at(100, LV_KEY_RIGHT, 10000);                 // (the main loop's 10 s for such a computer run out while it is held)
    while (sim.powered && sim.us < t0 + 11000 * MS) {
      uint64_t a = sim.us;
      poll();
      back += sim.keys != 0;
      if (sim.us - a > longest) longest = sim.us - a;
      sim_levels(0);
    }
    if (!set_up) {
      snprintf(b, sizeof b, "a computer seen that set nothing up, and the jog held for 10 s: the port does not go back to the main loop until it is let go "
               "(its longest turn: %.2f s), LET GO came up meanwhile, and the hold did nothing", longest / 1e6);
      expect(b, back == 0 && longest > 9900 * MS && sim.cue_n == cues + 1 && j_on("G0"));
      expect("the main loop's 10 s ran out in that time: it handed over when it got its turn again, with the jog let go, and not before", sim.main_handovers == gone + 1 && !sim.gd_usb_boot);
    } else expect("with the link set up there is no such wait: the main loop goes round with the jog held, and hands over to nothing",
                  back > 100 && longest < 3000 * MS && j_on("G0") && sim.main_handovers == gone);
    idle(3);
    expect("the jog let go, LET GO is off the picture and the jog is listened to", !sim.cue_up && !cue_showing() && !key_wait_up);
  }

  // The same hold with a contact that opens for 1 to 10 ms, thirty times: that is not letting go
  sim.usb_host = 1; sim.usb_conf = 0;
  off_on();
  hold_right();
  j_expect_at("the guide's first screen", "G0");
  {
    uint64_t t0 = sim.us, t_down = t0 + 100 * MS, t_up = t0 + 8100 * MS, longest = 0;
    int back = 0, opens = 0;
    sim_event(t_down, EV_KEYS, LV_KEY_RIGHT, 0);
    for (uint64_t at = t_down + 700 * MS; at + 200 * MS < t_up && opens < 30; at += 241 * MS, opens++) {
      sim_event(at, EV_KEYS, 0, 0);
      sim_event(at + (uint64_t)(1 + opens % 10) * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    }
    sim_event(t_up, EV_KEYS, 0, 0);
    while (sim.powered && sim.us < t0 + 9000 * MS) {
      uint64_t a = sim.us;
      poll();
      back += sim.us > t_down + 30 * MS && sim.us < t_up;      // a turn that ended while the jog was held
      if (sim.us - a > longest) longest = sim.us - a;
      sim_levels(0);
    }
    snprintf(b, sizeof b, "held for 8 s, the contact open for 1 to 10 ms %d times: the port never went back to the main loop in that time (its longest turn: %.2f s)", opens, longest / 1e6);
    expect(b, opens == 30 && back == 0 && longest > 7900 * MS && j_on("G0"));
    idle(3);
    expect("let go for good: the jog is listened to", !key_wait_up && !gp_usb_pressed);
  }

  // The computer goes away while the jog is held, and is seen again a quarter of a second later: the wait
  // is not over for that. (Meanwhile the main loop would not hand over; the moment the computer is back it may.)
  sim.usb_host = 1; sim.usb_conf = 0;
  off_on();
  hold_right();
  idle(20);
  {
    uint64_t t0 = sim.us, longest = 0;
    int back = 0;
    sim.usb_gone_from = t0 + 3650 * MS; sim.usb_gone_until = t0 + 3900 * MS;   // (after LET GO's own wait, which is one turn)
    jog_at(1, LV_KEY_RIGHT, 4000);
    while (sim.powered && sim.us < t0 + 5000 * MS) {
      uint64_t a = sim.us;
      poll();
      back += sim.keys != 0;
      if (sim.us - a > longest) longest = sim.us - a;
      sim_levels(0);
    }
    snprintf(b, sizeof b, "the jog held for 4 s, and for a quarter of a second near the end no computer is seen: the port keeps the turn until the jog is let go (%.2f s)", longest / 1e6);
    expect(b, back == 0 && longest > 3900 * MS && j_on("G0"));
    sim.usb_gone_from = sim.usb_gone_until = 0;
  }

  // The contact of a held jog opens for 8 ms in the very moment it is read, at each of the next forty
  // readings in turn, whoever makes them: no single reading of it open ends the wait
  {
    int back = 0, opened = 0, at_g0 = 0;
    for (int n = 1; n <= 40; n++) {
      sim.usb_host = 1; sim.usb_conf = 0;
      off_on();
      hold_right();
      uint64_t t0 = sim.us, t_down = t0 + 100 * MS, t_up = t0 + 5100 * MS;
      sim_event(t_down, EV_KEYS, LV_KEY_RIGHT, 0);
      sim_event(t_up, EV_KEYS, 0, 0);
      sim.open_after = t_down + 3500 * MS; sim.open_us = 8 * MS; sim.open_read = n;
      while (sim.powered && sim.us < t0 + 6000 * MS) {
        poll();
        back += sim.us > t_down + 30 * MS && sim.us < t_up;
        sim_levels(0);
      }
      opened += sim.open_read == 0;
      at_g0 += j_on("G0");
      sim.open_read = 0;
    }
    snprintf(b, sizeof b, "the jog held for 5 s and its contact open for 8 ms just as it is read, at the 1st to the 40th reading in turn (%d times): "
             "the port went back to the main loop %d times while it was held", opened, back);
    expect(b, opened == 40 && back == 0 && at_g0 == 40);
  }

  // A computer that is seen, gone for a moment as the port looks, and back as the main loop does (a
  // reset of the bus, say): the port has seen one since switch-on, and that is what counts
  sim.usb_host = 1; sim.usb_conf = 0;
  off_on();
  hold_right();
  idle(2);
  {
    uint64_t t0 = sim.us;
    int back = 0, rules = sim.gd_usb_back + sim.gd_usb_boot, came_back = 0;
    sim.usb_gone_from = t0; sim.usb_gone_until = ~0ull;
    sim_event(t0 + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(t0 + 3300 * MS, EV_KEYS, 0, 0);
    while (sim.powered && sim.us < t0 + 4000 * MS) {
      poll();
      if (sim.keys && !came_back) { sim.usb_gone_until = sim.us; came_back = 1; }   // back as the port returns with the jog down, if it does
      back += sim.keys != 0;
      sim_levels(0);
    }
    expect("no computer is seen as the jog is pushed, one was before, and it is back the moment after: the port did not go back to the main loop with the jog down",
           back == 0 && sim.gd_usb_back + sim.gd_usb_boot == rules && j_on("G0"));
    sim.usb_gone_from = sim.usb_gone_until = 0;
  }

  // A computer first seen while the jog is already held and waited for, the contact open for 8 ms just
  // as the port then looks at it: held is held, and the port does not go back with a computer seen
  {
    int back = 0, opened = 0, seen = 0;
    for (int n = 1; n <= 12; n++) {
      sim.usb_host = 0; sim.usb_conf = 0;
      off_on();
      hold_right();
      uint64_t t0 = sim.us, t_down = t0 + 100 * MS, t_up = t0 + 5100 * MS;
      sim_event(t_down, EV_KEYS, LV_KEY_RIGHT, 0);
      sim_event(t_up, EV_KEYS, 0, 0);
      sim.usb_host_at = t_down + 3500 * MS;
      sim.open_after = sim.usb_host_at; sim.open_us = 8 * MS; sim.open_read = n;
      while (sim.powered && sim.us < t0 + 6000 * MS) {
        poll();
        back += gp_usb_seen && sim.us < t_up;
        sim_levels(0);
      }
      opened += sim.open_read == 0;
      seen += gp_usb_seen;
      sim.open_read = 0; sim.usb_host_at = 0;
    }
    snprintf(b, sizeof b, "a computer first seen 3.5 s into a hold of 5 s, the contact open for 8 ms at the 1st to the 12th reading after that (%d times): "
             "the port went back to the main loop %d times with the computer seen and the jog held", opened, back);
    expect(b, opened == 12 && seen == 12 && back == 0);
  }

  // The port's note that the link was set up is never ahead of the main loop's own. The main loop
  // looks at the link once a turn, just before it calls the port. A link that reads set up as the
  // port is entered, was not yet when the main loop looked, and is lost again within that turn:
  // the main loop has seen nothing, and would hand over; so the port must not count it either
  for (int when = 0; when < 2; when++) {
    sim.usb_host = 1; sim.usb_conf = 0; sim.usb_conf_at = sim.usb_conf_until = 0;
    off_on();
    hold_right();
    idle(20);
    uint64_t t0 = sim.us, longest = 0;
    int back = 0;
    // 0: set up from just after the main loop's look until 5 ms into the port's turn. 1: only in the middle of a turn, while the jog is held
    if (!when) { sim.usb_conf_at = t0 - 3; sim.usb_conf_until = t0 + 5 * MS; }
    else { sim.usb_conf_at = t0 + 1500 * MS; sim.usb_conf_until = t0 + 1900 * MS; }
    jog_at(1, LV_KEY_RIGHT, 4000);
    while (sim.powered && sim.us < t0 + 5000 * MS) {
      uint64_t a = sim.us;
      poll();
      back += sim.keys != 0;
      if (sim.us - a > longest) longest = sim.us - a;
      sim_levels(0);
    }
    snprintf(b, sizeof b, "%s, the jog held for 4 s: neither the main loop nor the port counts it, and the port keeps the turn while the jog is down (%.2f s)",
             when ? "the link reads set up for 0.4 s in the middle of a turn of the port's and is lost again"
                  : "the link reads set up from just after the main loop's look at it until 5 ms into the port's turn", longest / 1e6);
    expect(b, !sim.main_conf && !gp_usb_was_set_up && back == 0 && longest > 3900 * MS && j_on("G0") && !sim.gd_usb_back);
    sim.usb_conf_at = sim.usb_conf_until = 0;
  }
  // ... and one that stays: the main loop sees it at its next look, and the port counts it the turn after
  sim.usb_host = 1; sim.usb_conf = 0;
  off_on();
  hold_right();
  idle(20);
  sim.usb_conf_at = sim.us - 3;
  poll();
  int first = gp_usb_was_set_up, main_first = sim.main_conf;
  poll();
  int second = gp_usb_was_set_up, main_second = sim.main_conf;
  poll();
  expect("a link set up just after the main loop's look, which stays: the main loop notes it a turn later, and the port not before the main loop, and by the turn after that",
         !first && !main_first && main_second && (!second || main_second) && gp_usb_was_set_up && !sim.gd_usb_back);
  sim.usb_host = sim.usb_conf = 0; sim.usb_conf_at = 0;
  j_rules("a computer on USB");
}

//------------------------------------------------------------------------------
static void j_no_reading(void)
{
  char b[300];
  j_open("76. Readings that fail, and readings that are far off", SAVED_ERASED);
  attach(DEV_OPEN);
  sim.noise_off = 1;
  long r = sim.gd_readings, calls = sim.flash_calls;
  sim.fail_after = 0; sim.meas_fail = 1000000;
  j_measure(0);
  expect("every reading fails: three tries at the first reading and at each of four points, then STOPPED G-06",
         j_until(j_over, 20000) && j_by_itself(GD_STOP_NO_READING) && sim.gd_readings == r + 15 && sim.flash_calls == calls);
  j_shot("J_stopped_G-06");
  hold_left();
  j_expect_at("BACK is where it was begun", "I3");
  sim.meas_fail = 0;
  expect("with readings again, the survey is whole", j_survey(0) && gp.missing == 0);

  // Tried again at the point
  j_again();
  r = sim.gd_readings;
  sim.fail_after = sim.readings + 300; sim.meas_fail = 2;
  int ok = j_survey(0), worst = 0;
  for (int i = 0; i < 767; i++) { int d = abs(gp_trace[i] - j_model(gp_khz[i])); if (d > worst) worst = d; }
  expect("two readings in a row fail: the third try at that point is kept, and no point is missing", ok && sim.gd_readings == r + 770 && gp.missing == 0 && worst <= 2);
  expect("the marker says that two readings were tried again", gp_mark.have && gp_mark.m.retried == 2);

  // A point with no reading takes its neighbour's
  j_again();
  r = sim.gd_readings;
  sim.gd_point_no = 0; sim.gd_last_khz = 0; sim.gd_fail_every = 100;
  ok = j_survey(0);
  int copied = 0, others = 0;
  for (int i = 1; i < 767; i++) {
    if ((i + 1) % 100 == 0) copied += gp_trace[i] == gp_trace[i - 1];
    else others += abs(gp_trace[i] - j_model(gp_khz[i])) > 2;
  }
  expect("every hundredth point gives no reading in three tries: each of the seven takes the reading before it, and the survey is whole",
         ok && gp.missing == 7 && copied == 7 && !others && sim.gd_readings == r + 768 + 14);
  expect("the marker: fourteen readings tried again", gp_mark.have && gp_mark.m.retried == 14);

  // Three in a row are allowed, four are not
  j_again();
  sim.gd_fail_every = 0;
  sim.fail_after = sim.readings + 300; sim.meas_fail = 9;
  expect("three points in a row without a reading: still whole", j_survey(0) && gp.missing == 3);
  j_again();
  sim.fail_after = sim.readings + 300; sim.meas_fail = 12;
  j_measure(0);
  expect("four in a row: STOPPED G-06", j_until(j_over, 60000) && j_by_itself(GD_STOP_NO_READING));
  sim.meas_fail = 0;

  // More than one point in ten
  j_again();
  sim.gd_point_no = 0; sim.gd_last_khz = 0; sim.gd_fail_every = 9;
  j_measure(0);
  ok = j_until(j_over, 60000);
  snprintf(b, sizeof b, "every ninth point without a reading: STOPPED G-06 at the 77th of them, more than one in ten of 767 (point %ld)", sim.gd_point_no);
  expect(b, ok && j_by_itself(GD_STOP_NO_READING) && gp.missing == 77 && sim.gd_point_no == 9 * 77);
  sim.gd_fail_every = 0;

  // A reading that comes with a warning of the board's is a reading, and the marker counts the points
  static const struct { int flag; const char *what; } warn[4] = {{LV_WARN_CLIP, "the receiver clipped"}, {LV_WARN_LOWREF, "the reference signal was weak"},
                                                                {LV_WARN_LOST, "conversions were lost"}, {0, "(none)"}};
  for (int i = 0; i < 4; i++) {
    j_again();
    sim.meas_flag = warn[i].flag;
    ok = j_survey(0);
    sim.meas_flag = 0;
    snprintf(b, sizeof b, "every reading comes with the board's warning %s: the survey is whole, and its marker says at how many points (clipped %d, weak reference %d, conversions lost %d)",
             warn[i].what, gp_mark.m.clipped, gp_mark.m.low_ref, gp_mark.m.lost);
    expect(b, ok && gp_mark.have && gp_mark.m.clipped == (i == 0 ? 767 : 0) && gp_mark.m.low_ref == (i == 1 ? 767 : 0) && gp_mark.m.lost == (i == 2 ? 767 : 0) && !gp_mark.m.retried);
  }

  // A reading that is far off is read again
  j_again();
  antenna(915e6, 12, 70);
  r = sim.gd_readings;
  sim.spike_every = 100;
  ok = j_survey(0);
  snprintf(b, sizeof b, "every hundredth reading 2.5 times too large: those points were read again (%d), and the trace is what is on PORT 1 (furthest off: %d of 10,000)", gp.again, j_trace_off());
  expect(b, ok && gp.again >= 7 && gp.again < 40 && sim.gd_readings == r + 768 + gp.again && j_trace_off() <= 20);
  expect("and shows one dip, at 915 MHz", G.d.n_dips == 1 && abs((int)G.d.dip[0].khz - 915000) < 5000);
  sim.spike_every = 0; sim.noise_off = 0;
  j_rules("readings that fail");
}

//------------------------------------------------------------------------------
static void j_done_step(void) { gp_done(); }
static void j_deadlines(void)
{
  char b[300];
  j_open("77. Every phase ends when its time is up; a phase that is not built ends at once", SAVED_ERASED);
  attach(DEV_LOAD);
  int whole = 1, unbuilt = 0, counted = 0;
  for (int p = GP_WAIT_RELEASE; p < GP_STOPPED; p++) {
    whole &= gp_phases[p].limit_ms > 0 && (!gp_phases[p].measures || (gp_phases[p].points > 0 && gp_phases[p].points <= 4 * GP_POINTS_MAX));
    unbuilt += !gp_phases[p].built;
  }
  for (int k = 0; k < GD_JOBS; k++) counted += gp_phases[gp_first[k]].points > GP_COUNT_POINTS;
  expect("each of the plan's 15 phases has its row: a time limit, and for one that measures the most points it may take. Eight are not built yet",
         whole && unbuilt == 8 && GP_PHASES == 17 && GP_STOPPED - GP_WAIT_RELEASE == 15);
  expect("three kinds of job begin with a sweep of more than 100 points, and so with the countdown: the survey, a calibration part, the search for a dip", counted == 3);

  // The countdown
  long r = sim.gd_readings, calls = sim.flash_calls;
  j_measure(0);
  j_until(j_counting, 500);
  uint64_t t0 = (uint64_t)gp.t0 * 1000;
  jog_at(1200, LV_KEY_LEFT, 9000);
  run_until(t0 + 6900 * MS);
  expect("the jog pushed in the countdown and held: 6.9 s after it began the countdown still waits", gp.phase == GP_COUNTDOWN && sim.gd_readings == r);
  run_until(t0 + 7600 * MS);
  expect("at 7 s its time is up (3 s of counting, 3 s for a computer on USB, and 1 s): ended, with the jog down, and nothing measured",
         gp_phases[GP_COUNTDOWN].limit_ms == 7000 && gp.phase == GP_STOPPED && gp.why == GD_STOP_DEADLINE && sim.gd_readings == r && j_on("I5") && sim.keys);
  run();
  j_until(j_over, 2000);
  expect("let go: STOPPED G-01", j_by_itself(GD_STOP_DEADLINE));
  j_shot("J_stopped_G-01");

  // The survey: every reading takes 0.1 s longer than it should
  j_again();
  r = sim.gd_readings;
  sim.slow_us = 100000;
  j_measure(0);
  j_until(j_surveying, 6000);
  t0 = (uint64_t)gp.t0 * 1000;
  int ended = j_until(j_ended, 100000);
  int at = gp.point;
  snprintf(b, sizeof b, "readings of 0.112 s each: the survey ends when its %.1f s are up (signal off %.3f s after it began, at point %d of 767)",
           gp_phases[GP_SURVEY].limit_ms / 1e3, ((double)sim.gd_rf_off_us - (double)t0) / 1e6, at);
  expect(b, ended && gp.why == GD_STOP_DEADLINE && !sim.rf_on && at > 100 && at < 767 &&
            sim.gd_rf_off_us >= t0 + gp_phases[GP_SURVEY].limit_ms * MS && sim.gd_rf_off_us < t0 + (gp_phases[GP_SURVEY].limit_ms + 150) * MS);
  sim.slow_us = 0;
  j_until(j_over, 2000);
  expect("STOPPED G-01, and nothing written", j_by_itself(GD_STOP_DEADLINE) && sim.flash_calls == calls && !gp_mark.have);

  // DONE: the jog goes down as the last reading comes back, and stays down
  j_again();
  r = sim.gd_readings;
  j_measure(0);
  sim.jog_at_reading = r + 768; sim.jog_at_ms = 10000;
  ended = j_until(j_ended, 60000);
  snprintf(b, sizeof b, "the jog pushed as the last reading comes back, and held: nothing is written, and 7 s on the job's time is up (%.2f s after that reading)",
           ((double)sim.us - (double)sim.jog_at_us) / 1e6);
  expect(b, ended && gp.phase == GP_STOPPED && gp.why == GD_STOP_DEADLINE && sim.keys && !sim.rf_on && sim.avg == 0 && sim.flash_calls == calls && sim.gd_readings == r + 768 &&
            gp_phases[GP_DONE].limit_ms == 7000 && sim.us >= sim.jog_at_us + 7000 * MS && sim.us < sim.jog_at_us + 7700 * MS);
  run();
  j_until(j_over, 2000);
  expect("let go: STOPPED G-01, and no marker", j_by_itself(GD_STOP_DEADLINE) && sim.flash_calls == calls && !gp_mark.have);
  sim.jog_at_reading = 0;

  // The marker's write fails
  j_again();
  j_begin(0, 600);
  sim.flash_fail = 1;
  expect("the chip refuses the marker's erase: STOPPED G-02, and no marker", j_until(j_over, 10000) && j_by_itself(GD_STOP_FLASH) && !gp_mark.have);
  j_shot("J_stopped_G-02");
  expect("the next survey writes it", j_again() && j_survey(0) && gp_mark.have && gp_mark.m.surveys == 1);

  // A chip that says the marker was written, and wrote nothing: what the port believes is what it reads back
  j_again();
  j_begin(0, 600);
  sim.flash_silent = 2;
  expect("both writes of the marker answer yes and leave flash as it was: STOPPED G-02, and the marker is still the one from before, survey 1",
         j_until(j_over, 10000) && j_by_itself(GD_STOP_FLASH) && sim.flash_silent == 0 && gp_mark.have && gp_mark.m.surveys == 1);
  j_again();
  j_begin(0, 600);
  sim.flash_fail = 1;
  expect("the chip refuses the erase with a marker there: STOPPED G-02, and that marker is still read", j_until(j_over, 10000) && j_by_itself(GD_STOP_FLASH) && gp_mark.have && gp_mark.m.surveys == 1);
  sim.flash_fail = 0;
  expect("the next survey writes survey 2", j_again() && j_survey(0) && gp_mark.have && gp_mark.m.surveys == 2);

  // The marker's write is put off: the jog reads down for 8 ms just as the erase of its sector ends (too short to be a press)
  j_again();
  j_begin(0, 600);
  long writes = sim.gd_flash_calls;
  int presses = sim.cue_n;
  sim.jog_at_flash = writes + 1; sim.jog_at_flash_us = US_ERASE - 2000; sim.jog_at_ms = 8;
  int written = j_until(j_over, 20000);
  expect("the jog reads down as the erase of the marker's sector ends: what was to be written is not, the next pass begins again, and the marker is whole (an erase, then an erase and two writes)",
         written && j_on("I5") && says("READY") && gp_mark.have && gp_mark.m.surveys == 3 && sim.gd_flash_calls == writes + 4 && sim.cue_n == presses && !sim.flash_bad);
  sim.jog_at_flash = 0;

  // The step that writes the marker, come to when the phase's time is already up. No pass gets that far as things
  // are (its own look at the clock comes a few calls before), so the step is called from here
  j_again();
  j_begin(0, 600);
  long calls_then = sim.flash_calls;
  gp_phase(GP_DONE);
  gp.deadline = lv_ms();
  int back = j_in_poll(j_done_step);
  expect("the step that writes the marker, begun with the time of its phase up: it writes nothing, and the job has ended",
         back && gp.phase == GP_STOPPED && gp.why == GD_STOP_DEADLINE && sim.flash_calls == calls_then && !sim.rf_on);
  j_until(j_over, 2000);
  expect("STOPPED G-01, and the marker is the one from before", j_by_itself(GD_STOP_DEADLINE) && gp_mark.have && gp_mark.m.surveys == 3);

  // The check of the grid
  j_again();
  r = sim.gd_readings;
  sim.grid_bad = 1;
  j_measure(0);
  expect("the grid is not the one of 767 points: STOPPED G-03, and nothing measured", j_until(j_over, 3000) && j_by_itself(GD_STOP_SELF_CHECK) && sim.gd_readings == r);
  sim.grid_bad = 0;

  // The jobs and phases of later milestones
  static const char *const kind[GD_JOBS] = {"", "", "", "the search for a dip", "the live view", "a second look", ""};
  for (int k = GD_JOB_FIND; k <= GD_JOB_AGAIN; k++) {
    if (!j_again()) continue;
    r = sim.gd_readings;
    j_measure(0);
    gp_start((uint8_t)k);
    uint64_t began = sim.us;
    int shown = j_until(j_over, 10000), counts = gp_phases[gp_first[k]].points > GP_COUNT_POINTS;
    snprintf(b, sizeof b, "%s is not built: STOPPED G-07 %s, nothing measured, the signal never on", kind[k], counts ? "after its countdown" : "at once, with no countdown");
    expect(b, shown && j_by_itself(GD_STOP_NOT_BUILT) && sim.gd_readings == r && (counts ? sim.us - began > 3000 * MS && sim.us - began < 4500 * MS : sim.us - began < 1500 * MS));
    if (k == GD_JOB_FIND) j_shot("J_stopped_G-07");
  }
  static const uint8_t later[] = {GP_CLOSEUP_1, GP_CLOSEUP_2, GP_CLOSEUP_3, GP_CLOSEUP_4, GP_THIRD_MODE};
  int ended_n = 0;
  for (int i = 0; i < 5; i++) {
    if (!j_again()) continue;
    j_measure(0);
    j_until(j_surveying, 6000);
    r = sim.gd_readings;
    gp_phase(later[i]);
    ended_n += j_until(j_over, 3000) && j_by_itself(GD_STOP_NOT_BUILT) && sim.gd_readings <= r;
  }
  expect("the five phases that only follow others (the four close-ups, the third mode): each ends in STOPPED G-07, nothing measured", ended_n == 5);
  j_rules("every phase's time limit");
}

//------------------------------------------------------------------------------
static void j_wipe_guide(void)
{
  sim_flash_writable(1);
  memset(SIM_FLASH + (LV_GUIDE_STATE - LV_FLASH_BASE), 0xFF, LV_GUIDE_END - LV_GUIDE_STATE);   // (the calibration stays)
  sim_flash_writable(0);
}
// A survey in which the power goes in call `cut` to flash of the marker's write: 1 the erase, 2 what it holds, 3 its header
static int j_cut_survey(int cut)
{
  if (!j_again() || !j_begin(0, 600)) return 0;
  sim.flash_cut = cut;
  j_until(j_off, 10000);
  sim.flash_cut = 0;
  return !sim.powered && sim.halt_why == HALT_POWER_CUT;
}
// A marker made here, behind the firmware's back, in state sector 0 or 1
static void j_put(int sector, uint32_t magic, int version, int rev, int len, uint32_t seq, const gp_mark_t *m, int sum_off)
{
  uint8_t data[32] = {0};
  memcpy(data, m, sizeof *m);
  gp_head_t h = {magic, (uint8_t)version, (uint8_t)rev, (uint16_t)len, seq, 0};
  h.sum = gp_sum(&h, data) + (uint32_t)sum_off;
  uint8_t *at = SIM_FLASH + (GP_MARK_ADDR - LV_FLASH_BASE) + sector * LV_FLASH_SECTOR;
  sim_flash_writable(1);
  memset(at, 0xFF, LV_FLASH_SECTOR);
  memcpy(at, &h, sizeof h);
  memcpy(at + sizeof h, data, sizeof data);
  sim_flash_writable(0);
}
static int j_reads(const gp_mark_t *m, uint32_t magic, int version, int rev, int len, int sum_off)
{
  j_wipe_guide();
  j_put(0, magic, version, rev, len, 1, m, sum_off);
  gp_mark_load();
  return gp_mark.have;
}
static void j_power_cuts(void)
{
  static const char *const call[4] = {"", "the erase", "the write of what it holds", "the write of its header"};
  char b[300];
  j_section("78. The power goes in every call to flash of the marker's write, and markers that are not right", SAVED_ERASED);
  attach(DEV_LOAD);
  for (int cut = 1; cut <= 3; cut++) {
    j_wipe_guide();
    off_on();
    int went = j_cut_survey(cut);
    off_on();
    snprintf(b, sizeof b, "no marker yet, the power goes in %s: at the next start there is none, and the next survey writes survey 1", call[cut]);
    expect(b, went && !gp_mark.have && !gp_rec_load(GP_MARK_ADDR, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t)) && j_again() && j_survey(0) && gp_mark.have && gp_mark.m.surveys == 1);
    went = j_cut_survey(cut);
    off_on();
    snprintf(b, sizeof b, "one marker, the power goes in %s of the second: the first is still read, whole, and the next survey writes survey 2", call[cut]);
    expect(b, went && gp_mark.have && gp_mark.m.surveys == 1 && gp_mark.m.points == 767 && gp_mark.m.batt_mv == sim.vbat_mv && j_again() && j_survey(0) && gp_mark.m.surveys == 2);
    went = j_cut_survey(cut);
    off_on();
    snprintf(b, sizeof b, "two markers, the power goes in %s of the third, which goes over the older: the newer is still read, and the next survey writes survey 3", call[cut]);
    expect(b, went && gp_mark.have && gp_mark.m.surveys == 2 && gp_mark.m.points == 767 && j_again() && j_survey(0) && gp_mark.m.surveys == 3);
  }

  // What is read as a marker, and what as none
  const gp_mark_t good = {7, 767, 3950, 1430, 300};
  gp_mark_t m = good;
  int rev = GUIDE_TABLE_REV, len = sizeof(gp_mark_t);
  expect("a marker made here as the firmware makes it is read: survey 7", j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0) && gp_mark.m.surveys == 7 && gp_mark.m.ref_min == 300);
  expect("another magic number: none", !j_reads(&good, GP_MARK_MAGIC ^ 0x100, GP_MARK_VERSION, rev, len, 0));
  expect("another version: none", !j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION + 1, rev, len, 0));
  expect("made for other lists of the guide (GUIDE_TABLE_REV): none", !j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev + 1, len, 0));
  expect("another length: none", !j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len - 2, 0) && !j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len + 2, 0));
  expect("a checksum that is one off: none", !j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 1));
  j_reads(&good, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  sim_flash_writable(1);
  SIM_FLASH[GP_MARK_ADDR - LV_FLASH_BASE + sizeof(gp_head_t) + 5] ^= 0x10;
  sim_flash_writable(0);
  gp_mark_load();
  expect("one bit of what it holds changed: none", !gp_mark.have);
  int none = 0;
  m = good; m.surveys = 0;    none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.points = 1;     none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.points = 1281;  none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.batt_mv = 6001; none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.temp_mv = -1;   none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.temp_mv = 3301; none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.clipped = 768;  none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.low_ref = 768;  none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.lost = 768;     none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.retried = 1535; none += !j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  expect("whole, with the right checksum, and one figure out of its range (no survey, 1 point, 1281 points, 6001 mV, a temperature below 0 or above 3300 mV, "
         "more points with a warning than there are points, more readings tried again than two a point): none, ten times", none == 10);
  int in = 0;
  m = good; m.points = 2;     in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.points = 1280;  in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.batt_mv = 6000; in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.batt_mv = 0;    in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.temp_mv = 0;    in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.temp_mv = 3300; in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0);
  m = good; m.clipped = 767;  in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0) && gp_mark.m.clipped == 767;
  m = good; m.low_ref = 767;  in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0) && gp_mark.m.low_ref == 767;
  m = good; m.lost = 767;     in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0) && gp_mark.m.lost == 767;
  m = good; m.retried = 1534; in += j_reads(&m, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0) && gp_mark.m.retried == 1534;
  expect("at the ends of those ranges it is read, ten times", in == 10);
  // Two of them
  j_wipe_guide();
  m = good; m.surveys = 5; j_put(0, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 5, &m, 0);
  m.surveys = 6;           j_put(1, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 6, &m, 0);
  gp_mark_load();
  expect("two whole ones: the one with the higher number", gp_mark.have && gp_mark.m.surveys == 6);
  m.surveys = 8; j_put(0, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0xFFFFFFFFu, &m, 0);
  m.surveys = 9; j_put(1, GP_MARK_MAGIC, GP_MARK_VERSION, rev, len, 0, &m, 0);
  gp_mark_load();
  expect("also when the number has gone round", gp_mark.have && gp_mark.m.surveys == 9);
  sim_flash_writable(1);
  for (uint32_t i = 0; i < LV_FLASH_SECTOR; i++) SIM_FLASH[GP_MARK_ADDR - LV_FLASH_BASE + LV_FLASH_SECTOR + i] = (uint8_t)(i * 37 + 11);
  sim_flash_writable(0);
  gp_mark_load();
  expect("one whole and one sector of anything at all: the whole one", gp_mark.have && gp_mark.m.surveys == 8);
  sim_flash_writable(1);
  for (uint32_t i = 0; i < LV_FLASH_SECTOR; i++) SIM_FLASH[GP_MARK_ADDR - LV_FLASH_BASE + i] = (uint8_t)(i * 29 + 3);
  sim_flash_writable(0);
  gp_mark_load();
  expect("two sectors of anything at all: none", !gp_mark.have);
  off_on();
  expect("and from that, the next survey writes survey 1", !gp_mark.have && j_again() && j_survey(0) && gp_mark.have && gp_mark.m.surveys == 1);
  // The order of the calls: a power cut finds a sector that says nothing before it finds one that says something wrong
  for (int n = 0; n < 2; n++) {
    const gp_head_t *newest = gp_rec_load(GP_MARK_ADDR, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
    uint32_t to = newest == (const gp_head_t *)(uintptr_t)GP_MARK_ADDR ? GP_MARK_ADDR + LV_FLASH_SECTOR : GP_MARK_ADDR;
    j_again();
    sim.gd_flash_n = 0;
    int done = j_survey(0);
    snprintf(b, sizeof b, "survey %d: three calls to flash, to the sector that does not hold the newest marker (0x%08X): it is erased, what the marker holds is written behind the header's place, and the header last",
             n + 2, to);
    expect(b, done && newest && sim.gd_flash_n == 3 &&
              sim.gd_flash_log[0].erase && sim.gd_flash_log[0].addr == to && sim.gd_flash_log[0].len == LV_FLASH_SECTOR &&
              !sim.gd_flash_log[1].erase && sim.gd_flash_log[1].addr == to + sizeof(gp_head_t) && sim.gd_flash_log[1].len == sizeof(gp_mark_t) &&
              !sim.gd_flash_log[2].erase && sim.gd_flash_log[2].addr == to && sim.gd_flash_log[2].len == sizeof(gp_head_t));
  }
  j_rules("power cuts");
}

//------------------------------------------------------------------------------
// GUIDE STOPPED and the breadcrumb
//------------------------------------------------------------------------------
static int j_ret;
static void j_erase_below(void)  { j_ret = gp_flash_erase(SLOT_ADDR(0), LV_FLASH_SECTOR); }
static void j_write_below(void)  { j_ret = gp_flash_write(LV_GUIDE_BASE - 16, "0123456789abcdef", 16); }
static void j_erase_above(void)  { j_ret = gp_flash_erase(LV_GUIDE_END, LV_FLASH_SECTOR); }
static void j_write_across(void) { j_ret = gp_flash_write(LV_GUIDE_END - 8, "0123456789abcdef", 16); }
static void j_erase_inside(void) { j_ret = gp_flash_erase(LV_GUIDE_END - LV_FLASH_SECTOR, LV_FLASH_SECTOR); }
static void j_write_inside(void) { j_ret = gp_flash_write(LV_GUIDE_END - 16, "0123456789abcdef", 16); }
static void j_canary(void)       { gp_guard_failed(); }
static void j_console_erase(void) { j_ret = console_erase(); }
// As a pass of the main loop would call it: 0 if the unit stopped in it
static int j_in_poll(void (*fn)(void))
{
  if (setjmp(sim.halt)) { sim.in_poll = 0; return 0; }
  sim.in_poll = 1;
  fn();
  sim.in_poll = 0;
  return 1;
}
// GUIDE STOPPED is on the panel with this code, drawn with the signal off, and the unit does nothing but ask for the time
static int j_halted(const char *code)
{
  return !sim.powered && sim.halt_why == HALT_GUIDE_STOPPED && port_said("GUIDE STOPPED") && port_said(code) && port_said("Let go of the jog. Switch off and on.") &&
         !sim.halt_rf && !sim.rf_on && sim.avg == 0 && sim.halt_spins >= 1000 && sim.halt_other == 0;
}
static void j_stops(void)
{
  char b[300];
  j_open("79. GUIDE STOPPED, and the breadcrumb at the next start", SAVED_ERASED);
  attach(DEV_OPEN);
  int boots = sim.bootloader;
  expect("a survey begun", j_begin(0, 120));
  long calls = sim.flash_calls;
  gp.count = 60000;                                   // more points than the phase may ever take
  j_until(j_off, 2000);
  expect("the survey's count of points is past its most: GUIDE STOPPED G-05, drawn by the port itself with the signal off, and then nothing but the time is asked for",
         j_halted("G-05") && sim.flash_calls == calls && sim.bootloader == boots);
  shot("J_guide_stopped_G-05");
  expect("that was inside a pass of the job, so the breadcrumb is set: the graph's step, the survey", gp_crumb_rec.magic == GP_CRUMB_MAGIC && gp_crumb_rec.step == GD_I5 &&
         gp_crumb_rec.where == GD_IN_POLL && gp_crumb_rec.phase == GP_SURVEY);
  off_on();
  expect("switched off and on: the unit starts, and has found it", sim.powered && gp_crumb_found() == GD_I5 + 1 && gp_crumb_where == GD_IN_POLL && gp_crumb_rec.magic != GP_CRUMB_MAGIC);
  hold_right();
  snprintf(b, sizeof b, "Last run stopped in step %d: switch off and on once", GD_I5 + 1);
  expect("the guide's first screen says in which step the last run stopped", j_on("G0") && says(b));
  j_shot("J_G0_last_run_stopped");
  off_on();
  hold_right();
  expect("switched off and on once more, it no longer says so", j_on("G0") && !says("Last run stopped") && !gp_crumb_found());

  // What only looks like one. That memory is not cleared at start-up, and holds anything at all after a power-up
  for (int what = 0; what < 3; what++) {
    gp_crumb_rec.magic = GP_CRUMB_MAGIC;
    gp_crumb_rec.step = what == 1 ? GD_STEPS : GD_I5; gp_crumb_rec.phase = GP_SURVEY; gp_crumb_rec.where = GD_IN_POLL; gp_crumb_rec.spare = 0;
    gp_crumb_rec.point = 5;
    gp_crumb_rec.check = gp_crumb_sum() ^ (what == 0 ? 0x00010000u : 0);
    off_on();
    if (what == 0) expect("the breadcrumb's mark with a check word that is one bit off: not a breadcrumb", sim.powered && !gp_crumb_found() && gp_crumb_rec.magic != GP_CRUMB_MAGIC);
    if (what == 1) expect("mark and check word right, for a step the guide does not have: not a breadcrumb", sim.powered && !gp_crumb_found() && gp_crumb_rec.magic != GP_CRUMB_MAGIC);
    if (what == 2) expect("made here as the firmware makes it: found", sim.powered && gp_crumb_found() == GD_I5 + 1);
  }
  off_on();
  hold_right();

  // A phase that does not exist
  expect("another survey", j_walk_in() && j_begin(0, 60));
  int rf_leak = sim.gd_rf_leak, avg_leak = sim.gd_avg_leak;
  gp.phase = GP_PHASES;
  j_until(j_off, 2000);
  expect("the job in a phase that does not exist: GUIDE STOPPED G-05", j_halted("G-05"));
  // (The watch of lv_sim.c saw a signal that was on in no phase it knows, as it should. That was made here, not by the job)
  expect("the simulator's own watch saw that state too", sim.gd_rf_leak > rf_leak && sim.gd_avg_leak > avg_leak);
  sim.gd_rf_leak = rf_leak; sim.gd_avg_leak = avg_leak; sim.gd_bad_s[0] = 0;

  // The two flash wrappers
  static void (*const outside[4])(void) = {j_erase_below, j_write_below, j_erase_above, j_write_across};
  static const char *const where[4] = {"an erase of the first calibration slot", "a write just below the guide's part", "an erase just above it", "a write that runs over its end"};
  for (int i = 0; i < 4; i++) {
    off_on();
    uint64_t was = golden_hash(SIM_FLASH, SIM_FLASH_SIZE);
    calls = sim.flash_calls;
    int back = j_in_poll(outside[i]);
    snprintf(b, sizeof b, "%s, asked of the guide's wrapper: GUIDE STOPPED G-05, and flash is not touched", where[i]);
    expect(b, !back && j_halted("G-05") && sim.flash_calls == calls && golden_hash(SIM_FLASH, SIM_FLASH_SIZE) == was);
  }
  off_on();
  calls = sim.flash_calls;
  sim.keys = LV_KEY_RIGHT;
  j_ret = 7;
  int back = j_in_poll(j_erase_inside), held = j_ret;
  j_ret = 7;
  back += j_in_poll(j_write_inside);
  expect("inside the guide's part with the jog down: both refuse, and nothing is erased or written", back == 2 && held == GP_FLASH_HELD && j_ret == GP_FLASH_HELD && sim.flash_calls == calls);
  sim.keys = LV_KEY_LEFT;
  back = j_in_poll(j_erase_inside);
  expect("the same with it to the left", back && j_ret == GP_FLASH_HELD && sim.flash_calls == calls);
  sim.keys = 0;
  back = j_in_poll(j_erase_inside);
  held = j_ret;
  back += j_in_poll(j_write_inside);
  expect("with the jog let go both are done, in the guide's last sector", back == 2 && held == 1 && j_ret == 1 && sim.flash_calls == calls + 2 &&
         !memcmp(SIM_FLASH + (LV_GUIDE_END - 16 - LV_FLASH_BASE), "0123456789abcdef", 16) && !sim.flash_bad);
  j_in_poll(j_erase_inside);
  idle(5);

  // The stack's guard word. On the unit a guide function that finds its own changed calls __stack_chk_fail() of
  // dipstick.c, which is gp_guard_failed() and nothing else: compile.sh holds the image to that. The call itself
  // is the compiler's and is made on the unit only; from gp_guard_failed() on it is run here.
  back = j_in_poll(j_canary);
  expect("what is done when a stack guard is found changed: GUIDE STOPPED G-04", !back && j_halted("G-04"));

  // The unit stops, as the watchdog would stop it, inside each of the guide's handlers
  // (the last of them, numbered one past the console's erase here: a pass while the guide has the radio and no job runs)
  static const char *const in[] = {"", "a pass of the job", "a hold to the right", "a hold to the left", "a click", "a tap on a key", "a tap on a row",
                                   "the opening of the guide", "the console's erase", "a pass with no job running"};
  int found = 0, gone = 0;
  _Static_assert(GD_IN_ERASE == 8, "the list above names every place the breadcrumb is set");
  for (int w = GD_IN_POLL; w <= GD_IN_ERASE + 1; w++) {
    int step = GD_G0, x = 0, y = 0, where = w <= GD_IN_ERASE ? w : GD_IN_POLL;
    off_on();
    if (w == GD_IN_POLL) { j_walk(); step = GD_I5; }
    else if (w != GD_IN_OPEN) {
      hold_right();
      if (w == GD_IN_BACK || w == GD_IN_KEY) { j_pick("What is this antenna"); step = GD_I1; }
    }
    switch (w) {
      case GD_IN_POLL:   j_measure(0); j_until(j_counting, 500); sim.crumb_trap = where; j_until(j_off, 500); break;
      case GD_IN_CHOOSE: sim.crumb_trap = where; hold_right(); break;
      case GD_IN_BACK:   sim.crumb_trap = where; hold_left(); break;
      case GD_IN_MOVE:   sim.crumb_trap = where; click_right(); break;
      case GD_IN_KEY:    sim.crumb_trap = where; tap_key("BACK"); break;
      case GD_IN_TOUCH:  sim.crumb_trap = where; if (g_row_at(1, &x, &y)) tap(x, y); break;
      case GD_IN_OPEN:   sim.crumb_trap = where; hold_right(); break;               // (from the main menu)
      case GD_IN_ERASE:  sim.crumb_trap = where; j_in_poll(j_console_erase); break;
      default:           idle(3); sim.crumb_trap = where; j_until(j_off, 500); break;   // the guide is open, and no job was begun
    }
    int stopped = !sim.powered && sim.halt_why == HALT_WATCHDOG && !sim.crumb_trap && gp_crumb_rec.magic == GP_CRUMB_MAGIC;
    off_on();
    int ok = stopped && sim.powered && gp_crumb_found() == step + 1 && gp_crumb_where == where;
    hold_right();
    snprintf(b, sizeof b, "Last run stopped in step %d: switch off and on once", step + 1);
    ok = ok && j_on("G0") && says(b);
    if (!ok) printf("       stopped in %s: at the next start the guide says \"%s\"? no (stopped %d, found step %d, where %d)\n", in[w], b, stopped, gp_crumb_found() - 1, gp_crumb_where);
    found += ok;
    off_on();
    hold_right();
    gone += j_on("G0") && !says("Last run stopped") && !gp_crumb_found();
  }
  expect("stopped inside a pass of the job, a hold to the right, a hold to the left, a click, a tap on a key, a tap on a row, the opening of the guide, "
         "the console's erase and a pass with no job running: each time the next start says in which step, and the start after that no longer does", found == 9 && gone == 9);
  expect("and the unit never restarted itself", sim.bootloader == boots);
  expect("the breadcrumb was never left set when the main loop had its turn", sim.gd_crumb_left == 0);
  j_rules("GUIDE STOPPED and the breadcrumb");
}

//------------------------------------------------------------------------------
static void j_battery(void)
{
  static const int mv[3] = {0, 3499, 3500};
  char b[300];
  j_section("80. The battery gate", SAVED_ERASED);
  attach(DEV_LOAD);
  int was = sim.vbat_mv;
  hold_right();
  for (int i = 0; i < 3; i++) {
    sim.vbat_mv = mv[i];
    j_for(700);
    int low = mv[i] == 3499;
    long calls = sim.flash_calls, r = sim.gd_readings;
    j_expect_at("the guide's first screen", "G0");
    snprintf(b, sizeof b, "the battery reads %d mV: %s", mv[i], low ? "too low to calibrate, and the banner says so" : !mv[i] ? "not known, which refuses nothing" : "enough");
    expect(b, gp_batt_low() == low && says("Battery too low to calibrate") == low);
    expect("Calibrate", j_pick("Calibrate") && j_on("C"));
    hold_right();
    j_expect_at(low ? "its MEASURE is refused" : "its MEASURE is not refused: it begins", low ? "X_battery" : "C");
    expect(low ? "nothing runs" : "hands off", low ? !gd_busy() : gd_busy() && says("HANDS OFF"));
    if (!low) { click_right(); expect("a click stops it, where it was begun", j_on("C") && !gd_busy() && says("Stopped.")); }
    expect("nothing was measured, erased or written", sim.flash_calls == calls && sim.gd_readings == r && !sim.rf_on);
    if (low) expect("Battery too low", says("Battery too low"));
    hold_left(); if (low) hold_left();
    j_expect_at("BACK", "G0");
  }
  sim.vbat_mv = 3499;
  idle(2);
  expect("a survey is not a calibration: at 3499 mV it runs, and its marker says 3499", j_walk_in() && j_survey(0) && gp_mark.have && gp_mark.m.batt_mv == 3499);
  sim.vbat_mv = was;
  j_rules("the battery gate");
}

//------------------------------------------------------------------------------
static void j_erase(void)
{
  j_open("81. The console's erase while a job runs", SAVED_ERASED);
  attach(DEV_OPEN);
  expect("a survey, and its marker", j_survey(0) && gp_mark.have);
  expect("and another begun", j_again() && j_begin(0, 300));
  long r = sim.gd_readings, calls = sim.flash_calls;
  sim.keys = LV_KEY_RIGHT;
  int done = console_erase();
  expect("erase with the jog held: refused, nothing erased, and the job is still there", done == -1 && sim.flash_calls == calls && gp.phase == GP_SURVEY && gp_mark.have);
  sim.keys = 0;
  j_arg = G.d.trace_n + 20;
  expect("it goes on", j_until(j_points, 5000));
  r = sim.gd_readings;
  done = console_erase();
  expect("erase with the jog let go: the job ended first, the signal off, and the marker is forgotten",
         done == 1 && gp.phase == GP_IDLE && !sim.rf_on && sim.avg == 0 && sim.gd_readings == r && !gp_mark.have);
  expect("all of DipStick's part and of the guide's reads erased", flash_blank(LV_FLASH_BASE, STORE_SIZE) && flash_blank(LV_GUIDE_BASE, LV_GUIDE_END - LV_GUIDE_BASE));
  idle(3);
  expect("the guide is back on Screw it on PORT 1, which says that it stopped", j_by_hand());
  calls = sim.flash_calls;
  hold_right();
  j_expect_at("MEASURE now asks for a calibration, as there is none any more", "C");
  hold_right();
  expect("which cannot be made: nothing is saved again until the unit is switched off. STOPPED G-02, with nothing erased or written",
         j_until(j_over, 5000) && j_on("X_stopped") && says("STOPPED G-02") && says("Not saved. No guide calibration yet.") && sim.flash_calls == calls && lv_saves_off && !G.cal);
  expect("the guide's part still reads erased", flash_blank(LV_GUIDE_BASE, LV_GUIDE_END - LV_GUIDE_BASE));
  off_on();
  expect("switched off and on: no marker and no calibration", !gp_mark.have && !G.cal);
  j_rules("the console's erase");
}

//------------------------------------------------------------------------------
static void j_ways_out(void)
{
  j_open("82. Out of the guide, and back in", SAVED_ERASED);
  antenna(433e6, 10, 60);
  expect("a survey", j_survey(0) && !sim.rf_on);
  int x = 0, y = 0;
  long sweeps = sim.sweeps, r = sim.readings + sim.gd_readings;
  expect("the ? in the title", find_text("?", 0, &x, &y));
  tap(x, y);
  expect_view(V_HELP, -1);
  j_for(1500);
  expect("the guide's help page is still the guide: signal off, nothing sweeps", gp.owns && !sim.rf_on && sim.sweeps == sweeps && sim.readings + sim.gd_readings == r);
  hold_left();
  j_expect_at("BACK from it", "I5");
  expect("with the trace as it was", says("READY") && G.d.trace_n == 767);
  for (int n = 0; n < 8 && U.view == V_GUIDE; n++) hold_left();
  expect_view(V_MENU, M_GUIDE);
  expect("BACK all the way to the main menu: the signal was off as the guide was left, and averaging automatic", !gp.owns && sim.avg == 0 && !sim.gd_rf_leak && !sim.gd_avg_leak);
  j_for(1500);
  expect("there the unit sweeps in the background again", sim.sweeps > sweeps && sim.rf_on && sim.avg == 0);
  expect("and nothing half done was kept", !G.partial && !gd_busy());
  hold_right();
  j_for(500);
  expect("into the guide again: the signal goes off", j_on("G0") && gp.owns && !sim.rf_on);
  // Stopped, then out by the keys
  expect("a survey begun by a tap", j_walk_in() && j_begin(1, 200));
  tap(100, 100);
  expect("and stopped by one", j_by_hand());
  for (int n = 0; n < 8 && U.view == V_GUIDE; n++) tap_key(G.step == GD_G0 ? "MENU" : "BACK");
  expect_view(V_MENU, M_GUIDE);
  expect("out by the BACK and MENU keys: not the guide's radio any more, averaging automatic", !gp.owns && sim.avg == 0);
  // No way out of the guide forgets to say so. If one ever did, the port takes the radio back by itself
  hold_right();
  j_for(500);
  expect("in the guide once more: its radio, the signal off", j_on("G0") && gp.owns && !sim.rf_on);
  sweeps = sim.sweeps;
  U.view = V_MENU; U.dirty = true;                    // (made here: another screen, and nobody told the guide)
  j_for(1500);
  expect("on another screen without the guide having been told: the port has taken the radio back, and the unit sweeps in the background",
         !gp.owns && sim.sweeps > sweeps && sim.avg == 0);

  // What the other screens show after the guide: not the result of a sweep made before the guide had the
  // radio. Nothing sweeps while it has, and what is on PORT 1 may be changed there (D8).
  off_on();
  tap_text("Calibrate");
  expect_view(V_CAL_SETUP, 0);
  hold_right();
  attach(DEV_OPEN); hold_right();
  attach(DEV_SHORT); hold_right();
  attach(DEV_LOAD); hold_right();
  expect("a calibration of HF, made by the jog", U.view == V_CAL_DONE && says("Calibrated") && !U.cal_save_bad);
  antenna(14.2e6, 20, 60);
  hold_right(); expect_view(V_CHECK, -1);
  tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(3);
  expect("Antenna Check on 20m with an antenna for 14.2 MHz on PORT 1: BEST SWR 1.2", says("20m") && says("BEST SWR 1.2") && !says("Sweeping..."));
  tap_key("MENU");
  tap_text("Antenna Guide");
  j_expect_at("from there into the guide", "G0");
  j_for(1000);
  attach(DEV_OPEN);                                   // the antenna comes off while the guide is open
  expect("the guide has the radio: nothing sweeps", gp.owns && !sim.rf_on);
  tap_key("MENU");
  expect_view(V_MENU, M_GUIDE);
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("out of the guide and straight to Antenna Check: its first frame says Sweeping... and does not show the antenna that was there before the guide",
         kept_says("Sweeping...") && !kept_says("BEST SWR 1"));
  sim.latch_have = 0;
  idle(3);
  expect("then it shows what is on PORT 1 now: nothing, and no SWR of 1.2", !says("Sweeping...") && !says("BEST SWR 1.2"));
  j_rules("out of the guide");
}

//------------------------------------------------------------------------------
// The calibration, made through its screens
//------------------------------------------------------------------------------
// MEASURE on the calibration step shown, with `dev` on PORT 1, left alone until it is over. 1: it ended
static int j_part(int dev)
{
  attach(dev);
  hold_right();
  return j_until(j_over, 120000);
}
// On from the last of them: to the antenna, or to the guide's first screen if that is where it was begun
static int j_stored(void) { return j_on("I3") || j_on("I1") || j_on("G0"); }
// All four, from step 1, with the right parts. 1: it is stored
static int j_calibration(void)
{
  return j_on("C") && G.cal_part == 0 && j_part(DEV_OPEN) && j_on("C") && G.cal_part == 1 && j_part(DEV_SHORT) && j_on("C") && G.cal_part == 2 &&
         j_part(DEV_LOAD) && j_on("C_empty") && j_part(DEV_NOTHING) && j_stored() && G.cal;
}
static void j_calibrate(void)
{
  char b[400];
  section("84. A new unit: the calibration, then an antenna for 915 MHz", SAVED_ERASED);
  g_fixtures();
  expect("there is no calibration", !G.cal && !gp_cal.bank);
  hold_right();
  expect("What is this antenna, and the questions", j_pick("What is this antenna") && j_pick("I have the three parts") && j_pick("PIN, loose nut") && j_pick("Stick in a plastic cover"));
  j_expect_at("the shape leads to the calibration", "C");
  expect("it asks for the OPEN", says("Attach the OPEN") && says("STEP 1 OF 4"));
  j_shot("J_C_open");
  attach(DEV_OPEN);
  uint64_t t = sim.us;
  hold_right();
  expect("MEASURE: hands off", j_on("C") && gd_busy() && says("HANDS OFF"));
  j_until(j_counting, 2000);
  j_shot("J_C_hands_off");
  j_arg = sim.gd_readings + 700;
  j_until(j_reading, 60000);
  j_for(400);
  expect("then how far it is, and how to stop", says("MEASURING ") && find_key("STOP", &(int){0}, &(int){0}) && sim.rf_on);
  j_shot("J_C_measuring");
  expect("the OPEN is done", j_until(j_over, 120000) && j_on("C") && G.cal_part == 1 && !sim.rf_on && !gd_busy());
  snprintf(b, sizeof b, "nominal: %.1f s from MEASURE to the next step", (sim.us - t) / 1e6);
  printf("       %s\n", b);
  expect("SHORT comes next, with OPEN marked done", says("Attach the SHORT") && says("done"));
  j_shot("J_C_short");
  expect("the SHORT, the LOAD", j_part(DEV_SHORT) && G.cal_part == 2 && says("Attach the LOAD") && j_part(DEV_LOAD));
  j_expect_at("then PORT 1 left empty", "C_empty");
  expect("nothing is in use yet", !G.cal && !gp_cal.bank);
  j_shot("J_C_empty");
  expect("which is read, and the calibration stored: on to the antenna", j_part(DEV_NOTHING) && j_on("I3") && G.cal && gp_cal.bank == LV_GUIDE_BANK_A && j_seq() == 1);
  j_shot("J_I3_calibrated");
  off_on();
  expect("switched off and on, it is still there", G.cal && gp_cal.bank == LV_GUIDE_BANK_A);

  antenna(915e6, 12, 70);
  expect("the questions again, and no calibration this time", j_walk());
  expect("the survey", j_survey(0));
  snprintf(b, sizeof b, "corrected with the calibration just made, every point of the trace is what is on PORT 1 (furthest off: %d of 10,000)", j_trace_off());
  expect(b, j_trace_off() <= J_OFF);
  hold_right(); hold_right();
  expect("915 MHz", j_pick("About a hand long") && j_on("I7") && says("915 MHz") && G.d.family == GD_FAM_915);

  // Another one, from the guide's first screen
  while (U.view == V_GUIDE && G.step != GD_G0 && sim.powered) hold_left();
  expect("Calibrate, on the first screen", j_pick("Calibrate") && j_on("C"));
  expect("a second calibration: in the other bank, and the first is left as it was", j_calibration() && gp_cal.bank == LV_GUIDE_BANK_B && j_seq() == 2 && gp_cal_at(LV_GUIDE_BANK_A) != NULL);
  while (U.view == V_GUIDE && G.step != GD_G0 && sim.powered) hold_left();
  expect("a third: in the first again", j_pick("Calibrate") && j_calibration() && gp_cal.bank == LV_GUIDE_BANK_A && j_seq() == 3);
  off_on();
  expect("switched off and on: the third is in use", G.cal && j_seq() == 3);
  j_rules("the calibration");
}

//------------------------------------------------------------------------------
static int j_to_cal(void)
{
  if (!sim.powered) off_on();
  if (U.view == V_MENU) hold_right();
  for (int n = 0; n < 12 && sim.powered && U.view == V_GUIDE && G.step != GD_G0; n++) hold_left();
  return j_pick("Calibrate") && j_on("C") && G.cal_part == 0;
}
static void j_cal_faults(void)
{
  char b[400];
  j_section("85. Wrong parts, and calibrations that are stopped, fail or lose power", SAVED_ERASED);
  // The wrong part
  expect("Calibrate", j_walk() && j_to_cal());
  expect("the OPEN", j_part(DEV_OPEN) && G.cal_part == 1);
  expect("OPEN still on for the SHORT: it says so, and stays on this step", j_part(DEV_OPEN) && j_on("C") && G.cal_part == 1 && G.cal_warn == 1 && says("That reads like an OPEN"));
  j_shot("J_C_short_is_open");
  expect("measured again with the SHORT: done", j_part(DEV_SHORT) && G.cal_part == 2 && !G.cal_warn);
  expect("SHORT still on for the LOAD: it says so", j_part(DEV_SHORT) && G.cal_part == 2 && G.cal_warn == 2 && says("That reads like a SHORT"));
  expect("OPEN on for the LOAD: it says so", j_part(DEV_OPEN) && G.cal_part == 2 && G.cal_warn == 1);
  tap_key("IGNORE");
  j_expect_at("IGNORE: on to the next all the same", "C_empty");
  expect("the empty port does not read as one then: Check the three parts", j_part(DEV_NOTHING) && j_on("I8i") && says("Check the three parts"));
  j_shot("J_I8i_check_parts");
  expect("nothing was saved, and the calibration from before is in use", G.cal && j_seq() == 1 && gp_cal.bank == LV_GUIDE_BANK_A && !gp_cal_at(LV_GUIDE_BANK_B));
  hold_left();
  j_expect_at("BACK", "C_empty");
  // OPEN and SHORT the wrong way round; and something on PORT 1 that should be empty
  expect("Calibrate again", j_to_cal() && j_part(DEV_SHORT) && j_part(DEV_OPEN) && j_on("C") && G.cal_part == 2 && j_part(DEV_LOAD) && j_on("C_empty"));
  expect("OPEN and SHORT swapped: the empty port gives it away", j_part(DEV_NOTHING) && j_on("I8i") && j_seq() == 1);
  expect("Calibrate again", j_pick("Calibrate again") && j_on("C") && G.cal_part == 0 && j_part(DEV_OPEN) && j_part(DEV_SHORT) && j_part(DEV_LOAD) && j_on("C_empty"));
  expect("the LOAD left on PORT 1: Check the three parts", j_part(DEV_LOAD) && j_on("I8i") && j_seq() == 1);
  hold_left();
  expect("BACK, and with PORT 1 empty the same three parts are good: stored", j_on("C_empty") && j_part(DEV_NOTHING) && j_on("I3") && j_seq() == 2 && gp_cal.bank == LV_GUIDE_BANK_B);
  // Kept all the same
  expect("once more with the LOAD left on", j_to_cal() && j_part(DEV_OPEN) && j_part(DEV_SHORT) && j_part(DEV_LOAD) && j_part(DEV_LOAD) && j_on("I8i"));
  expect("Keep it all the same: it is stored, on to the antenna", j_pick("Keep it all the same") && j_on("I8i") && says("again to confirm") && j_pick("Keep it all the same") && j_stored() && j_seq() == 3 && gp_cal_at(gp_cal.bank));

  // Stopped in each part
  j_give_cal();
  off_on();
  static const int devs[4] = {DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_NOTHING};
  int stopped = 0, kept = 0;
  for (int part = 0; part < 4; part++) {
    int ok = j_to_cal();
    for (int k = 0; k < part; k++) ok = ok && j_part(devs[k]);
    attach(devs[part]);
    long r = sim.gd_readings;
    if (part == 3) { sim.jog_at_reading = r + 10; sim.jog_at_ms = 150; hold_right(); }   // (1.2 s in one pass: the click comes as a reading does)
    else {
      hold_right();
      j_arg = r + 40;
      ok = ok && j_until(j_reading, 10000);
      if (part & 1) touch_at(50, 160, 200, 150); else jog_at(50, LV_KEY_RIGHT, 150);
    }
    j_for(700);
    sim.jog_at_reading = 0;
    ok = ok && !gd_busy() && !sim.rf_on && sim.gd_readings > r && sim.gd_readings < r + 120 && says("Stopped.") && (part < 3 ? j_on("C") && G.cal_part == part : j_on("C_empty") && sim.gd_readings < r + 13);
    stopped += ok;
    if (part == 1) j_shot("J_C_stopped");
    kept += G.cal && j_seq() == 1 && gp_cal.bank == LV_GUIDE_BANK_A;
    ok = j_part(devs[part]);
    if (part < 3 && !(ok && (part < 2 ? G.cal_part == part + 1 : j_on("C_empty")))) stopped--;
    if (part == 3) expect("stopped at the empty port and measured again: stored", j_stored() && j_seq() == 2);
    if (part == 3) break;
    off_on();
    kept += G.cal && j_seq() == 1;
  }
  expect("stopped in each of the four, by a click or a tap: it stays on that step, which says Stopped, and is measured again from there", stopped == 4);
  expect("and the calibration from before was in use each time, also after switching off", kept == 7);

  // Every call to flash of a whole calibration: the chip refuses it, and the power goes in it
  int calls = 0, n_fail = 0, good_fail = 0, n_cut = 0, good_cut = 0;
  j_give_cal();
  off_on();
  long c0 = sim.flash_calls;
  expect("a whole calibration", j_to_cal() && j_calibration() && j_seq() == 2);
  calls = (int)(sim.flash_calls - c0);
  snprintf(b, sizeof b, "it makes %d calls to flash", calls);
  expect(b, calls > 30 && calls < 80);
  for (int how = 0; how < 2; how++)
    for (int n = 1; n <= calls; n++) {
      j_give_cal();
      off_on();
      if (!j_to_cal()) continue;
      long at = sim.flash_calls + n;
      if (how) sim.flash_cut = n; else sim.flash_fail_nth = n;
      int whole = 0, ended = 0;
      for (int k = 0; k < 4 && !ended; k++) {
        attach(devs[k]);
        hold_right();
        if (sim.powered) j_until(j_over, 120000);
        ended = !sim.powered || j_on("X_stopped");
        whole = !ended && j_stored();
        if (sim.powered) run();
      }
      int had = sim.flash_calls >= at;
      sim.flash_cut = sim.flash_fail_nth = 0;
      if (how) {
        n_cut += had && !sim.powered;
        off_on();
        good_cut += G.cal && j_seq() == 1 && gp_cal_at(LV_GUIDE_BANK_A);
      } else {
        n_fail += had && ended && !whole;
        int use = G.cal && j_seq() == 1;
        off_on();
        good_fail += use && G.cal && j_seq() == 1;
      }
    }
  snprintf(b, sizeof b, "the chip refuses each of them in turn: %d times STOPPED, and %d times the calibration from before is still in use, also after switching off", n_fail, good_fail);
  expect(b, n_fail == calls && good_fail == calls);
  snprintf(b, sizeof b, "the power goes in each of them in turn: %d times off, and at the next start %d times the calibration from before is in use", n_cut, good_cut);
  expect(b, n_cut == calls && good_cut == calls);
  // What is read as a calibration
  j_give_cal();
  sim_flash_writable(1);
  ((uint8_t *)(uintptr_t)gp_std(LV_GUIDE_BANK_A, 1))[3000] ^= 4;
  sim_flash_writable(0);
  off_on();
  expect("one bit of the SHORT changed in flash: at the next start there is no calibration, and it is asked for", !G.cal && (hold_right(), j_pick("What is this antenna")) && j_on("I0"));
  j_rules("calibrations that fail");
}

//------------------------------------------------------------------------------
// The verdict on things that are known
static int j_ask(void)
{
  if (!j_again() || !j_survey(0)) return 0;
  hold_right();
  if (j_on("I5_closeup")) hold_right();
  if (j_on("I6")) j_pick("About a hand long");
  return 1;
}
static void j_verdicts(void)
{
  static const struct { double mhz, q, ohms; int family; const char *text; } list[] = {
    {146, 12, 60, 1, "146 MHz"}, {433.9, 12, 55, 6, "433 MHz"}, {868, 14, 60, GD_FAM_868, "868 MHz"}, {915, 12, 70, GD_FAM_915, "915 MHz"},
    {1090, 14, 45, 13, "1090 MHz"}, {1575.4, 20, 55, 15, "1575 MHz"}, {2440, 10, 62, 17, "2.4 GHz"}, {5500, 9, 60, 19, "5 GHz"},
  };
  char b[300];
  j_open("86. What the guide says of antennas, and of things that are none", SAVED_ERASED);
  for (int i = 0; i < (int)(sizeof list / sizeof list[0]); i++) {
    antenna(list[i].mhz * 1e6, list[i].q, list[i].ohms);
    int ok = j_ask() && j_on("I7");
    snprintf(b, sizeof b, "an antenna for %.1f MHz: %s (%s, family %s, dip at %.1f MHz)", list[i].mhz, list[i].text, j_at(),
             G.d.family < GD_FAMILIES ? gd_families[G.d.family].band : "none", G.d.n_dips ? G.d.dip[G.d.dip_sel].khz / 1e3 : 0.0);
    expect(b, ok && G.d.family == list[i].family && fabs(G.d.dip[G.d.dip_sel].khz / 1e3 - list[i].mhz) < list[i].mhz * 0.005 && G.d.conf != GD_CONF_NONE);
  }
  static const struct { int dev; const char *step, *what, *shot; } none[] = {
    {DEV_SHORT, "I8d", "the SHORT", "J_I8d_short"}, {DEV_LOAD, "I8f", "the LOAD", "J_I8f_absorbs"}, {DEV_NOTHING, "I8b", "nothing at all", "J_I8b_no_contact"},
  };
  for (int i = 0; i < 3; i++) {
    attach(none[i].dev);
    int ok = j_ask();
    snprintf(b, sizeof b, "%s on PORT 1: %s (got %s)", none[i].what, none[i].step, j_at());
    expect(b, ok && j_on(none[i].step) && !gd_busy());
    j_shot(none[i].shot);
    hold_left();
    expect("BACK is the graph", j_on("I5") && says("READY"));
    if (i == 0) j_shot("J_I5_no_dip");
  }

  // With an adapter on, whether the antenna's pin touches is asked by taking the antenna off
  for (int touches = 0; touches < 2; touches++) {
    off_on();
    hold_right();
    attach(DEV_NOTHING);
    int ok = j_pick("What is this antenna") && j_pick("HOLE, loose nut");
    if (ok) j_pick("I have the adapter");
    ok = ok && j_pick("Stick in a plastic cover") && j_on("I3") && G.adapter == GD_ADAPTER_ON && j_survey(0);
    hold_right();
    snprintf(b, sizeof b, "nothing but reflection, with an adapter on: it asks for the antenna to be taken off (%s)", j_at());
    expect(b, ok && j_on("I8a"));
    if (!touches) j_shot("J_I8a_unscrew");
    if (touches) { sim.dev_r = 400; attach(DEV_RESISTOR); }
    int picked = j_pick("Unscrew only the antenna");
    j_until(j_over, 30000);
    snprintf(b, sizeof b, "%s: %s (got %s)", touches ? "with it off the reading is another" : "with it off the reading is the same: it never touched", touches ? "I8c" : "I8b", j_at());
    expect(b, picked && j_on(touches ? "I8c" : "I8b") && !sim.rf_on && !gd_busy());
  }
  // The calibration that no longer fits
  expect("again", j_again());
  attach(DEV_OPEN);
  sim.spike_every = 1;                                // (every raw reading 2.5 times too large)
  int ok = j_survey(0);
  sim.spike_every = 0;
  hold_right();
  snprintf(b, sizeof b, "more comes back than went out: Calibrate again, and no word of the antenna (got %s)", j_at());
  expect(b, ok && j_on("I8h") && says("CALIBRATE AGAIN"));
  expect("which it leads to", j_pick("Calibrate again") && j_on("C"));
  j_rules("the verdicts");
}

//------------------------------------------------------------------------------
static void j_whole_run(void)
{
  char b[400];
  printf("89. Over the whole run\n");
  if (sim.gd_bad_s[0]) printf("       first: %s\n", sim.gd_bad_s);
  expect("with the jog itself down for 5 ms or more, no reading of the guide's was ever begun and its job never took a step", sim.gd_jog_work == 0);
  if (sim.flash_jog) printf("       first: %s\n", sim.flash_jog_s);
  expect("nor was an erase or a write begun, and no flash rule was broken", sim.flash_jog == 0 && sim.flash_bad == 0);
  snprintf(b, sizeof b, "the guide made %ld erases and writes, every one in its own part of flash", sim.gd_flash_calls);
  expect(b, sim.gd_flash_calls > 100 && sim.gd_flash_out == 0);
  expect("the signal was never on while the guide had the radio and no phase that measures was running", sim.gd_rf_leak == 0);
  expect("averaging was never the guide's outside such a phase, or on another screen", sim.gd_avg_leak == 0);
  expect("the breadcrumb was never left set when the main loop had its turn", sim.gd_crumb_left == 0);
  expect("the port never went back to the main loop with the jog down while a computer was seen that had set nothing up, "
         "and never held the link for set up before the main loop did", sim.gd_usb_back == 0);
  snprintf(b, sizeof b, "the main loop's 10 s for a computer that sets nothing up ran out %ld times in this script (on the unit it hands over to the bootloader then): "
           "never with the jog down", sim.main_handovers);
  expect(b, sim.main_handovers > 0 && sim.gd_usb_boot == 0);
  expect("every reading of the guide's was made in a turn that had set the ADC up first, and at a frequency the board tunes to", sim.gd_adc == 0 && sim.gd_range == 0);
  if (sim.acted_held_s[0]) printf("       first: %s\n", sim.acted_held_s);
  expect("the unit never acted while the jog, as it last read it, was held, nor before it had read released for 19 ms", sim.acted_held == 0 && sim.acted_early == 0);
  expect("LET GO never came up for a press read as held for less than 0.618 s", sim.cue_early == 0);
  expect("every press and tap that waited for the unit to read its inputs was read", sim.unseen == 0);
  expect("nothing was drawn off the panel, and no screen said that the jog is pushed, rolled or held to keep going", sim.lcd_bad == 0 && sim.jog_words == 0);
  snprintf(b, sizeof b, "in the guide the jog and the panel never went unread for more than 50 ms with only measuring in between (longest: %.1f ms), "
           "nor for more than 0.4 s with a picture going out (longest: %.3f s). Nominal: the model's times",
           sim.unread[0][V_GUIDE] / 1e3, sim.unread[1][V_GUIDE] / 1e6);
  expect(b, sim.unread[0][V_GUIDE] > 0 && sim.unread[0][V_GUIDE] <= 50 * MS && sim.unread[1][V_GUIDE] > 0 && sim.unread[1][V_GUIDE] <= 400 * MS);
}

#endif // DT_GUIDE_TEST

//------------------------------------------------------------------------------
// Made-up presses, taps and faults against a survey that is running (--fuzz).
// Each sequence begins a survey from "Screw it on PORT 1", by a hold or a tap,
// and then makes up what happens to it: jog levels of made-up length, taps,
// the jog going down just as a reading comes back, readings that fail or are
// far off or slow, a computer turning up on USB, the marker's write failing or
// the power going in it. Whatever comes of it, the rules of section 3 hold,
// the job ends, and the unit is left listening with the signal off.
//------------------------------------------------------------------------------
#define JZ_SEED_JOG  0x51A7E5EDu
#define JZ_SEED_TAPS 0x0DDBA11Au

// Back to "Screw it on PORT 1" from where a survey ends, by the jog. 1: there
static int j_return(void)
{
  if (!sim.powered || U.view != V_GUIDE || gd_busy()) return 0;
  if (G.step == GD_I5 || G.step == GD_X_STOPPED || G.step == GD_X_USB || (G.step > GD_I5 && G.step <= GD_I8J)) hold_left();
  if (sim.powered && U.view == V_GUIDE && G.step == GD_I5 && !gd_busy()) hold_left();   // (a verdict leads back to the graph)
  if (sim.powered && U.view == V_GUIDE && G.step == GD_I2) j_pick("Stick in a plastic cover");
  return sim.powered && j_on("I3") && !gd_busy();
}
static int j_rules_n(void)
{
  return sim.gd_jog_work + sim.gd_rf_leak + sim.gd_avg_leak + sim.gd_crumb_left + sim.gd_usb_back + sim.gd_usb_boot + sim.gd_flash_out + sim.gd_adc + sim.gd_range;
}

// How many of the n sequences had a survey running
static long j_fuzz(long n, uint32_t seed, int taps)
{
  // (On the stack: switching the unit off and on puts every static variable back to its start value)
  struct { long begun, whole, by_hand, by_usb, refused, code[GD_STOP_CODES], cuts, elsewhere, walked, pushed; } jz;
  static const int devs[] = {DEV_NOTHING, DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_ANTENNA};
  static const int mv[] = {0, 3300, 3499, 3500, 3950, 4200};
  static const int spans[] = {600, 3600, 5000, 16000, 16000, 16000};
  char b[700];
  long bad = 0, halts = 0, dead = 0, stuck = 0, cue_left = 0, unended = 0, wrong = 0, unbegun = 0;
  section(taps ? "91. Made-up presses, taps and faults while the survey runs" : "90. Made-up presses of the jog and faults while the survey runs", SAVED_KEPT);
  j_give_cal();
  sim.fz_rng = sim.salt ? seed ^ (uint32_t)sim.salt * 2654435761u : seed;
  memset(&jz, 0, sizeof jz);
  int held0 = sim.acted_held, early0 = sim.acted_early, cue_early0 = sim.cue_early, lcd0 = sim.lcd_bad, flash0 = sim.flash_bad, boot0 = sim.bootloader, jog0 = sim.flash_jog;
  int rules0 = j_rules_n(), fresh = 1;
  long fl0 = sim.gd_flash_calls;
  for (long seq = 0; seq < n; seq++) {
    const char *why = NULL;
    // The faults of the last sequence are over. A computer that was seen stays seen until the unit is switched off
    if (sim.usb_host || sim.usb_host_at || !sim.powered || seq % 40 == 0) fresh = 1;
    sim.usb_busy_from = sim.usb_busy_until = 0;
    sim.gd_fail_every = sim.meas_fail = sim.spike_every = sim.slow_us = sim.flash_fail = sim.flash_cut = 0;
    sim.jog_at_reading = 0;
    if (!fresh && !(j_on("I3") && !gd_busy()) && !j_return()) fresh = 1;
    if (fresh) {
      sim.usb_host = sim.usb_conf = 0; sim.usb_host_at = sim.usb_conf_at = 0;
      off_on();
      int dev = devs[fz_rand() % 5];
      if (dev == DEV_ANTENNA) antenna(100e6 + fz_rand() % 5000 * 1e6, 5 + fz_rand() % 30, 30 + fz_rand() % 90); else attach(dev);
      sim.vbat_mv = mv[fz_rand() % 6];
      jz.walked++;
      if (!j_walk()) {
        if (bad++ < 5) printf("  FAIL sequence %ld: the jog did not lead from switch-on to Screw it on PORT 1 (it is on %s)\n", seq, j_at());
        power_off();
        continue;
      }
      fresh = 0;
    }
    int held = sim.acted_held, early = sim.acted_early, cue_early = sim.cue_early, lcd = sim.lcd_bad, flash = sim.flash_bad, boot = sim.bootloader, jog = sim.flash_jog;
    int rules = j_rules_n();
    sim.acted_held_s[0] = 0; sim.gd_bad_s[0] = 0;
    sim.fz_n = 0; sim.fz_t0 = sim.us;

    // What goes wrong in this one
    uint32_t f = fz_rand() % 100, u = fz_rand() % 100, w = fz_rand() % 100;
    int faulty = f < 17, cutting = 0, refuse = 0;
    if (f < 8) { sim.gd_point_no = 0; sim.gd_last_khz = 0; sim.gd_fail_every = 2 + (int)(fz_rand() % 60); }
    else if (f < 12) { sim.fail_after = sim.readings + (long)(fz_rand() % 800); sim.meas_fail = 1 + (int)(fz_rand() % 14); }
    else if (f < 15) sim.spike_every = 5 + (int)(fz_rand() % 200);
    else if (f < 17) sim.slow_us = 100000;
    uint64_t t0;
    if (u < 3) { sim.usb_host = 1; refuse = 1; }                    // a computer seen before MEASURE, nothing set up
    else if (u < 6) sim.usb_host = sim.usb_conf = 1;                // ... the link set up: allowed
    if (w < 3) sim.flash_fail = 1;
    else if (w < 6) { sim.flash_cut = 1 + (int)(fz_rand() % 3); cutting = 1; }

    // MEASURE: a hold, a tap, or a tap with the finger left on the key
    int mode = (int)(fz_rand() % 3), x = 0, y = 0;
    long r = sim.gd_readings;
    if (!taps || !find_key("MEASURE", &x, &y)) mode = 0;
    if (mode == 0) hold_right();
    else if (mode == 1) tap_key("MEASURE");
    else {
      int ms = 200 + (int)(fz_rand() % 4800);
      guide_read();
      fz_event(sim.us + 100 * MS, EV_TOUCH, x, y); fz_event(sim.us + (100 + ms) * MS, EV_LIFT, 0, 0);
      run_until(sim.us + 400 * MS);
      // (With a computer just seen the banner line comes up about now, and the tap is taken when that picture is out)
      for (uint64_t end = sim.us + 600 * MS; refuse && sim.powered && sim.us < end && !j_on("X_usb"); sim_levels(0)) poll();
    }
    int begun = sim.powered && U.view == V_GUIDE && G.step == GD_I5 && gd_busy();
    int refused = sim.powered && j_on("X_usb") && sim.gd_readings == r;

    // Then a computer that turns up, the jog, the panel, and the jog as a reading comes back
    t0 = sim.us;
    if (u >= 6 && u < 10) sim.usb_host_at = t0 + (uint64_t)(fz_rand() % 16000) * MS;   // seen while it runs
    else if (u >= 10 && u < 15) {                                   // sets the link up while it runs, or never gets it done
      uint64_t from = t0 + (uint64_t)(fz_rand() % 14000) * MS, len = (uint64_t)(100 + fz_rand() % 2500) * MS;
      if (fz_rand() % 5 == 0) len = 5000 * MS; else sim.usb_conf_at = from + len;
      sim.usb_busy_from = from; sim.usb_busy_until = from + len; sim.usb_host_at = from;
    }
    int span = spans[fz_rand() % 6], presses = fz_rand() % 5 < 2 ? 0 : 1 + (int)(fz_rand() % 3);
    uint64_t t = t0 + (uint64_t)(fz_rand() % (unsigned)span) * MS + fz_rand() % 1000;
    for (int p = 0; p < presses; p++) {
      fz_event(t, EV_KEYS, fz_mask(), 0);
      t += (uint64_t)fz_ms() * MS + fz_rand() % 1000;
      fz_event(t, EV_KEYS, 0, 0);
      t += fz_rand() % 5 < 2 ? (uint64_t)(1 + fz_rand() % 30) * MS : (uint64_t)(50 + fz_rand() % 2500) * MS;
    }
    if (taps)
      for (int k = (int)(fz_rand() % 3); k > 0; k--) {
        uint64_t at = t0 + (uint64_t)(fz_rand() % (unsigned)span) * MS;
        int ms = 40 + (int)(fz_rand() % 500);
        fz_event(at, EV_TOUCH, (int)(fz_rand() % LV_W), (int)(fz_rand() % LV_H)); fz_event(at + ms * MS, EV_LIFT, 0, 0);
      }
    uint32_t jr = fz_rand() % 10;
    uint64_t pushed = sim.jog_at_us;
    if (jr < 3) { sim.jog_at_reading = r + (jr == 0 ? 768 : 1 + (long)(fz_rand() % 768)); sim.jog_at_ms = fz_ms(); }
    run();
    if (sim.powered && sim.usb_busy_until > sim.us) run_until(sim.usb_busy_until + 20 * MS);   // (while a computer sets the link up the port answers nothing)
    if (sim.powered) j_until(j_over, 100000);
    if (sim.powered) run();                           // (a press made as a reading came back may still be down)
    jz.pushed += sim.jog_at_us != pushed;

    if (!sim.powered) {
      if (cutting && sim.halt_why == HALT_POWER_CUT) { jz.cuts++; jz.begun += begun; }
      else { halts++; why = "the unit stopped"; }
    } else {
      j_for(100);
      if (gp.phase != GP_IDLE) { unended++; why = "the job had not ended 100 s after the last press"; }
      else if (gp.owns && sim.rf_on) why = "the job is over and the signal is on";
      else if (sim.avg) why = "the job is over and averaging is not automatic";
      else if (refuse) {
        if (begun || sim.gd_readings != r) why = "a computer was seen that had set nothing up, and MEASURE measured";
        else if (refused) jz.refused++;
        else why = "a computer was seen that had set nothing up, and MEASURE did not lead to the screen that says so";
      }
      else if (!begun) { unbegun++; why = "MEASURE on Screw it on PORT 1 did not begin a survey"; }
      else {
        jz.begun++;
        if (j_on("I5") && G.d.phase == GD_PH_READY) {
          jz.whole++;
          if (G.d.trace_n != GP_GRID_POINTS || (!faulty && j_trace_off() > J_OFF) || (w >= 6 && !(gp_mark.have && gp_mark.m.points == GP_GRID_POINTS))) {
            wrong++; why = "the survey ran to READY, and its trace is not the model's signal, or its marker was not written";
          }
        }
        else if (j_on("I3") && G.stopped) jz.by_hand++;
        else if (j_on("X_usb")) jz.by_usb++;
        else if (j_on("X_stopped") && G.d.stop_code < GD_STOP_CODES) jz.code[G.d.stop_code]++;
        else jz.elsewhere++;
      }
      if (!why && key_wait_up) { stuck++; why = "the jog is let go, and the port still waits for that"; }
      if (!why && (sim.cue_up || cue_showing())) { cue_left++; why = "LET GO is still on the picture"; }
      if (!why && seq % 4 == 0) {                     // now and then: does the jog still do something
        int acts = sim.acted_n;
        hold_left();
        if (sim.powered && sim.acted_n == acts) click_right();
        if (sim.powered && sim.acted_n == acts) hold_right();
        if (sim.powered && sim.acted_n == acts) { dead++; why = "with the jog let go, no hold and no click did anything"; }
      }
    }
    if (sim.acted_held != held || sim.acted_early != early) why = sim.acted_held_s;
    if (sim.cue_early != cue_early) why = "LET GO came up for a press read as held for less than 0.618 s";
    if (sim.lcd_bad != lcd || sim.flash_bad != flash || sim.bootloader != boot) why = "something was drawn off the panel, a flash rule was broken, or the unit restarted";
    if (sim.flash_jog != jog) why = "an erase or a write was begun with the jog itself down for 5 ms or more";
    if (j_rules_n() != rules) why = sim.gd_bad_s;
    if (why) {
      if (bad++ < 5) {
        printf("  FAIL %s\n", why);
        printf("       faults %u %u %u, MEASURE by %s, the jog at reading %ld for %d ms; it ended on %s\n", (unsigned)f, (unsigned)u, (unsigned)w,
               mode == 0 ? "a hold" : mode == 1 ? "a tap" : "a tap left on the key", sim.jog_at_reading ? sim.jog_at_reading - r : 0, sim.jog_at_ms, j_at());
        fz_print(seq, V_GUIDE);
      }
      power_off();
    }
  }
  printf("       %ld sequences from seed 0x%08X, %ld times from switch-on. A survey was running in %ld: %ld ran to READY, %ld were stopped by a press or a tap, "
         "%ld by a computer on USB, %ld by their time limit, %ld by readings that failed, %ld by the marker's write failing, in %ld the power went in that write, "
         "and %ld ended elsewhere, by a press after the end. %ld times MEASURE was refused for a computer on USB. %ld times the jog went down as a reading came back\n",
         n, (unsigned)seed, jz.walked, jz.begun, jz.whole, jz.by_hand, jz.by_usb, jz.code[GD_STOP_DEADLINE], jz.code[GD_STOP_NO_READING], jz.code[GD_STOP_FLASH], jz.cuts,
         jz.elsewhere, jz.refused, jz.pushed);
  snprintf(b, sizeof b, "%ld made-up sequences%s: every one kept every rule", n, taps ? ", taps among them" : " of jog levels");
  expect(b, !bad);
  snprintf(b, sizeof b, "every job ended (%ld did not), every whole survey was the model's signal with its marker written (%ld were not), and MEASURE always began one unless USB forbade it (%ld times not)",
           unended, wrong, unbegun);
  expect(b, !unended && !wrong && !unbegun);
  if (sim.gd_bad_s[0]) printf("       first: %s\n", sim.gd_bad_s);
  expect("never, with the jog itself down for 5 ms or more, was a reading begun or a step of the job taken; never was the signal on, or averaging the guide's, outside a phase that measures; "
         "never was the breadcrumb left set, or the main loop gone back to against the USB rule; never did the guide write outside its part of flash", j_rules_n() == rules0);
  if (sim.flash_jog != jog0) printf("       first: %s\n", sim.flash_jog_s);
  expect("never was an erase or a write begun with the jog itself down for 5 ms or more", sim.flash_jog == jog0);
  expect("never did the unit act while the jog, as it last read it, was held, or before it had read released for 19 ms", sim.acted_held == held0 && sim.acted_early == early0);
  expect("never did LET GO come up for a press read as held for less than 0.618 s", sim.cue_early == cue_early0);
  snprintf(b, sizeof b, "after every sequence the jog was listened to again (%ld times not), LET GO was off the picture (%ld times not), "
           "and the port was not still waiting for the jog to be let go (%ld times)", dead, cue_left, stuck);
  expect(b, !dead && !cue_left && !stuck);
  expect("the unit never stopped but for the power cuts made here, never restarted, drew nothing off the panel and broke no flash rule",
         !halts && sim.lcd_bad == lcd0 && sim.flash_bad == flash0 && sim.bootloader == boot0);
  // So that a run in which nothing happened does not pass for one in which nothing went wrong
  snprintf(b, sizeof b, "and the sequences did what they are for: a survey was running in eight of ten, and every way a survey can end was reached (the guide made %ld erases and writes)",
           sim.gd_flash_calls - fl0);
  expect(b, n < 500 || (jz.begun * 10 >= n * 8 && jz.whole > n / 20 && jz.by_hand > n / 5 && jz.by_usb > 0 && jz.refused > 0 && jz.code[GD_STOP_DEADLINE] > 0 &&
                        jz.code[GD_STOP_NO_READING] > 0 && jz.code[GD_STOP_FLASH] > 0 && jz.cuts > 0 && jz.pushed > n / 20 && sim.gd_flash_calls - fl0 > n / 10));
  return jz.begun;
}

//------------------------------------------------------------------------------
// The same against a calibration that is being made. Whatever comes of it, at the next start there
// is a whole calibration: the one from before, or the new one if it was stored.
static void j_fuzz_cal(long n)
{
  static const int devs[4] = {DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_NOTHING};
  char b[300];
  long bad = 0, stored = 0, cuts = 0, jobs = 0;
  section("93. Made-up presses, taps and faults while a calibration is made", SAVED_KEPT);
  sim.fz_rng = sim.salt ? 0xCA11B8A7u ^ (uint32_t)sim.salt * 2654435761u : 0xCA11B8A7u;
  sim.vbat_mv = 3950;
  int rules0 = j_rules_n(), jog0 = sim.flash_jog, flash0 = sim.flash_bad, held0 = sim.acted_held;
  j_give_cal();
  for (long seq = 0; seq < n; seq++) {
    const char *why = NULL;
    off_on();
    const gp_head_t *h = (const gp_head_t *)(uintptr_t)gp_cal.bank;
    if (!G.cal || !h) { printf("  FAIL sequence %ld: no calibration at switch-on\n", seq); bad++; j_give_cal(); continue; }
    uint32_t was = h->seq;
    hold_right();
    int i = j_row("Calibrate");
    for (int k = 0; k < GD_ROWS_MAX && G.sel != i; k++) click_right();
    hold_right();
    if (!j_on("C")) { printf("  FAIL sequence %ld: not on the calibration (%s)\n", seq, j_at()); bad++; continue; }
    int cut = 0;
    for (int tries = 0; tries < 8 && sim.powered && U.view == V_GUIDE && (j_on("C") || j_on("C_empty")); tries++) {
      int part = j_on("C_empty") ? 3 : G.cal_part;
      uint32_t f = fz_rand() % 100;
      attach(devs[f < 6 ? fz_rand() % 4 : part]);
      if (f >= 6 && f < 14) { sim.flash_cut = 1 + (int)(fz_rand() % 16); cut = 1; }
      else if (f < 20) sim.flash_fail = 1;
      else if (f < 26) { sim.gd_point_no = 0; sim.gd_last_khz = 0; sim.gd_fail_every = 2 + (int)(fz_rand() % 60); }
      hold_right();
      jobs += sim.powered && gd_busy();
      if (f >= 40 && f < 75)
        for (int k = 1 + (int)(fz_rand() % 3); k > 0; k--) {
          uint64_t at = sim.us + (uint64_t)(fz_rand() % 26000) * MS;
          if (fz_rand() % 2) { fz_event(at, EV_KEYS, fz_mask(), 0); fz_event(at + (uint64_t)fz_ms() * MS, EV_KEYS, 0, 0); }
          else { fz_event(at, EV_TOUCH, (int)(fz_rand() % LV_W), (int)(fz_rand() % LV_H)); fz_event(at + 150 * MS, EV_LIFT, 0, 0); }
          run();
          if (!sim.powered) break;
        }
      if (sim.powered) j_until(j_over, 120000);
      if (sim.powered) run();
      sim.gd_fail_every = sim.flash_fail = sim.flash_cut = 0;
      if (sim.powered && gp_running()) { why = "a job did not end"; break; }
      if (sim.powered && gp.owns && sim.rf_on) { why = "the job is over and the signal is on"; break; }
      if (!sim.powered && sim.halt_why != HALT_POWER_CUT) { why = "the unit stopped"; break; }
      if (sim.powered && G.cal_warn && fz_rand() % 2) tap_key("IGNORE");
    }
    cuts += !sim.powered && cut;
    power_off();
    off_on();
    uint32_t is = j_seq();
    if (!why && (!G.cal || (is != was && is != was + 1))) why = "at the next start the calibration is neither the one from before nor the new one";
    if (!why && j_rules_n() != rules0) why = sim.gd_bad_s;
    if (!why && sim.flash_jog != jog0) why = sim.flash_jog_s;
    if (!why && sim.flash_bad != flash0) why = "a rule of flash was broken";
    if (!why && sim.acted_held != held0) why = sim.acted_held_s;
    stored += is == was + 1;
    if (why) {
      if (bad++ < 5) printf("  FAIL sequence %ld: %s\n", seq, why);
      rules0 = j_rules_n(); jog0 = sim.flash_jog; flash0 = sim.flash_bad; held0 = sim.acted_held;
    }
  }
  printf("       %ld sequences, %ld parts begun, %ld calibrations stored, %ld power cuts\n", n, jobs, stored, cuts);
  snprintf(b, sizeof b, "%ld calibrations with made-up presses, wrong parts, failed readings, a chip that refuses and power cuts: every one kept every rule, and there was always a whole calibration at the next start", n);
  expect(b, !bad && (n < 50 || (stored > n / 10 && cuts > n / 20)));
}

//------------------------------------------------------------------------------
static int t_job(int argc, char **argv)
{
  if (sim.fuzz) {
    int mv = sim.vbat_mv;
    long begun = j_fuzz(sim.fuzz, JZ_SEED_JOG, 0);
    begun += j_fuzz(sim.fuzz, JZ_SEED_TAPS, 1);
    sim.vbat_mv = mv;
    j_fuzz_cal(sim.fuzz / 20);
    printf("94. Both runs against surveys\n");
    printf("       a survey was running in %ld of the %ld sequences\n", begun, 2 * (long)sim.fuzz);
    expect("in nine of ten, and in 20,000 or more of a run of 11,000 and 11,000", begun * 10 >= 2 * (long)sim.fuzz * 9 && (sim.fuzz < 11000 || begun >= 20000));
    printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
    return sim.fails != 0;
  }
#ifndef DT_GUIDE_TEST
  (void)argc; (void)argv;
  printf("FAILED: built without the guide's test entry (-DDT_GUIDE_TEST): only --fuzz runs\n");
  return 2;
#else
  j_first();
  j_taps();
  j_cancels();
  j_boundaries();
  j_never_let_go();
  j_usb();
  j_no_reading();
  j_deadlines();
  j_power_cuts();
  j_stops();
  j_battery();
  j_erase();
  j_ways_out();
  j_calibrate();
  j_cal_faults();
  j_verdicts();
  j_whole_run();
  if (sim.salt || sim.disturb) printf("       (--salt or --disturb: no picture was saved or compared)\n");
  else sim.fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
  return sim.fails != 0;
#endif
}
