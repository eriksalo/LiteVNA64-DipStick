/*
 * The Antenna Guide in the LiteVNA 64 simulator. Part of lv_sim.c (included
 * there, before main, in a build with DT_GUIDE), so it uses that file's
 * person at the unit: click, hold, tap, says, expect, shot.
 *
 * The guide is a skeleton: every screen with its wording, and no measuring
 * code. So this script does four things.
 *   - It walks the guide as the firmware has it, by the jog alone and by
 *     touch alone, and holds it to this: no screen with a measured figure can
 *     be reached, and what would measure says "Not in this build yet".
 *   - It walks both flows with a made-up measurement put in through the one
 *     test entry (gd_test_enter in dt_guide.c, not in the firmware): every row
 *     leads where the plan says and BACK leads back.
 *   - It draws every screen and every variant of one, checks each text of it
 *     (a glyph for every character, on the screen, above the keys, not over
 *     other text, the legend there, no banned word, the drawing memory at most
 *     90% used) and saves it under the plan's screen id.
 *   - It writes out_lv/guide_sheets.txt, the list lv_sheets.py makes the
 *     contact sheets from, and compares the headlines with
 *     LITEVNA64/doc/guide-headlines.md, both ways.
 *
 * Every figure on these screens is made up here. Nothing was measured.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#include <ctype.h>
_Static_assert(sizeof view_name / sizeof view_name[0] == V_GUIDE + 1, "view_name[] has every view");

// All but the made-up presses at the end needs the test entry (-DDT_GUIDE_TEST). A build without
// it has the guide exactly as the firmware has it, and runs the made-up presses only.
#ifdef DT_GUIDE_TEST

//------------------------------------------------------------------------------
// Made-up measurements
//------------------------------------------------------------------------------
#define G_POINTS 767
#define G_FULL   960                      // a count that gives each curve the most points it is ever drawn with (240)
#define G_TARGET 915000
static uint32_t g_khz[G_POINTS], g_khz_near[G_POINTS], g_khz_low[G_POINTS], g_khz_full[G_FULL];
static int16_t g_tr_one[G_POINTS], g_tr_two[G_POINTS], g_tr_four[G_POINTS], g_tr_flat[G_POINTS], g_tr_full[2][G_FULL];
static int16_t g_tr_near[G_POINTS], g_tr_before[G_POINTS], g_tr_a[G_POINTS], g_tr_b[G_POINTS];   // (the last two: of the screen being made)
static gd_data_t g_one, g_two, g_four, g_none, g_tune, g_next, g_done, gx;
static int g_fixed;                       // 0 again after every switch-on: the simulator puts all variables back but its own
static void (*g_post)(void);
static uint32_t g_post_target;            // the next screen made has this target, not 915 MHz

// A tuned circuit of `ohms` at `f0` with sharpness `q`, seen at f: how much comes back
static double g_back_of(double f, double f0, double q, double ohms)
{
  double complex z = ohms + 1.0i * (ohms * q * (f / f0 - f0 / f));
  return cabs((z - 50) / (z + 50));
}
// ... how far the reflection is down, in 0.01 dB, and the SWR in hundredths
static int g_down(double f, double f0, double q, double ohms)
{
  double g = g_back_of(f, f0, q, ohms), db = g > 0.001 ? -20 * log10(g) : 60;
  return (int)(db * 100);
}
static uint16_t g_swr(double f, double f0, double ohms)
{
  double g = g_back_of(f, f0, 12, ohms), swr = (1 + g) / (1 - g);
  return (uint16_t)(swr > 99 ? 9900 : swr * 100 + 0.5);
}
// A curve of n points with up to four dips (f[i] 0: none)
static void g_curve(int16_t *out, const uint32_t *khz, int n, const double f[4], const double ohms[4])
{
  for (int i = 0; i < n; i++) {
    int deep = 0;
    for (int k = 0; k < 4; k++) if (f[k]) { int d = g_down(khz[i], f[k], k ? 9 : 12, ohms[k]); if (d > deep) deep = d; }
    int v = 40 + (i * 37 % 11) * 3 + deep;                        // a little loss everywhere, and a ripple
    out[i] = (int16_t)(v > 4000 ? 4000 : v);
  }
}
static void g_curve1(int16_t *out, const uint32_t *khz, int n, double f0, double ohms)
{
  g_curve(out, khz, n, (double[4]){f0, 0, 0, 0}, (double[4]){ohms, 0, 0, 0});
}
// A tuning reading: the dip at `dip_khz` with `ohms` there, and before the last change at `was_khz` (0: no
// earlier reading; dip_khz 0: no dip). `khz` is the stretch that was measured. The curves and the SWR at the
// target come from the one made-up antenna, so the graph and the words say the same.
static gd_data_t g_reading(const uint32_t *khz, uint32_t target, uint32_t dip_khz, double ohms, uint32_t was_khz)
{
  gd_data_t d = g_tune;
  if (dip_khz) g_curve1(g_tr_a, khz, G_POINTS, dip_khz, ohms); else memcpy(g_tr_a, g_tr_flat, sizeof g_tr_a);
  if (was_khz) g_curve1(g_tr_b, khz, G_POINTS, was_khz, ohms);
  d.trace = g_tr_a; d.prev = was_khz ? g_tr_b : NULL; d.trace_khz = khz;
  d.ax_lo_khz = khz[0]; d.ax_hi_khz = khz[G_POINTS - 1];
  d.dip_khz = dip_khz; d.was_khz = was_khz;
  d.n_dips = dip_khz != 0; d.dip[0] = (gd_dip_t){dip_khz, 0, 0, dip_khz ? g_swr(dip_khz, dip_khz, ohms) : 0, 0};
  d.swr100 = d.dip[0].swr100;
  if (!was_khz) { d.n_cuts = 0; d.total_mm10 = 0; }
  d.swr_t100 = dip_khz ? g_swr(target, dip_khz, ohms) : 2500;
  return d;
}
static void g_fixtures(void)
{
  if (g_fixed) return;
  g_fixed = 1;
  for (int i = 0; i < G_POINTS; i++) {
    g_khz[i] = (uint32_t)(100000.0 * pow(60.0, i / (double)(G_POINTS - 1)));                 // 100 MHz to 6 GHz
    g_khz_near[i] = (uint32_t)(G_TARGET * (0.6 + 0.8 * i / (G_POINTS - 1)));                 // the target, 40% to each side
    g_khz_low[i] = (uint32_t)(100000 + (146000 * 1.4 - 100000) * i / (G_POINTS - 1));       // the same for 146 MHz, cut off at 100 MHz
  }
  for (int i = 0; i < G_FULL; i++) g_khz_full[i] = (uint32_t)(G_TARGET * (0.6 + 0.8 * i / (G_FULL - 1)));
  g_curve1(g_tr_one, g_khz, G_POINTS, 915000, 70);
  g_curve(g_tr_two, g_khz, G_POINTS, (double[4]){2440000, 5500000, 0, 0}, (double[4]){62, 80, 0, 0});
  g_curve(g_tr_four, g_khz, G_POINTS, (double[4]){433000, 1299000, 2165000, 5500000}, (double[4]){65, 95, 120, 80});
  g_curve1(g_tr_flat, g_khz, G_POINTS, 0, 0);
  g_curve1(g_tr_near, g_khz_near, G_POINTS, 880000, 66);
  g_curve1(g_tr_before, g_khz_near, G_POINTS, 849000, 66);
  g_curve1(g_tr_full[0], g_khz_full, G_FULL, 880000, 66);
  g_curve1(g_tr_full[1], g_khz_full, G_FULL, 849000, 66);

  // What is this antenna: one dip at 915 MHz
  g_one = (gd_data_t){.result = GD_I7, .result2 = GD_I8B, .trace = g_tr_one, .trace_khz = g_khz, .trace_n = G_POINTS, .trace_total = G_POINTS,
    .ax_lo_khz = 100000, .ax_hi_khz = 6000000, .dip = {{915000, 898000, 934000, 140, 0}}, .n_dips = 1,
    .head_fmt = GD_HEAD_ONE, .conf = GD_CONF_VERY, .family = GD_FAM_915, .also = 255, .head_khz = {915000, 0}};
  // ... two, at 2.4 and 5.5 GHz
  g_two = g_one;
  g_two.trace = g_tr_two;
  g_two.dip[0] = (gd_dip_t){2440000, 2380000, 2510000, 124, 0};
  g_two.dip[1] = (gd_dip_t){5500000, 5350000, 5650000, 160, 0};
  g_two.n_dips = 2;
  g_two.head_fmt = GD_HEAD_AND; g_two.head_khz[0] = 2440000; g_two.head_khz[1] = 5500000;
  g_two.conf = GD_CONF_LIKELY; g_two.family = 17; g_two.also = 19; g_two.swr100 = 124;
  // ... four: a 433 MHz whip with its echoes at 3 and 5 times that, and a dip of its own at 5.5 GHz
  g_four = g_one;
  g_four.trace = g_tr_four;
  g_four.dip[0] = (gd_dip_t){433000, 425000, 441000, 130, 0};
  g_four.dip[1] = (gd_dip_t){1299000, 1290000, 1308000, 190, 1};
  g_four.dip[2] = (gd_dip_t){2165000, 0, 0, 240, 1};
  g_four.dip[3] = (gd_dip_t){5500000, 5350000, 5650000, 160, 0};
  g_four.n_dips = 4;
  g_four.head_khz[0] = 433000; g_four.family = 6;
  // ... none
  g_none = g_one;
  g_none.trace = g_tr_flat; g_none.n_dips = 0; g_none.result = GD_I8A; g_none.result2 = GD_I8B; g_none.conf = GD_CONF_NONE;
  // Tune an antenna, target 915 MHz, after two cuts: the dip at 880 MHz (the plan's example: CUT 1.5 mm),
  // before the last cut at 849 MHz, at the start at 815 MHz
  g_tune = (gd_data_t){.result = GD_T6_CUT, .result2 = GD_T8_QUIET, .trace = g_tr_near, .prev = g_tr_before, .trace_khz = g_khz_near,
    .trace_n = G_POINTS, .trace_total = G_POINTS, .ax_lo_khz = g_khz_near[0], .ax_hi_khz = g_khz_near[G_POINTS - 1],
    .dip = {{880000, 0, 0, 132, 0}}, .n_dips = 1, .family = GD_FAM_915, .also = 255,
    .dip_khz = 880000, .was_khz = 849000, .start_khz = 815000, .swr100 = 132, .swr_t100 = g_swr(G_TARGET, 880000, 66),
    .start_swr100 = g_swr(G_TARGET, 815000, 66), .best_swr100 = 128,
    .cut_mm10 = 15, .pct10 = 40, .total_mm10 = 65, .n_cuts = 2};
  // ... the same when the next reading will find it on the target, and the run once it is there
  g_next = g_tune; g_next.result = GD_T6_ON_TARGET;
  g_done = g_tune;
  g_done.trace = g_tr_one; g_done.trace_khz = g_khz; g_done.prev = NULL; g_done.ax_lo_khz = 100000; g_done.ax_hi_khz = 6000000;
  g_done.dip_khz = 914000; g_done.dip[0].khz = 914000; g_done.was_khz = 899000; g_done.swr100 = 128; g_done.swr_t100 = 130;
  g_done.n_cuts = 4; g_done.total_mm10 = 95; g_done.result = GD_T6_ON_TARGET;
}

static void g_off_on(void) { off_on(); g_fixtures(); }
static void g_section(const char *title) { section(title, SAVED_ERASED); g_fixtures(); }

//------------------------------------------------------------------------------
// Reading a guide screen
//------------------------------------------------------------------------------
static const char *g_at(void) { return !U.active ? "off" : U.view == V_GUIDE ? gd_steps[G.step].name : view_name[U.view]; }
static void g_expect_at(const char *what, const char *name)
{
  char b[200];
  snprintf(b, sizeof b, "%s: %s (got %s)", what, name, g_at());
  expect(b, !strcmp(g_at(), name));
}
static int g_lower_has(const char *text, const char *word)
{
  size_t n = strlen(word);
  for (const char *p = text; *p; p++) {
    size_t i = 0;
    while (i < n && p[i] && tolower((unsigned char)p[i]) == word[i]) i++;
    if (i == n) return 1;
  }
  return 0;
}
// Words the guide never uses (the task's list), and no figure of power or voltage
static const char *const g_banned[] = {"return loss", "baseline", "survey", "gamma", "harmonic", "takes in", "dbm", "milliwatt", " mw", "volt"};
static const char *g_banned_in(const char *text)
{
  for (unsigned i = 0; text && i < sizeof g_banned / sizeof g_banned[0]; i++) if (g_lower_has(text, g_banned[i])) return g_banned[i];
  return NULL;
}

// Every text of the guide screen just built, and the drawing memory it took. 0: all is well
static int g_texts_bad(const char *name, int quiet)
{
  static const char *const what[3] = {"primitives", "point values", "bytes of text"};
  const gd_step_t *st = &gd_steps[G.step];
  int bad = 0, used[3], limit[3], legend = 0, heads = 0;
  char why[240] = "";
#define G_BAD(...) do { if (!bad++) snprintf(why, sizeof why, __VA_ARGS__); } while (0)
  for (int i = 0; i < sim.n_txt; i++) {
    const dt_font_t *f = sim_txt_font[i];
    const char *s = sim.txt[i].s;
    int x = sim.txt[i].x, y = sim.txt[i].y, w = sim.txt[i].w, h = sim.txt[i].h;
    if (strlen(s) >= SIM_TEXT_LEN - 1) G_BAD("\"%s\" is longer than the simulator keeps", s);
    for (const char *p = s; *p; p++) {
      uint8_t c = (uint8_t)*p;
      if (c < f->first || c > f->last || (c != ' ' && !f->g[c - f->first].adv)) G_BAD("no glyph for '%c' (0x%02x) of \"%s\"", c, c, s);
    }
    if (x < 0 || x + w > DT_W || y < 0 || y + h > DT_H) G_BAD("\"%s\" leaves the screen (x %d to %d, y %d)", s, x, x + w, y);
    // Below the top of the keys there are the keys' own labels and nothing else: soft_keys() paints
    // the row after the guide has drawn, so a text of the guide there would not even be seen
    int key = 0;
    for (int k = 0; k < 5 && y >= DT_KEYS_Y; k++) key |= M.keys[k] && !strcmp(M.keys[k], s);
    if (y + h > DT_KEYS_Y && !key) G_BAD("\"%s\" is in the row of keys (y %d to %d)", s, y, y + h);
    for (int j = 0; j < i; j++) {
      int x2 = sim.txt[j].x, y2 = sim.txt[j].y, w2 = sim.txt[j].w, h2 = sim.txt[j].h;
      // (a line box is taller than its letters: two lines may share the two rows between them)
      if (x < x2 + w2 && x2 < x + w && y + 2 < y2 + h2 && y2 + 2 < y + h) G_BAD("\"%s\" is drawn over \"%s\" (y %d and %d)", s, sim.txt[j].s, y, y2);
    }
    if (!strcmp(s, (st->flags & GD_F_LIVE) ? GD_LEGEND_LIVE : G.v.busy ? GD_LEGEND_BUSY : GD_LEGEND) && y == GD_LEGEND_Y) legend++;
    if (f == &dt_font_title && st->head && y < DT_KEYS_Y) { heads++; if (w > GD_TEXT_W) G_BAD("the headline \"%s\" is %d wide", s, w); }
  }
  if (M.screen == DT_SCR_GUIDE || M.guide) {
    if (legend != 1 && G.step != GD_X_HALT) G_BAD("the legend line is there %d times", legend);
    if (st->head && heads != 1) G_BAD("a headline in the title font is there %d times", heads);
  }
  if (g_banned_in(sim_screen_text())) G_BAD("it says \"%s\"", g_banned_in(sim_screen_text()));
  if (gd_test_cut) { G_BAD("%d text(s) were cut because the buffer they are made in was full", gd_test_cut); gd_test_cut = 0; }
  if (dt_gfx_overflow()) G_BAD("more than the drawing memory holds");
  dt_gfx_usage(used, limit);
  for (int k = 0; k < 3; k++) {
    if (used[k] * 10 > limit[k] * 9) G_BAD("%d %s of %d: over 90%%", used[k], what[k], limit[k]);
    if (used[k] > gk.worst[k]) { gk.worst[k] = used[k]; snprintf(gk.worst_at[k], sizeof gk.worst_at[k], "%s", name); }
  }
  if (!quiet) printf("       %-28s %3d primitives, %4d point values, %4d bytes of text\n", name, used[0], used[1], used[2]);
  if (bad) { printf("  FAIL %s: %d fault(s), first: %s\n", name, bad, why); sim.fails++; }
  return bad;
#undef G_BAD
}

//------------------------------------------------------------------------------
// One screen in one state, put there through the test entry
//------------------------------------------------------------------------------
static void g_reset(void)
{
  memset(&G, 0, sizeof G);
  dt_itu = DT_ITU_R2;
  DT_CFG_FLAGS &= (uint8_t)~DT_FLAG_Z75;
  G.target_khz = 915000;
}
// `conds`: the conditions (dt_guide.h) to hold, each made to hold the way the guide itself would
static void g_enter(int step, const gd_data_t *d, const char *conds)
{
  gd_test_t t = {0};
  g_reset();
  G.flow = gd_steps[step].name[0] == 'T' ? GD_FLOW_TUNE : GD_FLOW_IDENTIFY;
  G.kind = GD_KIND_CUT;
  for (const char *c = conds; *c; c++) switch (*c) {
    case 'a': G.adapter = GD_ADAPTER_ON; break;
    case 'e': G.adapter = GD_ADAPTER_LEFT_OFF; break;
    case 'b': G.cable = 1; break;
    case 'c': t.cal = 1; break;
    case 'g': G.flow = GD_FLOW_IDENTIFY; break;
    case 'G': G.flow = GD_FLOW_TUNE; break;
    case 'j': dt_itu = DT_ITU_R1; break;
    case 'u': dt_itu = DT_ITU_R3; break;
    case 'm': G.shape = GD_SHAPE_MAGNET; break;
    case 'v': G.from_verdict = 1; break;
    case 'z': DT_CFG_FLAGS |= DT_FLAG_Z75; break;
    case 'S': G.kind = GD_KIND_SLIDE; break;
    case 'h': case 'k': case 'y': t.cond |= GD_COND(*c); break;
    case 'r': t.run_khz = G_TARGET; t.run_kind = GD_KIND_CUT; t.run_cuts = 2; break;
    case 'U': t.usb = 1; break;
    case 'B': t.batt = 1; break;
    case '1': case '2': case '3': t.banner = (uint8_t)(*c - '0'); break;
    case 'W': t.cal_warn = 1; break;
  }
  if (strchr(conds, 'k')) t.crumb = 4;
  gd_test_enter((uint8_t)step, d, &t);
  if (strchr(conds, 'i')) G.seen_need = 1;
  if (strchr(conds, 'l')) G.touch = 1;
  if (strchr(conds, 't')) G.touch = 2;
  if (strchr(conds, 'o')) G.cal_run = 1;
  if (strchr(conds, 's')) G.stopped = 1;
  if (g_post) { g_post(); g_post = NULL; }
  if (g_post_target) { G.target_khz = g_post_target; g_post_target = 0; }
  U.dirty = true;
}
static void scene(const char *sheet, const char *name, const char *how, int step, const gd_data_t *d, const char *conds)
{
  g_enter(step, d, conds);
  idle(2);
  gk.scenes++;
  if (U.view != V_GUIDE || G.step != step) { printf("  FAIL %s: the screen is %s\n", name, g_at()); sim.fails++; }
  g_texts_bad(name, 0);
  shot(name);
  if (gk.list) fprintf(gk.list, "%s\t%s\t%s\n", sheet, name, how);
}

//------------------------------------------------------------------------------
// A person in the guide: by the jog alone (how 0) or by touch alone (how 1)
//------------------------------------------------------------------------------
static const char *const g_how[2] = {"by jog", "by touch"};
static int g_row(const char *label)
{
  for (int i = 0; i < G.v.n_rows; i++) if (!strncmp(G.v.row[i]->label, label, strlen(label))) return i;
  return -1;
}
// A spot on row i of the screen as drawn
static int g_row_at(int i, int *x, int *y)
{
  for (int py = DT_STATUS_H; py < DT_KEYS_Y; py += 2) if (gd_hit(DT_W / 2, py) == i) { *x = DT_W / 2; *y = py + 3; return 1; }
  return 0;
}
static void g_ok(int how, const char *key)
{
  if (how) tap_key(key);
  else { hold_right(); gk.holds++; }
}
static void g_back(int how)
{
  int guide = U.view == V_GUIDE;
  if (!how) hold_left();
  else if (guide && (gd_steps[G.step].flags & GD_F_LIVE)) tap_key("DONE");   // (the live view has no BACK key: its one key ends it)
  else tap_key(guide && G.step == GD_G0 ? "MENU" : "BACK");
}
// Choose the row that begins with `label`; a row that records something is chosen twice
static void g_pick(int how, const char *label)
{
  int i = g_row(label), x, y, arm;
  if (i < 0) { printf("  FAIL %s has no row \"%s\"\n", g_at(), label); sim.fails++; return; }
  arm = G.v.row[i]->flags & GD_R_ARM;
  if (how) {
    if (!g_row_at(i, &x, &y)) { printf("  FAIL %s: row \"%s\" is not on the screen\n", g_at(), label); sim.fails++; return; }
    if (G.sel != i) {
      const char *was = g_at();
      tap(x, y);
      if (G.sel != i || strcmp(was, g_at())) { printf("  FAIL %s: the first tap on \"%s\" did not just highlight it\n", was, label); sim.fails++; return; }
    }
    tap(x, y);
    if (arm) { if (G.armed != i + 1 || !says("again to confirm")) { printf("  FAIL \"%s\" was not armed by the first choice\n", label); sim.fails++; } tap(x, y); }
  } else {
    for (int n = 0; n < GD_ROWS_MAX && G.sel != i; n++) click_right();
    if (G.sel != i) { printf("  FAIL %s: clicks do not reach \"%s\"\n", g_at(), label); sim.fails++; return; }
    hold_right(); gk.holds++;
    if (arm) { if (G.armed != i + 1 || !says("again to confirm")) { printf("  FAIL \"%s\" was not armed by the first choice\n", label); sim.fails++; } hold_right(); gk.holds++; }
  }
}
// A tap on key `key` of the number pad (11 is the one that takes a figure back)
static void g_pad_tap(int key)
{
  for (int py = DT_STATUS_H; py < DT_KEYS_Y; py += 4) for (int px = 8; px < DT_W; px += 8)
    if (gd_hit(px, py) == GD_HIT_PAD + key) { tap(px + 4, py + 4); return; }
  printf("  FAIL the pad has no key %d\n", key); sim.fails++;
}
// "=KEY" is the main key, anything else a row
static void g_do(int how, const char *pick)
{
  if (pick[0] == '=') g_ok(how, pick + 1); else g_pick(how, pick);
}

//------------------------------------------------------------------------------
// The script
//------------------------------------------------------------------------------
static void g_menu(void)
{
  g_section("51. The main menu with the guide in it");
  expect_view(V_MENU, M_GUIDE);
  expect("the first row is Antenna Guide, and it is highlighted at switch-on", item(M_GUIDE, "Antenna Guide", "identify, tune") && U.sel == M_GUIDE);
  expect("the note under the list says New here: open Antenna Guide", says("New here: open Antenna Guide"));
  expect("Calibrate says none yet, not START HERE, and the status bar has no NO CAL", item(M_CAL, "Calibrate", "none yet") && !says("START HERE") && !says("NO CAL"));
  expect("the ten rows and the note are above the keys, and nothing is drawn over anything", M.n_items == M_COUNT && !g_texts_bad("menu_guide", 0));
  int notes = 0;
  for (int i = 0; i < M_COUNT; i++) {
    char first[20];
    snprintf(first, sizeof first, "%s", dt_menu_notes[i]);
    if (U.sel == i && M.note == dt_menu_notes[i] && says(first) && !g_texts_bad("menu note", 1)) notes++;
    else printf("       row %d: the note \"%s\" is not on the screen\n", i, first);
    click_right();
  }
  expect("every row's note shows while the row is highlighted, and the tenth click is back on Antenna Guide", notes == M_COUNT && U.sel == M_GUIDE);
  for (int i = 0; i < M_SETTINGS; i++) click_right();
  hold_right();
  expect_view(V_SETTINGS, -1);
  hold_left();
  expect_view(V_MENU, M_SETTINGS);
  for (int i = M_SETTINGS; i > M_CAL; i--) click_left();
  hold_right();
  expect("Calibrate still opens the calibration, and BACK comes back to it", U.view != V_MENU && U.view != V_GUIDE);
  tap_text("HF all bands");
  expect("the unit's own calibration still has three steps, no fourth, and not the guide's note or legend",
         U.view == V_CAL_STEP && says("STEP 1 OF 3") && !says("OF 4") && !says("Your own calibrations") && !says(GD_LEGEND));
  for (int i = 0; i < 4 && U.view != V_MENU; i++) hold_left();
  expect_view(V_MENU, M_CAL);
  tap_text("Antenna Guide");
  g_expect_at("a tap on Antenna Guide opens the guide, as a tap on any row of the main menu opens that row", "G0");
  expect("the guide's first screen has its five rows, the legend, and no calibration cell in the status bar",
         G.v.n_rows == 5 && says(GD_LEGEND) && M.cal == -1 && !says("NO CAL") && !g_texts_bad("G0", 1));
  tap_text("?");
  expect("a tap on the ? of the status bar opens the guide's help page", U.view == V_HELP && says("WHAT SWR MEANS"));
  tap_key("BACK");
  g_expect_at("and BACK returns to the guide", "G0");
  tap_key("MENU");
  expect_view(V_MENU, M_GUIDE);
  click_right();
  hold_right();
  expect("Antenna Check on a unit with no band chosen yet opens the band groups", U.view == V_GROUPS && dt_band < 0);
  hold_left();
  expect_view(V_MENU, M_CHECK);                       // (back on the row it was opened from, not on the guide's)
  click_left();

  // A unit with a calibration of its own: the menu as it is without the guide, one row lower
  calibrate_by_taps("HF all bands");
  printf("       Calibrate now says \"%s\"\n", M.items[M_CAL].value ? M.items[M_CAL].value : "");
  expect("with a calibration of the unit's own, Calibrate says what is calibrated, and Antenna Guide is still the first row",
         item(M_GUIDE, "Antenna Guide", "identify, tune") && M.items[M_CAL].value && !strstr(M.items[M_CAL].value, "none yet") && !g_texts_bad("menu_calibrated", 0));
  g_off_on();
  expect_view(V_MENU, M_CHECK);
  expect("switched on again it opens on Antenna Check, as a calibrated unit does without the guide; Antenna Guide is the row above",
         M_CHECK == M_GUIDE + 1 && item(M_GUIDE, "Antenna Guide", "identify, tune"));
  click_left();
  hold_right();
  g_expect_at("a click up and a hold right open the guide", "G0");
  expect("whose Calibrate row is about the guide's own calibration, which this unit does not have", g_row("Calibrate") >= 0 && g_row("Calibrate again") < 0);
  hold_left();
  expect_view(V_MENU, M_GUIDE);
}

// The guide as the firmware has it: nothing measures, and nothing measured is shown
static void g_firmware(int how)
{
  static const char *const title[2] = {"52. The guide as the firmware has it, by the jog alone", "53. The same by touch alone"};
  g_section(title[how]);
  expect("no measurement is there and the test entry is off", !G.d.have && !G.test.on);
  if (how) tap_text("Antenna Guide"); else hold_right();
  g_expect_at("the main menu's first row opens the guide", "G0");
  g_pick(how, "What is this antenna");
  g_expect_at("a unit without a guide calibration is first told what is needed", "I0");
  expect("with the two safety sentences, word for word", says("Take the antenna off its radio or router first. Never connect PORT 1 to a radio, a router, a TV socket or anything with") &&
         says("The tester cannot tell if something is powered. It will not warn you."));
  g_pick(how, "I do not have the three parts");
  g_expect_at("without the parts", "I0_no_parts");
  g_back(how);
  g_expect_at("BACK", "I0");
  g_pick(how, "I have the three parts");
  g_expect_at("with them", "I1");
  g_pick(how, "HOLE, loose nut");
  g_expect_at("the plug that screws on but does not connect", "I1_hole_nut");
  expect("It will not connect, and its three rows", says("It will not connect") && g_row("I have the adapter") == 0 && g_row("Measure without it") == 1 && g_row("Stop here for now") == 2);
  g_pick(how, "I have the adapter");
  g_expect_at("with the adapter", "I2");
  g_pick(how, "On a cable: small puck");
  g_expect_at("an antenna that wants power on its cable", "I2_puck");
  expect("Cannot test this one", says("Cannot test this one"));
  g_back(how);
  g_pick(how, "Stick in a plastic cover");
  g_expect_at("the shape leads to the calibration, as none exists", "C");
  expect("it asks for the OPEN, under the guide's name, and says the unit's own calibrations are not touched",
         says("OPEN") && says("ANTENNA GUIDE") && says("Your own calibrations (Calibrate menu) are not touched."));
  g_ok(how, "MEASURE");
  g_expect_at("MEASURE does not measure", "X_not_yet");
  expect("it says Not in this build yet, and that nothing was measured or saved", says("Not in this build yet") && says("Nothing was measured and nothing was saved."));
  expect("no measurement is there, and no guide calibration", !G.d.have && !G.cal);
  g_back(how);
  g_expect_at("BACK from there", "C");
  g_back(how);
  g_expect_at("and again", "I2");
  g_back(how); g_back(how); g_back(how);
  g_expect_at("three more times BACK: the connector, what is needed, the guide's first screen", "G0");
  g_pick(how, "Tune an antenna");
  g_expect_at("Tune an antenna", "T0");
  g_pick(how, "Start");
  g_pick(how, "A wire or rod to cut");
  g_pick(how, "PIN, loose nut");
  g_expect_at("the kind, the connector, then the target", "T2");
  g_pick(how, "915 MHz");
  g_expect_at("a wire to cut is asked about a coil", "T3");
  g_pick(how, "No: plain wire or rod");
  g_expect_at("and then the calibration", "C");
  g_ok(how, "MEASURE");
  g_expect_at("which does not measure either", "X_not_yet");
  g_back(how); g_back(how); g_back(how);
  g_expect_at("BACK three times", "T2");
  g_pick(how, "Another frequency");
  g_expect_at("Another frequency", "T2_number_pad");
  if (how) { tap_text("4"); tap_text("4"); tap_text("6"); tap_key("OK"); }
  else {
    for (int i = 0; i < 3; i++) click_right();
    hold_right();                                     // 4
    hold_right();                                     // 4
    click_right(); click_right(); hold_right();       // 6
    for (int i = 5; i < GD_PAD_OK; i++) click_right();
    hold_right();                                     // OK
  }
  expect("446 typed on the pad is the target", G.target_khz == 446000);
  g_expect_at("and leads on", "T3");
  g_back(how); g_back(how); g_back(how); g_back(how); g_back(how);
  g_expect_at("BACK five times: the target, the connector, the kind, what is needed, the first screen", "G0");
  g_pick(how, "Unit check");
  g_expect_at("Unit check", "X_not_yet");
  g_back(how);
  g_pick(how, "How to use");
  expect_view(V_HELP, -1);
  expect("the guide's help page says what SWR means and how to get around", says("WHAT SWR MEANS") && says("GETTING AROUND"));
  hold_left();
  g_expect_at("BACK from the help page", "G0");
  g_back(how);
  expect_view(V_MENU, M_GUIDE);
}

// Every way out of every screen that the firmware can be on, pressed at random 200,000 times
// (the guide's own functions called as dt_ui.c calls them, nothing drawn to the panel)
static void g_reach(void)
{
  static const uint8_t never[] = {GD_X_USB, GD_X_BATT, GD_C_EMPTY, GD_I3, GD_T4};   // nothing makes USB or the battery refuse yet; the last three come after a calibration
  uint8_t seen[GD_STEPS] = {0};
  uint32_t r = 0x1234567;
  int figures = 0, wrong = 0;
  g_section("54. What the firmware can reach");
  for (long n = 0; n < 200000; n++) {
    if (U.view != V_GUIDE) { dt_go(V_MENU, M_GUIDE); gd_open(); }
    dt_build_model(); dt_screen_build(&M);
    seen[G.step] = 1;
    if ((gd_steps[G.step].flags & GD_F_DATA) || G.d.have || G.cal) figures++;
    r ^= r << 13; r ^= r >> 17; r ^= r << 5;
    G.fresh = 0; G.drawn = (systime_t)(chVTGetSystemTimeX() - MS2ST(GD_QUIET_MS));   // (as if each screen had been up for a while)
    switch (r % 8) {
      case 0: case 1: gd_choose(); break;
      case 2: gd_back(); break;
      case 3: case 4: gd_move(r & 256 ? 1 : -1); break;
      case 5: gd_key((int)(r >> 9) % 5); break;
      default: gd_touch((int)(r >> 9) % DT_W, (int)(r >> 18) % DT_H); break;
    }
  }
  for (int s = 0; s < GD_STEPS; s++) {
    int may = !(gd_steps[s].flags & GD_F_DATA);
    for (unsigned k = 0; k < sizeof never; k++) if (never[k] == s) may = 0;
    if (seen[s] != may) { wrong++; printf("       %s was %s\n", gd_steps[s].name, seen[s] ? "reached" : "not reached"); }
  }
  expect("it was never on a screen that shows a measured figure, and never held a measurement or a guide calibration", figures == 0);
  expect("it was on every other screen but five: the two refusals nothing triggers yet, and the three that follow a calibration", wrong == 0);
  // The second lock, behind gd_measure(): with nothing measured no step change ends on such a screen,
  // whatever asks for it
  int guarded = 0, with_figure = 0;
  for (int s = 0; s < GD_STEPS; s++) {
    if (!(gd_steps[s].flags & GD_F_DATA)) continue;
    with_figure++;
    gd_open();
    gd_set_step((uint8_t)s, GD_FWD);
    if (G.step == GD_X_NIY) guarded++;
    else printf("       a step change to %s was let through\n", gd_steps[s].name);
    gd_open();
    gd_goto((uint8_t)s, GD_BACK);
    if (G.step != GD_X_NIY) { guarded--; printf("       a step back to %s was let through\n", gd_steps[s].name); }
  }
  printf("       %d screens show a measured figure\n", with_figure);
  expect("and a step change straight to any of them, forward or back, ends on Not in this build yet", with_figure > 30 && guarded == with_figure);
  g_off_on();
}

// Where every row, every main key and BACK of every step leads, and what a row records: written
// here from the plan's tables (sections 4 and 5, D7), not read from the guide's own table. Section 55
// goes each way by the jog and section 56 by touch, and both fail if a step has a row, a key or a
// BACK that no line here goes.
//   ctx   the conditions g_enter() takes, then '/' and the made-up measurement: 1 one dip, 2 two
//         dips, 0 no dip, t a tuning reading (a cut is advised), u the same when the next reading
//         will find it on the target, - none
//   from  the step, or several divided by '|'
//   pick  a row (the beginning of its label), "=KEY" the main key, "<BACK", "#446" that typed on the
//         number pad and taken; several one after the other are divided by '>'
//   to    where that ends: a step, or a screen outside the guide (MENU, HELP)
//   back  where BACK leads from there (NULL: to `from`; "": not tried)
//   rec   what the pick records, "name=value", several divided by ','
typedef struct { const char *ctx, *from, *pick, *to, *back, *rec; } g_way_t;
#define G_T6_CUTS    "T6_cut|T6_each_leg"
#define G_T6_SLIDES  "T6_shorten|T6_lengthen|T6_all_the_way_in"
#define G_T6_RETRY   "T6_no_dip|T6_not_steady|T6_third_mode|T6_too_long_to_see|T6_wrong_way|T6_did_not_move|T6_far_off_target"
#define G_T6_REACHED "T6_on_target|T6_right_length|T6_too_short|T6_good_enough|T6_close_as_it_gets|T6_on_frequency"
#define G_T6_ALL     G_T6_CUTS "|" G_T6_SLIDES "|T6_calibrate_again|" G_T6_RETRY "|" G_T6_REACHED
#define G_T8_READ    "T8_quiet|T8_not_quiet|T8_cannot_tell|T8_no_steady_dip"
#define G_I8_AGAIN   "I8c|I8d|I8e|I8f|I8g|I8j|I8k"
#define G_ADAPTERS   "I1_hole_thread|I1_pin_thread|I1_other"
static const g_way_t g_ways[] = {
  // The guide's first screen
  {"c/1", "G0", "What is this antenna", "I1", NULL, NULL},
  {"/1", "G0", "What is this antenna", "I0", NULL, NULL},
  {"c/1", "G0", "Tune an antenna", "T0", NULL, NULL},
  {"c/1", "G0", "Calibrate again", "C", NULL, NULL},
  {"/1", "G0", "Calibrate", "C", NULL, NULL},
  {"c/1", "G0", "Unit check", "X_not_yet", NULL, NULL},
  {"c/1", "G0", "How to use", "HELP", NULL, NULL},
  {"c/1", "G0", "<BACK", "MENU", "", NULL},
  // What is this antenna
  {"/1", "I0", "I have the three parts", "I1", NULL, NULL},
  {"/1", "I0", "I do not have the three parts", "I0_no_parts", NULL, NULL},
  {"/1", "I0", "<BACK", "G0", "", NULL},
  {"/1", "I0>I do not have the three parts", "<BACK", "I0", "", NULL},
  {"ca/1", "I1", "PIN, loose nut", "I2", NULL, "adapter=0"},
  {"c/1", "I1", "HOLE, loose nut", "I1_hole_nut", NULL, NULL},
  {"c/1", "I1", "HOLE, outside thread", "I1_hole_thread", NULL, NULL},
  {"c/1", "I1", "PIN, outside thread", "I1_pin_thread", NULL, NULL},
  {"c/1", "I1", "Something else", "I1_other", NULL, NULL},
  {"c/1", "G0>What is this antenna", "<BACK", "G0", "", NULL},
  {"c/1", "I1_hole_nut", "I have the adapter", "I2", "I1", "adapter=1"},
  {"c/1", "I1_hole_nut", "Measure without it", "I2", "I1", "adapter=2"},
  {"c/1", "I1_hole_nut", "Stop here for now", "G0", "", NULL},
  {"c/1", G_ADAPTERS, "I have the adapter", "I2", "I1", "adapter=1"},
  {"c/1", G_ADAPTERS, "Stop here for now", "G0", "", NULL},
  {"c/1", "I1_hole_nut|" G_ADAPTERS, "<BACK", "I1", "", NULL},
  {"c/1", "I2", "Stick in a plastic cover", "I3", NULL, "shape=1"},
  {"c/1", "I2", "Short rubber stub", "I3", NULL, "shape=2"},
  {"c/1", "I2", "Bare metal whip", "I3", NULL, "shape=3"},
  {"c/1", "I2", "Coil or spring", "I3", NULL, "shape=4"},
  {"c/1", "I2", "Flat blade or paddle", "I3", NULL, "shape=5"},
  {"c/1", "I2", "Mushroom or dome", "I3", NULL, "shape=6"},
  {"c/1", "I2", "On a cable: small puck", "I2_puck", NULL, "shape=7"},
  {"c/1", "I2", "On a cable: whip on a magnet base", "I3", NULL, "shape=8"},
  {"c/1", "I2", "Something else", "I3", NULL, "shape=9"},
  {"/1", "I2", "Stick in a plastic cover", "C", NULL, NULL},
  {"c/1", "I2", "<BACK", "I1", "", NULL},
  {"c/1", "I2_puck", "=DONE", "G0", "", NULL},
  {"c/1", "I2_puck", "<BACK", "I2", "", NULL},
  // The calibration: BACK from the antenna's screen passes over it
  {"/1", "C", "=MEASURE", "C", "", NULL},
  {"/1", "C", "=MEASURE>=MEASURE>=MEASURE", "C_empty", "C", NULL},
  {"/1", "I2>Bare metal whip", "<BACK", "I2", "", NULL},
  {"/1", "C_empty", "=MEASURE", "I3", "I2", NULL},
  {"G/t", "C_empty", "=MEASURE", "T4", "T3", NULL},
  {"/1", "C_empty", "<BACK", "C", "", NULL},
  {"c/1", "I3", "=MEASURE", "I5", NULL, NULL},
  {"c/0", "I3", "=MEASURE", "I5", NULL, NULL},
  {"c/0", "I5", "=WHAT IS IT", "I8a", NULL, NULL},
  {"c/1", "I3", "<BACK", "I2", "", NULL},
  {"c/1", "I5", "=CLOSER", "I5_closeup", NULL, NULL},
  {"c/1", "I5", "<BACK", "I3", "", NULL},
  {"c/1", "I5_closeup", "=WHAT IS IT", "I7", NULL, NULL},
  {"cy/1", "I5_closeup", "=WHAT IS IT", "I6", NULL, NULL},
  {"c/1", "I5_closeup", "<BACK", "I5", "", NULL},
  {"cy/1", "I6", "Shorter than a finger", "I7", "I5_closeup", "length=1"},
  {"cy/1", "I6", "About a hand long", "I7", "I5_closeup", "length=2"},
  {"cy/1", "I6", "About a forearm long", "I7", "I5_closeup", "length=3"},
  {"cy/1", "I6", "Longer than that", "I7", "I5_closeup", "length=4"},
  {"cy/1", "I6", "Cannot say", "I7", "I5_closeup", "length=0"},
  {"cy/1", "I6", "<BACK", "I5_closeup", "", NULL},
  {"c/1", "I7", "Tune this antenna", "T0", NULL, NULL},
  {"c/1", "I7", "Grip test", "T8", NULL, NULL},
  {"c/1", "I7", "What SWR means", "HELP", NULL, NULL},
  {"c/1", "I7", "Measure again", "I3", "I2", NULL},
  {"c/1", "I7", "Done", "G0", "", NULL},
  {"c/1", "I7w", "Measure again", "I3", "I2", NULL},
  {"c/1", "I7w", "What SWR means", "HELP", NULL, NULL},
  {"c/1", "I7w", "Done", "G0", "", NULL},
  {"c/1", "I7|I7w", "<BACK", "I5_closeup", "", NULL},
  {"ca/0", "I8a", "Unscrew only the antenna", "I8b", "I5", NULL},
  {"ca/0", "I8a", "Measure again", "I3", "I2", NULL},
  {"ca/0", "I8a", "Done", "G0", "", NULL},
  {"c/0", "I8b", "Fixed it: measure again", "I3", "I2", NULL},
  {"c/0", "I8b", "Check its connector", "I1", "", NULL},
  {"c/0", "I8b", "Done", "G0", "", NULL},
  {"c/0", G_I8_AGAIN, "Measure again", "I3", "I2", NULL},
  {"c/0", G_I8_AGAIN, "Done", "G0", "", NULL},
  {"c/0", "I8h|I8i", "Calibrate again", "C", NULL, NULL},
  {"c/0", "I8h|I8i", "Done", "G0", "", NULL},
  {"co/0", "I8i", "Keep it all the same", "X_stopped", "C", NULL},   // (nothing to keep here: this build writes no calibration)
  {"c/0", "I8a|I8b|I8h|" G_I8_AGAIN, "<BACK", "I5", "", NULL},
  {"c/0", "I8i", "<BACK", "G0", "", NULL},
  // Tune an antenna
  {"c/t", "T0", "Start", "T1", NULL, NULL},
  {"cr/t", "T0", "Carry on", "T4", "T0", "kind=1,target=915000"},
  {"cr/t", "T0", "Start a new run", "T1", NULL, NULL},
  {"c/t", "G0>Tune an antenna", "<BACK", "G0", "", NULL},
  {"c/t", "T1", "A wire or rod to cut", "I1", NULL, "kind=1"},
  {"c/t", "T1", "It slides, or has a screw", "I1", NULL, "kind=2"},
  {"c/t", "T1", "Two wire legs", "I1", NULL, "kind=3"},
  {"cv/t", "T1", "A wire or rod to cut", "T2", NULL, "kind=1"},
  {"c/t", "T1", "Sealed stick or rubber stub", "T1_sealed", NULL, NULL},
  {"c/t", "T1", "A board or a chip", "T1_board", NULL, NULL},
  {"c/t", "T1", "Not sure", "T1_not_sure", NULL, NULL},
  {"c/t", "T1", "<BACK", "T0", "", NULL},
  {"c/t", "T1_sealed|T1_board", "What is this antenna", "I1", NULL, NULL},
  {"c/t", "T1_sealed|T1_board", "Back to the guide", "G0", "", NULL},
  {"c/t", "T1_sealed|T1_board|T1_not_sure", "<BACK", "T1", "", NULL},
  {"cG/t", "I1", "PIN, loose nut", "T2", NULL, NULL},
  {"cG/t", "I1_hole_nut", "I have the adapter", "T2", "I1", NULL},
  {"c/t", "T2", "915 MHz", "T3", NULL, "target=915000"},
  {"c/t", "T2", "433 MHz", "T3", NULL, "target=433920"},
  {"c/t", "T2", "146 MHz", "T3", NULL, "target=146000"},
  {"c/t", "T2", "2.4 GHz", "T3", NULL, "target=2440000"},
  {"c/t", "T2", "1090 MHz", "T3", NULL, "target=1090000"},
  {"c/t", "T2", "156.8 MHz", "T3", NULL, "target=156800"},
  {"c/t", "T2", "462.6 MHz", "T3", NULL, "target=462600"},
  {"c/t", "T2", "868 MHz", "T3", NULL, "target=868000"},
  {"cj/t", "T2", "145 MHz", "T3", NULL, "target=145000"},
  {"cu/t", "T2", "915-928 MHz", "T3", NULL, "target=921500"},
  {"cS/t", "T2", "915 MHz", "T4", NULL, "target=915000"},
  {"S/t", "T2", "915 MHz", "C", NULL, NULL},
  {"c/t", "T2", "Another frequency", "T2_number_pad", NULL, NULL},
  {"c/t", "T1>A wire or rod to cut>PIN, loose nut", "<BACK", "I1", "", NULL},
  {"c/t", "T2_number_pad", "#446", "T3", "T2", "target=446000"},
  {"c/t", "T2_number_pad", "<BACK", "T2", "", NULL},
  {"c/t", "T3", "No: plain wire or rod", "T4", NULL, "coil=0"},
  {"/t", "T3", "No: plain wire or rod", "C", NULL, NULL},
  {"c/t", "T3", "Yes: a coil or a thick part", "T3_length", NULL, "coil=1"},
  {"c/t", "T3", "Cannot tell", "T3_length", NULL, "coil=1"},
  {"c/t", "T3", "Yes: a coil or a thick part>=NEXT>=OK", "T4", "T3_length", NULL},
  {"c/t", "T3", "<BACK", "T2", "", NULL},
  {"c/t", "T3_length", "=NEXT", "T3_length", "", NULL},
  {"c/t", "T3_length", "<BACK", "T3", "", NULL},
  {"c/u", "T4", "No cable: MEASURE", "T6_on_target", NULL, "cable=0"},
  {"c/u", "T4", "Yes, a cable: MEASURE", "T6_on_target", NULL, "cable=1"},
  {"c/u", "T4", "<BACK", "T3", "", NULL},
  {"c/t", "T5", "<BACK", "T4", "", NULL},
  {"c/u", G_T6_CUTS, "I cut that much: measure", "T6_on_target", "T4", NULL},
  {"c/u", G_T6_CUTS, "I cut a different amount", "T6_other_amount", NULL, NULL},
  {"c/u", G_T6_CUTS, "I cut a different amount>=MEASURE", "T6_on_target", "T4", NULL},
  {"cS/u", G_T6_SLIDES, "Live view", "T7", "T6_on_target", NULL},
  {"cS/u", G_T6_SLIDES, "Measure again", "T6_on_target", "T4", NULL},
  {"c/u", "T6_calibrate_again", "Calibrate again", "C", NULL, NULL},
  {"c/u", G_T6_RETRY, "Measure again", "T6_on_target", "T4", NULL},
  {"c/u", G_T6_RETRY, "Touch test", "T8", "T6_on_target", NULL},
  {"c/t", G_T6_REACHED, "Finish", "T9", "T6_cut", NULL},
  {"c/t", G_T6_REACHED, "Touch test", "T8", "T6_cut", NULL},
  {"c/t", G_T6_REACHED, "Measure again", "T6_cut", "T4", NULL},
  {"c/u", G_T6_CUTS "|" G_T6_SLIDES "|T6_calibrate_again|" G_T6_RETRY, "Stop here", "T9", "T6_on_target", NULL},
  {"c/u", G_T6_ALL, "<BACK", "T4", "", NULL},
  {"c/u", "T6_other_amount", "<BACK", "G0", "", NULL},
  {"cS/u", "T7", "=DONE", "T6_on_target", "T4", NULL},
  {"cS/u", "T7", "<BACK", "T6_on_target", "", NULL},
  {"c/t", "T8", "=MEASURE", "T8_quiet", "T8", NULL},
  {"c/t", "T8", "<BACK", "T6_cut", "", NULL},
  {"c/t", G_T8_READ, "=CARRY ON", "T6_cut", "T4", NULL},
  {"c/t", G_T8_READ, "<BACK", "T8", "", NULL},
  {"c/t", "T9", "=DONE", "G0", "", NULL},
  {"c/t", "T9", "<BACK", "T6_cut", "", NULL},
  // Stops and refusals: BACK is to where they came up (straight after g_enter(), that is the first screen)
  {"cU/1", "I3", "=MEASURE", "X_usb", NULL, NULL},
  {"B/1", "C", "=MEASURE", "X_battery", NULL, NULL},
  {"c/-", "I3", "=MEASURE", "X_not_yet", NULL, NULL},
  {"c/1", "X_stopped|X_usb|X_battery|X_not_yet", "<BACK", "G0", "", NULL},
  {"c/1", "X_guide_stopped", "<BACK", "X_guide_stopped", "", NULL},
};
static int g_step_named(const char *name)
{
  for (int s = 0; s < GD_STEPS; s++) if (!strcmp(gd_steps[s].name, name)) return s;
  printf("FAILED: no step is called %s\n", name);
  exit(2);
}
// What a row records, by its name in g_ways[]
static void *g_field(const char *name, int n, int *size)
{
  static const struct { const char *name; void *at; int size; } f[] = {
    {"adapter", &G.adapter, 1}, {"shape", &G.shape, 1}, {"kind", &G.kind, 1}, {"coil", &G.coil, 1}, {"cable", &G.cable, 1},
    {"length", &G.length, 1}, {"target", &G.target_khz, 4}};
  for (unsigned i = 0; i < sizeof f / sizeof f[0]; i++) if ((int)strlen(f[i].name) == n && !strncmp(f[i].name, name, (size_t)n)) { *size = f[i].size; return f[i].at; }
  printf("FAILED: g_ways[] names \"%.*s\", which is nothing a row records\n", n, name);
  exit(2);
}
// rec: before the pick (check 0) each value named is made one that no row records; after it (check 1) each must be the one stated
static int g_recorded(const char *rec, int check)
{
  int wrong = 0;
  for (const char *p = rec; p && *p; ) {
    const char *eq = strchr(p, '='), *end = strchr(p, ',');
    int size;
    void *at = g_field(p, (int)(eq - p), &size);
    uint32_t want = (uint32_t)strtoul(eq + 1, NULL, 10), got = size == 1 ? *(uint8_t *)at : *(uint32_t *)at;
    if (!check) { if (size == 1) *(uint8_t *)at = 0xEE; else *(uint32_t *)at = 0xEE; }
    else if (got != want) { wrong++; printf("       %.*s is %u, not %u\n", (int)(eq - p), p, (unsigned)got, (unsigned)want); }
    p = end ? end + 1 : "";
  }
  return wrong;
}
static void g_pad_type(int how, const char *digits)
{
  static const char keys[] = "123456789.0";
  for (const char *d = digits; *d; d++) {
    int key = (int)(strchr(keys, *d) - keys);
    if (how) g_pad_tap(key);
    else { while (G.pad_key != key) click_right(); hold_right(); }
  }
  if (how) tap_key("OK");
  else { while (G.pad_key != GD_PAD_OK) click_right(); hold_right(); }
}
// What of each step the ways went: its rows (bit i: row i of its table), its main key, its BACK
static struct { uint16_t rows; uint8_t key, back; } g_went[GD_STEPS];
// One pick on the step the guide is on; 0 if it could not be made
static int g_way_pick(int how, const char *pick)
{
  const gd_step_t *st = &gd_steps[G.step];
  int step = G.step, in_guide = U.view == V_GUIDE;
  if (!strcmp(pick, "<BACK")) {
    if (how && in_guide && !M.keys[0]) return 0;      // (no key at all here)
    g_back(how);
    if (in_guide) g_went[step].back = 1;
    return 1;
  }
  if (!in_guide) return 0;
  if (pick[0] == '#') { g_pad_type(how, pick + 1); g_went[step].key = 1; return 1; }
  if (pick[0] == '=') {
    if (!st->key || G.v.n_rows) return 0;
    g_ok(how, pick + 1);
    g_went[step].key = 1;
    return 1;
  }
  int i = g_row(pick);
  if (i < 0) return 0;
  g_went[step].rows |= (uint16_t)(1u << (G.v.row[i] - st->rows));
  g_pick(how, pick);
  return 1;
}
static const gd_data_t *g_data_of(char code)
{
  return code == '1' ? &g_one : code == '2' ? &g_two : code == '0' ? &g_none : code == 't' ? &g_tune : code == 'u' ? &g_next : NULL;
}
static void g_all_ways(int how)
{
  static const char *const title[2] = {"55. Every row, every main key and BACK of every step leads where the plan says: by the jog alone",
                                       "56. The same by touch alone"};
  int tried = 0, wrong = 0, back_wrong = 0, backs = 0, rec_wrong = 0, recs = 0, n = (int)(sizeof g_ways / sizeof g_ways[0]);
  g_section(title[how]);
  memset(g_went, 0, sizeof g_went);
  for (int i = 0; i < n; i++) {
    const g_way_t *w = &g_ways[i];
    const char *data = strchr(w->ctx, '/') + 1;
    char conds[16], lead[640], *first, *more;
    snprintf(conds, sizeof conds, "%.*s", (int)(data - 1 - w->ctx), w->ctx);
    snprintf(lead, sizeof lead, "%s", w->from);
    more = strchr(lead, '>');                         // "STEP>pick>pick": the step is entered and the picks made first
    if (more) *more++ = 0;
    for (first = strtok(lead, "|"); first; first = more ? NULL : strtok(NULL, "|")) {
      char picks[160], from[40], *p, *next;
      int ok = 1;
      g_enter(g_step_named(first), g_data_of(*data), conds);
      idle(2);
      if (strcmp(g_at(), first)) { printf("  FAIL %s could not be entered (%s)\n", first, g_at()); sim.fails++; continue; }
      snprintf(picks, sizeof picks, "%s%s%s", more ? more : "", more ? ">" : "", w->pick);
      for (p = picks; ok && p; p = next) {
        next = strchr(p, '>');
        if (next) *next++ = 0;
        if (!next) { snprintf(from, sizeof from, "%s", g_at()); g_recorded(w->rec, 0); }   // the last pick is the one this line is about
        ok = g_way_pick(how, p);
        if (!ok && !(how && !strcmp(p, "<BACK"))) { printf("  FAIL %s has no \"%s\" to pick (line %d of g_ways[])\n", g_at(), p, i + 1); sim.fails++; }
      }
      if (!ok) continue;
      tried++;
      if (strcmp(g_at(), w->to)) { wrong++; printf("       %s, \"%s\" %s (%s): %s, not %s\n", from, w->pick, g_how[how], w->ctx, g_at(), w->to); continue; }
      if (w->rec) { recs++; rec_wrong += g_recorded(w->rec, 1) != 0; }
      if (w->back && !*w->back) continue;
      backs++;
      g_back(how);
      if (strcmp(g_at(), w->back ? w->back : from)) { back_wrong++; printf("       BACK %s from %s, reached from %s: %s, not %s\n", g_how[how], w->to, from, g_at(), w->back ? w->back : from); }
    }
  }
  printf("       %d ways gone %s, %d of them with BACK after, %d with what they record\n", tried, g_how[how], backs, recs);
  expect("each led to the screen the plan names", wrong == 0);
  expect("and BACK from there to the screen the plan names", back_wrong == 0);
  expect("each row that records an answer recorded the answer it stands for, and each target row its frequency", rec_wrong == 0 && recs >= 40);
  int left = 0;
  for (int s = 0; s < GD_STEPS; s++) {
    const gd_step_t *st = &gd_steps[s];
    for (int k = 0; k < st->n_rows; k++) if (!(g_went[s].rows >> k & 1)) { left++; printf("       %s: no line of g_ways[] goes its row \"%s\"\n", st->name, st->rows[k].label); }
    if (st->key && !st->n_rows && !g_went[s].key) { left++; printf("       %s: no line of g_ways[] goes its key %s\n", st->name, st->key); }
    if (!g_went[s].back && !(how && (s == GD_X_HALT))) { left++; printf("       %s: no line of g_ways[] goes BACK from it\n", st->name); }
  }
  expect("every row of every step was chosen, every main key pressed and BACK gone from every step", left == 0);
  g_off_on();
}

// The calibration inside the guide: three parts and the empty port, forward and back
static void g_gate(int how)
{
  g_enter(GD_I2, &g_one, "");
  idle(2);
  g_pick(how, "Bare metal whip");
  g_expect_at("no guide calibration: the shape leads to it", "C");
  expect("OPEN first, step 1 of 4", G.cal_part == 0 && says("Attach the OPEN") && says("STEP 1 OF 4") && !says("OF 3"));
  expect("it says that the unit's own calibrations are not touched", says("Your own calibrations (Calibrate menu) are not touched"));
  g_ok(how, "MEASURE");
  expect("then SHORT, step 2 of 4", !strcmp(g_at(), "C") && G.cal_part == 1 && says("Attach the SHORT") && says("STEP 2 OF 4"));
  g_ok(how, "MEASURE");
  expect("then LOAD, step 3 of 4", !strcmp(g_at(), "C") && G.cal_part == 2 && says("Attach the LOAD") && says("STEP 3 OF 4"));
  g_back(how);
  expect("BACK from LOAD is SHORT again", !strcmp(g_at(), "C") && G.cal_part == 1);
  g_ok(how, "MEASURE");
  g_ok(how, "MEASURE");
  g_expect_at("after LOAD, the empty port", "C_empty");
  expect("which is step 4 of 4", says("STEP 4 OF 4"));
  expect("it says to take the LOAD off and leave PORT 1 empty", says("ake the LOAD off, leave PORT 1 empty"));
  g_ok(how, "MEASURE");
  g_expect_at("and then the antenna goes on", "I3");
  expect("a guide calibration now exists (in the simulator's made-up unit)", G.cal == 1);
}

// The plan's counts of holds to the right (section 4), from the main menu
static void g_counts(void)
{
  gd_test_t fresh = {0}, calibrated = {.cal = 1, .cond = 0};
  gd_test_t with_length = {.cal = 1, .cond = GD_COND('y')}, fresh_length = {.cond = GD_COND('y')};
  int graph, verdict;
  g_section("57. How many holds to the right it takes");
  gd_test_enter(GD_STEPS, &g_one, &calibrated);
  gk.holds = 0;
  hold_right(); gk.holds++;
  g_pick(0, "What is this antenna"); g_pick(0, "PIN, loose nut"); g_pick(0, "Stick in a plastic cover"); g_ok(0, "");
  g_expect_at("a calibrated unit and a plug that fits", "I5");
  graph = gk.holds;
  g_ok(0, ""); g_ok(0, "");
  g_expect_at("then the close-up and the verdict", "I7");
  printf("       %d holds to the graph, %d to the verdict\n", graph, gk.holds);
  expect("5 holds to the graph and 7 to the verdict", graph == 5 && gk.holds == 7);
  expect("the verdict says TUNED FOR 915 MHz, VERY LIKELY, SWR 1.4 GOOD, 3% bounces back, and its 2:1 width",
         says("TUNED FOR") && shown("915 MHz") && says("VERY LIKELY") && says("915 MHz (LoRa, Meshtastic)") && says("SWR 1.4 GOOD") && says("3% bounces back") && says("2:1 WIDTH 898-934 MHz"));

  g_off_on();
  gd_test_enter(GD_STEPS, &g_one, &with_length);
  gk.holds = 0;
  hold_right(); gk.holds++;
  g_pick(0, "What is this antenna"); g_pick(0, "HOLE, loose nut"); g_pick(0, "I have the adapter"); g_pick(0, "Stick in a plastic cover"); g_ok(0, "");
  g_expect_at("with an adapter", "I5");
  graph = gk.holds;
  g_ok(0, ""); g_ok(0, "");
  g_expect_at("where the length matters it is asked", "I6");
  g_pick(0, "About a hand long");
  g_expect_at("and then the verdict", "I7");
  expect("one more with an adapter (6 to the graph), and one more for the length (9 to the verdict)", graph == 6 && gk.holds == 9);

  g_off_on();
  for (int len = 0; len < 2; len++) {
    gd_test_enter(GD_STEPS, &g_one, len ? &fresh_length : &fresh);
    gk.holds = 0;
    hold_right(); gk.holds++;
    g_pick(0, "What is this antenna"); g_pick(0, "I have the three parts"); g_pick(0, "PIN, loose nut"); g_pick(0, "Stick in a plastic cover");
    g_ok(0, ""); g_ok(0, ""); g_ok(0, ""); g_ok(0, "");
    g_expect_at("a fresh unit: what is needed, and four more for the calibration", "I3");
    g_ok(0, ""); g_ok(0, ""); g_ok(0, "");
    if (len) g_pick(0, "Cannot say");
    g_expect_at("to the verdict", "I7");
    verdict = gk.holds;
    printf("       %d holds to the verdict on a fresh unit%s\n", verdict, len ? ", the length asked" : "");
    expect(len ? "13 with the length asked" : "12 holds", verdict == 12 + len);
    g_off_on();
  }
}

// One round of each flow from the main menu to its end, with the made-up measurement
static void g_flows(int how)
{
  static const char *const title[2] = {"58. Both flows from the main menu to their end, by the jog alone", "59. The same by touch alone"};
  gd_test_t fresh = {0};
  g_section(title[how]);
  g_gate(how);
  g_off_on();
  gd_test_enter(GD_STEPS, &g_one, &fresh);
  if (how) tap_text("Antenna Guide"); else hold_right();
  g_pick(how, "What is this antenna"); g_pick(how, "I have the three parts"); g_pick(how, "PIN, loose nut"); g_pick(how, "Short rubber stub");
  g_ok(how, "MEASURE"); g_ok(how, "MEASURE"); g_ok(how, "MEASURE"); g_ok(how, "MEASURE");
  g_expect_at("What is this antenna, through the calibration", "I3");
  expect("it says to look for a PIN and a HOLE and, as You will need was shown, the short safety line",
         says("Look into both connectors: one side needs a PIN, the other a HOLE.") && says("never a radio, a router or anything powered") && !says("it destroys the tester"));
  g_ok(how, "MEASURE");
  g_expect_at("the graph", "I5");
  expect("READY, the dip numbered, 915 MHz in its table", says("READY") && shown("1") == 2 && says("915.0 MHz"));
  g_ok(how, "CLOSER");
  g_ok(how, "WHAT IS IT");
  g_expect_at("the verdict", "I7");
  g_pick(how, "What SWR means");
  expect_view(V_HELP, -1);
  hold_left();
  g_expect_at("the help page and back", "I7");
  g_pick(how, "Tune this antenna");
  g_expect_at("Tune this antenna", "T0");
  G.d = g_tune; G.d.have = 1;                          // what the tuning flow would measure
  g_pick(how, "Start");
  g_pick(how, "A wire or rod to cut");
  g_expect_at("after a verdict the connector is not asked again", "T2");
  g_pick(how, "915 MHz");
  g_pick(how, "Yes: a coil or a thick part");
  g_expect_at("a coil: its length is asked", "T3_length");
  expect("100 mm to begin with, in steps of 10", G.len_mm == 100 && G.amount_step == 10 && says("100 mm"));
  if (how) { tap_key(DT_KEY_UP); tap_key(DT_KEY_UP); tap_key("NEXT"); tap_key(DT_KEY_DOWN); tap_key("OK"); }
  else { click_right(); click_right(); hold_right(); click_left(); hold_right(); }
  g_expect_at("120 in tens, NEXT, 119 in ones, OK", "T4");
  expect("the length is 119 mm", G.len_mm == 119);
  expect("T4 says its two fixed sentences", says("Unplug the antenna cable from the radio and put that end on PORT 1.") && says("Long wire or outdoor antenna: touch its centre pin to the metal shell first."));
  g_pick(how, "No cable: MEASURE");
  g_expect_at("the advice", "T6_cut");
  expect("CUT 1.5 mm, with the dip, the target and the SWR at the target", says("CUT 1.5 mm") && says("Dip 880.0 MHz, target 915 MHz. SWR at the target 2.9."));
  g_pick(how, "I cut a different amount");
  g_expect_at("another amount", "T6_other_amount");
  expect("its main key says what it does: MEASURE", find_key("MEASURE", &(int){0}, &(int){0}) && !find_key("OK", &(int){0}, &(int){0}));
  if (how) { tap_key(DT_KEY_UP); tap_key("MEASURE"); } else { click_right(); hold_right(); }
  g_expect_at("2.0 mm, MEASURE: measured again", "T6_cut");
  g_pick(how, "I cut that much: measure");
  g_expect_at("the cut confirmed with a second choice, measured again", "T6_cut");
  g_pick(how, "Stop here");
  g_expect_at("Stop here, chosen twice", "T9");
  expect("FINISHED", says("FINISHED"));
  g_ok(how, "DONE");
  g_expect_at("DONE", "G0");
  g_back(how);
  expect_view(V_MENU, M_GUIDE);
}

// A measurement that is running: any press or tap stops it, and only stops it
static void g_stop_one(const char *what, int press)
{
  gx = g_one; gx.phase = GD_PH_MEASURING; gx.trace_n = 300;
  g_enter(GD_I5, &gx, "c");
  idle(2);
  expect("MEASURING 300 / 767, the key says STOP and the legend Tap the screen to stop", says("MEASURING 300 / 767") && says("STOP") && says(GD_LEGEND_BUSY));
  switch (press) {
    case 0: click_right(); break;
    case 1: click_left(); break;
    case 2: hold_right(); break;
    case 3: hold_left(); break;
    case 4: tap(DT_W / 2, 200); break;
    case 5: tap_key("STOP"); break;
  }
  g_expect_at(what, "I3");
  expect("it says Stopped. Nothing was saved. and no measurement is left", says("Stopped. Nothing was saved.") && !G.d.have);
}
static void g_stops(void)
{
  g_section("60. Stopping a measurement, the cut that is armed, the number pad, the banner");
  g_stop_one("a click right stops it: back to where it was started", 0);
  g_stop_one("a click left", 1);
  g_stop_one("a hold right", 2);
  g_stop_one("a hold left", 3);
  g_stop_one("a tap on the graph", 4);
  g_stop_one("a tap on STOP", 5);
  gx = g_tune; gx.phase = GD_PH_HANDS_OFF; gx.count = 3;
  g_enter(GD_T5, &gx, "c");
  idle(2);
  expect("tuning: HANDS OFF 3", says("HANDS OFF 3"));
  tap(40, 300);
  g_expect_at("a tap stops it: back to the set-up screen", "T4");
  expect("which says Stopped. Nothing was changed.", says("Stopped. Nothing was changed."));

  g_enter(GD_T6_CUT, &g_tune, "c");
  idle(2);
  expect("the advice opens on I cut that much: measure", G.sel == 0 && g_row("I cut that much: measure") == 0);
  hold_right();
  expect("one hold only arms it: again to confirm", !strcmp(g_at(), "T6_cut") && G.armed == 1 && says("again to confirm"));
  click_right();
  expect("moving off the row disarms it", G.armed == 0 && G.sel == 1 && !says("again to confirm"));
  click_left();
  hold_right();
  expect("it has to be armed again", G.armed == 1 && !strcmp(g_at(), "T6_cut"));

  gx = g_one; gx.phase = GD_PH_MEASURING; gx.trace_n = 300;
  g_enter(GD_I5, &gx, "c");
  idle(2);
  dt_go(V_MENU, M_GUIDE);                             // (no press does this while it measures: each of them stops it)
  expect("anything else that takes the screen from the guide ends the measurement too", G.d.phase == GD_PH_READY && !gd_busy());

  g_enter(GD_T0, &g_tune, "cr");
  idle(2);
  expect("a stored run: Carry on is the row highlighted, with the target and the cuts so far", G.sel == g_row("Carry on") && says("Carry on: 915 MHz, cuts so far: 2"));
  click_right();
  hold_right();
  expect("Start a new run would drop it: one hold only arms it", !strcmp(g_at(), "T0") && G.armed == G.sel + 1 && says("again to confirm"));
  hold_right();
  g_expect_at("the second starts anew", "T1");

  g_enter(GD_I8A, &g_none, "c");
  idle(2);
  expect("NO DIP FOUND with no adapter fitted: the picture has PORT 1 and the ANTENNA, and no adapter", says("PORT 1") && says("ANTENNA") && !says("ADAPTER"));
  g_enter(GD_I8A, &g_none, "ca");
  idle(2);
  expect("with the adapter fitted it is in the picture", says("ADAPTER"));
  gx = g_tune; gx.n_cuts = 0; gx.total_mm10 = 0;
  g_enter(GD_T9, &gx, "c");
  idle(2);
  expect("FINISHED with nothing cut says CUTS none, not 0 mm", says("CUTS none") && !says("0.0 mm"));
  g_enter(GD_T9, &g_tune, "c");
  idle(2);
  expect("and with two cuts, their number and sum", says("CUTS 2, 6.5 mm in all"));

  g_enter(GD_T2A, NULL, "c");
  idle(2);
  tap_text("5"); tap_text("8"); tap_text("0"); tap_text("0");
  tap_key("OK");
  expect("5800 on the pad is refused in a sentence, and the pad stays", !strcmp(g_at(), "T2_number_pad") && says("Not above 3000 MHz"));
  g_pad_tap(11); g_pad_tap(11); g_pad_tap(11); g_pad_tap(11);
  tap_text("9"); tap_text("0");
  tap_key("OK");
  expect("so is 90", !strcmp(g_at(), "T2_number_pad") && says("Type a frequency from 100 to 3000 MHz."));
  g_pad_tap(11); g_pad_tap(11);
  tap_text("1"); tap_text("4"); tap_text("5"); tap_text("."); tap_text("5");
  tap_key("OK");
  expect("145.5 is taken", G.target_khz == 145500 && strcmp(g_at(), "T2_number_pad"));

  g_enter(GD_I3, &g_one, "cU");
  idle(2);
  g_ok(0, "");
  g_expect_at("USB in the way: MEASURE is refused", "X_usb");
  expect("it says Switch off, unplug USB, switch on", says("Switch off, unplug USB, switch on"));
  hold_left();
  g_expect_at("BACK", "I3");
  g_enter(GD_C_PART, &g_one, "B");
  idle(2);
  g_ok(0, "");
  g_expect_at("a low battery: a calibration reading is refused", "X_battery");
  expect("it says Battery too low to calibrate. Nothing was changed.", says("Battery too low to calibrate. Nothing was changed."));
  g_enter(GD_I3, &g_one, "cB");
  idle(2);
  g_ok(0, "");
  g_expect_at("a low battery does not refuse a measurement of an antenna", "I5");
  g_off_on();
}

// Two taps on one spot, the second beginning `ms` after the first: a finger that taps a row twice
static void g_two_taps(int x, int y, int ms)
{
  guide_read();
  touch_at(T_GAP, x, y, 100);
  touch_at(T_GAP + ms, x, y, 100);
  run();
  idle(2);
}
// The topmost line of the body text on the guide screen as drawn
static const char *g_body_top(void)
{
  const char *top = "";
  int y = DT_H;
  for (int i = 0; i < sim.n_txt; i++) if (sim_txt_font[i] == &dt_font_body && sim.txt[i].x == GD_X && sim.txt[i].y < y) { y = sim.txt[i].y; top = sim.txt[i].s; }
  return top;
}
static void g_rules(void)
{
  static const int apart[] = {150, 300, 450, 600, 750, 900};
  int x = 0, y = 0, ok = 0;
  g_section("61. Two quick taps, BACK into the flow a step was reached in, and other rules of the flow");
  // A row that is highlighted when its screen opens is chosen by one tap (plan D7). The second of two
  // taps must not go on to choose the row highlighted on the next screen, which nobody has read yet.
  // (The times are the simulator's: a redraw takes 0.31 s here. None was measured on a unit.)
  for (unsigned i = 0; i < sizeof apart / sizeof apart[0]; i++) {
    g_enter(GD_T1, NULL, "");
    idle(2);
    G.adapter = 0xEE;
    if (!g_row_at(0, &x, &y)) break;
    g_two_taps(x, y, apart[i]);
    printf("       two taps %d ms apart on the first row of What kind is it?: on %s, kind %d, connector %s\n", apart[i], g_at(), G.kind, G.adapter == 0xEE ? "not answered" : "answered");
    ok += !strcmp(g_at(), "I1") && G.kind == GD_KIND_CUT && G.adapter == 0xEE;
  }
  expect("two taps on a highlighted row, 0.15 to 0.9 s apart, choose that row and answer nothing on the screen it opens", ok == 6);
  if (g_row_at(0, &x, &y)) tap(x, y);
  g_expect_at("a tap on the new screen's highlighted row, once it has been up for a moment, is taken", "T2");
  g_enter(GD_T1, NULL, "");
  idle(2);
  if (find_key("OK", &x, &y)) g_two_taps(x, y, 400);
  g_expect_at("two quick taps on the OK key choose once, too", "I1");
  g_off_on();
  if (find_text("Antenna Guide", 0, &x, &y)) g_two_taps(x, y, 400);
  g_expect_at("and two on the main menu's Antenna Guide open the guide and choose nothing in it", "G0");
  g_off_on();
  hold_right();                                       // (the guide, opened by the jog)
  if (g_row_at(0, &x, &y)) { touch_at(1, x, y, 100); run(); idle(2); }
  g_expect_at("a tap on its highlighted row in the first moment after the guide opens is not taken either", "G0");
  if (g_row_at(0, &x, &y)) tap(x, y);
  g_expect_at("and one a moment later is", "I0");
  gx = g_one; gx.phase = GD_PH_MEASURING; gx.trace_n = 10;
  g_enter(GD_I5, &gx, "c");
  touch_at(1, DT_W / 2, 200, 100);                    // (at once: no waiting for the screen to be read)
  run();
  idle(2);
  g_expect_at("a tap that stops a measurement is taken at once, however new the screen", "I3");

  // BACK from a screen of the other flow puts the flow back
  g_enter(GD_G0, &g_tune, "c");
  idle(2);
  g_pick(0, "Tune an antenna"); g_pick(0, "Start"); g_pick(0, "Sealed stick or rubber stub"); g_pick(0, "What is this antenna");
  g_expect_at("Tune an antenna > Start > Sealed stick > What is this antenna", "I1");
  hold_left(); hold_left();
  g_expect_at("BACK twice: the kinds again", "T1");
  g_pick(0, "A wire or rod to cut"); g_pick(0, "PIN, loose nut");
  g_expect_at("a wire to cut and its connector lead on to the target, as in tuning, not to the shape", "T2");
  g_enter(GD_I7, &g_one, "c");
  idle(2);
  g_pick(0, "Tune this antenna");
  hold_left();
  g_expect_at("a verdict > Tune this antenna > BACK", "I7");
  g_pick(0, "Grip test");
  expect("its Grip test is still the grip test, not tuning's touch test",
         !strcmp(g_at(), "T8") && says("Grip test") && says("Wrap a hand round the tester's case") && !says("Hold the cable in your fist"));
  hold_left();
  g_pick(0, "Measure again");
  hold_left();
  g_expect_at("BACK, Measure again, BACK: the shape", "I2");
  g_pick(0, "Short rubber stub");
  g_expect_at("and a shape leads to the antenna's screen of What is this antenna, not to tuning's set-up", "I3");

  // BACK from the set-up screen is the last question, and the length typed is kept
  g_enter(GD_T3, &g_tune, "c");
  idle(2);
  g_pick(0, "Yes: a coil or a thick part");
  click_right(); click_right(); click_right(); hold_right(); click_right(); click_right(); hold_right();
  expect("a coil, 132 mm, then the set-up screen", !strcmp(g_at(), "T4") && G.len_mm == 132);
  hold_left();
  expect("BACK from there is the length, still 132 mm", !strcmp(g_at(), "T3_length") && says("132 mm"));
  hold_left(); hold_left();
  g_expect_at("BACK twice more (the ones, then the tens): the coil question", "T3");
  g_pick(0, "Yes: a coil or a thick part");
  expect("asked again, the length is still 132 mm, in steps of 10", !strcmp(g_at(), "T3_length") && G.len_mm == 132 && G.amount_step == 10 && says("132 mm"));

  // A measurement the guide stopped itself can be tried once more
  g_enter(GD_I3, &g_one, "c");
  idle(2);
  G.d.stop_code = GD_STOP_DEADLINE;
  gd_set_step(GD_X_STOPPED, GD_FWD);
  idle(2);
  expect("STOPPED G-01 says that nothing was saved or changed", !strcmp(g_at(), "X_stopped") && says("STOPPED G-01") && says("Nothing was saved and nothing was changed. Press BACK and try once more."));
  hold_left();
  g_expect_at("and BACK is where the measurement was started", "I3");
  g_enter(GD_C_PART, &g_one, "o");
  idle(2);
  G.d.stop_code = GD_STOP_FLASH;
  gd_set_step(GD_X_STOPPED, GD_FWD);
  idle(2);
  expect("while calibrating it says what became of the calibration first", says("STOPPED G-02") && says("Not saved. No guide calibration yet.") && says("Nothing else was changed. Press BACK and try once more."));
  hold_left();
  g_expect_at("and BACK is the calibration", "C");

  // After NO CONTACT the connector is looked at once more, and the shape is not asked twice
  g_enter(GD_I8B, &g_none, "c");
  G.shape = 3;
  idle(2);
  g_pick(0, "Check its connector"); g_pick(0, "HOLE, loose nut"); g_pick(0, "I have the adapter");
  expect("NO CONTACT > Check its connector > a connector with its adapter: the antenna's screen, the shape as it was answered",
         !strcmp(g_at(), "I3") && G.shape == 3 && G.adapter == GD_ADAPTER_ON);
  hold_left();
  g_expect_at("BACK from there is the shape, for whoever wants to change it", "I2");
  hold_left();
  g_pick(0, "PIN, loose nut");
  g_expect_at("and going forward from the connector again, the shape is asked as always", "I2");

  // The plan's fixed first line (D4): on every open-like, NO CLEAR DIP and weak-dip screen
  static const struct { uint8_t step; const gd_data_t *d; const char *conds; } pin[] = {
    {GD_I7W, &g_one, "c"}, {GD_I8A, &g_none, "ca"}, {GD_I8B, &g_none, "c"}, {GD_I8B, &g_none, "ce"}, {GD_I8C, &g_none, "ca"},
    {GD_I8E, &g_none, "c"}, {GD_T6_NO_DIP, &g_tune, "c"}, {GD_T4, &g_tune, "c"}};
  ok = 0;
  for (unsigned i = 0; i < sizeof pin / sizeof pin[0]; i++) {
    g_enter(pin[i].step, pin[i].d, pin[i].conds);
    idle(2);
    if (!strncmp(g_body_top(), "First check: PIN meets HOLE", 27) && says(GD_PIN)) ok++;
    else printf("       %s begins with \"%s\"\n", g_at(), g_body_top());
  }
  expect("the weak dip, NO DIP FOUND (before and after the comparison), NO CONTACT, NO CLEAR DIP, tuning's NO DIP FOUND and its set-up screen all begin with First check: PIN meets HOLE at every joint, screwed fully home.", ok == 8);
  // Section 3b: the antenna's screen without You will need before it
  g_enter(GD_I3, NULL, "c");
  idle(2);
  expect("on a calibrated unit You will need is passed over, so the antenna's screen has both safety sentences in full",
         says("Take the antenna off its radio or router first.") && says("it destroys the tester.") &&
         says("The tester cannot tell if something is powered. It will not warn you.") && !says("never a radio, a router or anything powered"));

  // The live view ends on any jog press and on its key, and on no other tap (plan D7)
  ok = 0;
  for (int k = 0; k < 6; k++) {
    g_enter(GD_T7, &g_next, "cS");
    idle(2);
    if (!k) expect("the live view's legend says how it ends, and its one key is DONE", says(GD_LEGEND_LIVE) && !says(GD_LEGEND) && M.keys[0] && !strcmp(M.keys[0], "DONE") && !M.keys[1]);
    switch (k) {
      case 0: click_right(); break;
      case 1: click_left(); break;
      case 2: hold_right(); break;
      case 3: hold_left(); break;
      case 4: tap_key("DONE"); break;
      case 5: tap(DT_W / 2, 200); break;
    }
    if (!strcmp(g_at(), k < 5 ? "T6_on_target" : "T7")) ok++;
    else printf("       press %d on the live view: %s\n", k, g_at());
  }
  expect("a click either way, a hold either way and a tap on DONE each end it and show the new reading; a tap on the graph does not", ok == 6);
  g_enter(GD_T7, &g_next, "cSU");
  idle(2);
  hold_left();
  g_expect_at("a hold to the left there is not BACK: it ends the live view as DONE does, with one more reading (which a computer on USB refuses)", "X_usb");

  // Two frequencies in a headline share one unit
  gx = g_two; gx.head_khz[0] = 915000; gx.head_khz[1] = 2440000;
  g_enter(GD_I7, &gx, "c");
  idle(2);
  expect("one below 2 GHz and one above: both in whole MHz, 915 AND 2440 MHz", says("915 AND 2440 MHz") && !says("915 AND 2.4 GHz"));
  gx.head_fmt = GD_HEAD_RANGE; gx.head_khz[0] = 1710000; gx.head_khz[1] = 2170000;
  g_enter(GD_I7, &gx, "c");
  idle(2);
  expect("and a range the same: 1710 - 2170 MHz", says("1710 - 2170 MHz"));
  g_enter(GD_I7, &g_two, "c");
  idle(2);
  expect("both above: 2.4 AND 5.5 GHz", says("2.4 AND 5.5 GHz"));

  // The targets, in each region's order (plan D7)
  static const char *const order[3][GD_T2_PRESETS + 1] = {
    {"868 MHz", "433 MHz", "145 MHz", "2.4 GHz", "1090 MHz", "156.8 MHz", "915 MHz", "462.6 MHz", "Another frequency"},
    {"915 MHz", "433 MHz", "146 MHz", "2.4 GHz", "1090 MHz", "156.8 MHz", "462.6 MHz", "868 MHz", "Another frequency"},
    {"915-928 MHz", "433 MHz", "146 MHz", "2.4 GHz", "1090 MHz", "156.8 MHz", "462.6 MHz", "868 MHz", "Another frequency"}};
  ok = 0;
  for (int region = 0; region < 3; region++) {
    g_enter(GD_T2, NULL, region == 0 ? "cj" : region == 1 ? "c" : "cu");
    idle(2);
    int same = G.v.n_rows == GD_T2_PRESETS + 1;
    for (int i = 0; same && i < G.v.n_rows; i++) same = !strcmp(G.v.row[i]->label, order[region][i]) && shown(order[region][i]) == 1;
    ok += same;
  }
  expect("Tune it for what? lists the region's own band first: 868 MHz and 145 MHz in Region 1, 915 MHz and 146 MHz in Region 2, 915-928 MHz in Region 3", ok == 3);
  g_off_on();
}

// The tester's own screens in this build. Their script (lv_sim.c, sections 1 to 38) runs in the build
// without the guide only: it goes by the rows' places in the main menu, which the guide's row moves.
// This is the short way through what a person does there: calibrate, measure, save, change a
// setting, switch off and on. The figures asked for are the ones that script asks for.
static void g_tester(void)
{
  g_section("62. The tester's own screens in this build: calibrate, measure, save, a setting, off and on");
  calibrate_by_taps("HF all bands");
  const properties_t *p = get_properties(0);
  expect("its own calibration of HF, by taps, is in flash, in the first slot, and reads back whole",
         p && p->_cal_frequency0 == 1500000 && p->_cal_frequency1 == 31000000 && p->_cal_sweep_points == 201 && (p->_cal_status & CALSTAT_APPLY));
  antenna(14.2e6, 20, 60);
  g_off_on();
  expect_view(V_MENU, M_CHECK);
  hold_right(); expect_view(V_GROUPS, 0);
  hold_right(); expect_view(V_BANDS, 0);
  for (int i = 0; i < 5; i++) click_right();
  hold_right(); expect_view(V_CHECK, -1);
  expect("Antenna Check, HF, 20m: the sweep is 13.825 to 14.525 MHz", dt_band == 5 && frequency0 == 13825000 && frequency1 == 14525000);
  idle(2);
  check_reading("20m", 14.2e6, 1.20);
  tap_key("SAVE"); expect_view(V_SAVED, 0);
  expect("SAVE: one result saved, and listed", dt_saved_count() == 1 && says("#1  20m"));
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  hold_right();
  expect("Settings, select on Theme: NIGHT, saved at once", DT_THEME_IDX == 1 && item(S_THEME, "Theme", "NIGHT"));
  g_off_on();
  idle(2);
  expect("switched off and on: Antenna Check on 20m again, in the NIGHT theme, with the result still saved", U.view == V_CHECK && dt_band == 5 && DT_THEME_IDX == 1 && dt_saved_count() == 1);
  check_reading("20m after off and on", 14.2e6, 1.20);
  hold_left();
  expect_view(V_MENU, M_CHECK);
  click_left();
  hold_right();
  g_expect_at("and the guide opens from there as on a new unit", "G0");
  attach(DEV_LOAD);
}

//------------------------------------------------------------------------------
// Every screen, for the contact sheets
//------------------------------------------------------------------------------
static void p_sel1(void) { G.sel = 1; }
static void p_sel2(void) { G.sel = 2; }
static void p_sel3(void) { G.sel = 3; }
static void p_sel6(void) { G.sel = 6; }
static void p_armed(void) { G.sel = 0; G.armed = 1; }
static void p_armed_stop(void) { G.sel = 2; G.armed = 3; }
static void p_short(void) { G.cal_part = 1; }
static void p_load(void) { G.cal_part = 2; }
static void p_typed(void) { snprintf(G.pad, sizeof G.pad, "446.5"); G.pad_key = GD_PAD_OK; }
static void p_too_high(void) { snprintf(G.pad, sizeof G.pad, "5800"); G.pad_key = GD_PAD_OK; G.pad_err = "Not above 3000 MHz: up there 1 mm moves the dip too far to tune by."; }
static void p_ones(void) { G.len_mm = 119; G.amount_step = 1; }

static void g_theme(int t) { DT_CFG_THEME = (uint8_t)((DT_CFG_THEME & 0xF0) | t); U.dirty = true; }
static void g_home_sheet(void)
{
  char name[32], how[96];
  for (int t = 0; t < DT_THEME_COUNT; t++) {
    g_off_on();
    g_theme(t);
    idle(2);
    snprintf(name, sizeof name, "menu_theme_%d", t + 1);
    snprintf(how, sizeof how, "Switch on. Theme: %s", dt_themes[t].name);
    g_texts_bad(name, 0);
    shot(name);
    fprintf(gk.list, "home\t%s\t%s\n", name, how);
    snprintf(name, sizeof name, "G0_home_theme_%d", t + 1);
    snprintf(how, sizeof how, "Main menu > Antenna Guide. Theme: %s", dt_themes[t].name);
    g_post = NULL;
    g_enter(GD_G0, NULL, "");
    g_theme(t);
    idle(2);
    g_texts_bad(name, 0);
    shot(name);
    fprintf(gk.list, "home\t%s\t%s\n", name, how);
  }
  g_off_on();
}
// The edition's name on the power-on and About screens, with everyone's credit still there
static void g_edition(void)
{
  g_off_on();
  expect("the power-on screen says DipStick, LiteVNA 64 and the edition's name",
         port_said("DipStick") && port_said("LiteVNA 64") && port_said(DT_EDITION));
  shot_latch("edition_power_on");
  fprintf(gk.list, "home\tedition_power_on\tSwitch on: the first thing on the screen\n");
  if (U.view != V_MENU) tap_key("MENU");
  tap_text("Settings"); tap_text("About"); expect_view(V_ABOUT, -1);
  expect("About names the edition, says it is unofficial, and still names DipStick and Dude Tested",
         says(DT_EDITION " (unofficial)") && says("DipStick") && says("by Dude Tested"));
  expect("and the licence, AetherVNA, DiSlord, edy555 and the fonts",
         says("Free and open source (GPL). This port runs on AetherVNA's hardware layer (the AetherSDR project); "
              "DipStick was built on NanoVNA-D by DiSlord, from the original NanoVNA by edy555.") &&
         says("Text: Atkinson Hyperlegible, Braille Institute (SIL OFL). Presets: ideas from NanoAnalyzer by pcpackrat."));
  int no_glyph = 0;                          // (some of the fonts hold only the letters they were made for)
  for (int i = 0; i < sim.n_txt; i++) {
    const dt_font_t *f = sim_txt_font[i];
    for (const char *p = sim.txt[i].s; *p; p++) {
      uint8_t c = (uint8_t)*p;
      no_glyph += c < f->first || c > f->last || (c != ' ' && !f->g[c - f->first].adv);
    }
  }
  expect("every letter on the page is in its font", no_glyph == 0);
  int caption_y = 0;
  for (int i = 0; i < sim.n_txt; i++) if (!strcmp(sim.txt[i].s, "Buy me a coffee")) caption_y = sim.txt[i].y;
  expect("and the line under the codes is above the keys", caption_y > 0 && caption_y + dt_font_small.height <= DT_KEYS_Y);
  shot("edition_about");
  fprintf(gk.list, "home\tedition_about\tMain menu > Settings > About\n");
  g_off_on();
}
// The main menu of a unit with a calibration of its own. Made last: the calibration stays in flash
// until the next section starts.
static void g_home_calibrated(void)
{
  g_off_on();
  calibrate_by_taps("HF all bands");
  g_off_on();
  idle(2);
  expect("a unit with a calibration of its own opens on Antenna Check, with CAL OK in the status bar and OK in the Calibrate row",
         U.view == V_MENU && U.sel == M_CHECK && says("CAL OK") && item(M_CAL, "Calibrate", "OK"));
  g_texts_bad("menu_calibrated", 0);
  shot("menu_calibrated");
  fprintf(gk.list, "home\tmenu_calibrated\tSwitch on, with a range calibrated under Calibrate: Antenna Check is highlighted\n");
  click_left();
  g_texts_bad("menu_calibrated_guide_row", 0);
  shot("menu_calibrated_guide_row");
  fprintf(gk.list, "home\tmenu_calibrated_guide_row\tThe same, one click left: the guide's row and its note\n");
  g_off_on();
}

static void g_identify_sheet(void)
{
  const char *s = "identify";
  scene(s, "G0_home", "Main menu > Antenna Guide", GD_G0, NULL, "");
  scene(s, "G0_home_calibrated", "The same once a guide calibration exists", GD_G0, NULL, "c");
  scene(s, "I0_need", "G0 > What is this antenna (no guide calibration yet)", GD_I0, NULL, "");
  scene(s, "I0_no_parts", "I0 > I do not have the three parts", GD_I0B, NULL, "");
  scene(s, "I1_connector", "I0 > I have the three parts", GD_I1, NULL, "");
  g_post = p_sel1;
  scene(s, "I1_connector_row_2", "I1, one click right: the note follows the row", GD_I1, NULL, "");
  scene(s, "I1_hole_nut", "I1 > HOLE, loose nut", GD_I1A, NULL, "");
  scene(s, "I1_hole_thread", "I1 > HOLE, outside thread", GD_I1B, NULL, "");
  scene(s, "I1_pin_thread", "I1 > PIN, outside thread", GD_I1C, NULL, "");
  scene(s, "I1_other", "I1 > Something else", GD_I1X, NULL, "");
  scene(s, "I2_shape", "I1 > PIN, loose nut", GD_I2, NULL, "");
  g_post = p_sel6;
  scene(s, "I2_shape_row_7", "I2, six clicks right", GD_I2, NULL, "");
  scene(s, "I2_puck", "I2 > On a cable: small puck or box (GPS)", GD_I2A, NULL, "");
  scene(s, "C_open", "I2 > any shape, no guide calibration yet", GD_C_PART, NULL, "o");
  g_post = p_short;
  scene(s, "C_short", "C > MEASURE (simulator only: the firmware does not measure yet)", GD_C_PART, &g_one, "o");
  g_post = p_load;
  scene(s, "C_load", "C > MEASURE again (simulator only)", GD_C_PART, &g_one, "o");
  g_post = p_load;
  scene(s, "C_load_check", "The LOAD read unlike a load (simulator only)", GD_C_PART, &g_one, "oW");
  scene(s, "C_empty", "C > MEASURE a third time (simulator only)", GD_C_EMPTY, &g_one, "o");
  scene(s, "I3_attach", "After the calibration: You will need was shown, so the short safety line", GD_I3, NULL, "ci");
  scene(s, "I3_attach_long", "I2 > any shape on a calibrated unit: the full safety text", GD_I3, NULL, "c");
  scene(s, "I3_attach_adapter", "The same when I have the adapter was chosen", GD_I3, NULL, "cia");
  scene(s, "I3_attach_no_adapter", "The same after Measure without it", GD_I3, NULL, "cie");
  scene(s, "I3_attach_magnet", "The same for a whip on a magnet base", GD_I3, NULL, "cim");
  scene(s, "I3_stopped", "A press or tap while it measured", GD_I3, NULL, "cis");
  gx = g_one; gx.phase = GD_PH_HANDS_OFF; gx.count = 3; gx.trace_n = 0;
  scene(s, "I4_hands_off", "I3 > MEASURE (simulator only, as every screen with a figure)", GD_I5, &gx, "c");
  gx = g_one; gx.phase = GD_PH_MEASURING; gx.trace_n = 300;
  scene(s, "I4_measuring", "A moment later: the curve grows from the left", GD_I5, &gx, "c");
  gx = g_one; gx.phase = GD_PH_LOOKING;
  scene(s, "I4_looking_closer", "The second pass, around each dip", GD_I5, &gx, "c");
  scene(s, "I5_graph_one_dip", "The measurement is done", GD_I5, &g_one, "c");
  scene(s, "I5_graph_two_dips", "An antenna with two dips", GD_I5, &g_two, "c");
  gx = g_two; gx.dip_sel = 1;
  g_post = p_sel1;
  scene(s, "I5_graph_dip_2_chosen", "I5, one click right, or a tap on dip 2", GD_I5, &gx, "c");
  scene(s, "I5_graph_four_dips", "The most the table holds: a 433 MHz whip with two echoes, and one dip more", GD_I5, &g_four, "c");
  scene(s, "I5_closeup", "I5 > CLOSER", GD_I5Z, &g_one, "c");
  gx = g_four; gx.dip_sel = 2;
  scene(s, "I5_closeup_echo", "Dip 3 of the four: an echo of another, with no SWR 2 width", GD_I5Z, &gx, "c");
  scene(s, "I6_length", "I5 close-up > WHAT IS IT, when the length could change the answer", GD_I6, &g_one, "cy");
}

static void g_identify_outcomes(void)
{
  const char *s = "identify_outcomes";
  scene(s, "I7_verdict", "I5 close-up > WHAT IS IT", GD_I7, &g_one, "c");
  scene(s, "I7_verdict_two_bands", "Two dips: LIKELY, and a second family", GD_I7, &g_two, "c");
  gx = g_one; gx.head_fmt = GD_HEAD_RANGE; gx.head_khz[0] = 868000; gx.head_khz[1] = 915000; gx.family = GD_FAM_868; gx.also = GD_FAM_915; gx.conf = GD_CONF_LIKELY;
  scene(s, "I7_verdict_range", "A wide dip over two bands", GD_I7, &gx, "c");
  scene(s, "I7_verdict_other_region", "A 915 MHz antenna, Settings > ITU region 1", GD_I7, &g_one, "cj");
  gx = g_one; gx.conf = GD_CONF_NONE;
  scene(s, "I7_verdict_no_word", "No confidence word earned", GD_I7, &gx, "c");
  gx = g_two; gx.swr100 = 108; gx.dip[0].swr100 = 108;
  scene(s, "I7_verdict_all_lines", "Every line it can have at once, with Reference set to 75 ohm", GD_I7, &gx, "chz");
  g_post = p_sel3;
  scene(s, "I7_verdict_row_4", "I7, three clicks right", GD_I7, &g_one, "c");
  gx = g_one; gx.swr100 = 360; gx.dip[0].swr100 = 360; gx.dip[0].lo_khz = 0; gx.conf = GD_CONF_NONE;
  scene(s, "I7w_weak", "A dip that is there, but shallow: SWR 3.0 to 4.4", GD_I7W, &gx, "c");
  scene(s, "I8a_no_dip", "I3 > MEASURE with an adapter fitted: nearly everything came back", GD_I8A, &g_none, "ca");
  scene(s, "I8b_no_contact", "I8a > Unscrew only the antenna: it reads the same", GD_I8B, &g_none, "ca");
  scene(s, "I8b_no_contact_bare", "I3 > MEASURE with no adapter: it reads as the empty port did", GD_I8B, &g_none, "c");
  scene(s, "I8b_no_contact_no_adapter", "The same after Measure without it", GD_I8B, &g_none, "ce");
  scene(s, "I8c_no_dip", "I8a > Unscrew only the antenna: it reads differently", GD_I8C, &g_none, "ca");
  scene(s, "I8d_short", "It reads as a short circuit", GD_I8D, &g_none, "c");
  gx = g_none; gx.dip_khz = 1320000; gx.swr100 = 450;     // (the best spot, where no dip is)
  scene(s, "I8e_no_clear_dip", "The best spot is too shallow to call a dip", GD_I8E, &gx, "c");
  scene(s, "I8f_load", "Flat and low everywhere", GD_I8F, &g_none, "c");
  scene(s, "I8g_cable", "A regular row of dips", GD_I8G, &g_none, "c");
  scene(s, "I8g_cable_magnet", "The same for a whip on a magnet base", GD_I8G, &g_none, "cm");
  scene(s, "I8h_calibrate_again", "The reading cannot be right with this calibration", GD_I8H, &g_none, "c");
  scene(s, "I8i_check_parts", "A calibration reading was unlike its part, an earlier one kept", GD_I8I, &g_none, "co");
  scene(s, "I8i_check_parts_first", "The same with no earlier calibration", GD_I8I, &g_none, "o");
  gx = g_none; gx.dip_khz = 150000;
  scene(s, "I8j_below_100", "Evenly spaced dips whose main dip would be below 100 MHz", GD_I8J, &gx, "c");
  gx = g_none; gx.dip_khz = 1800000; gx.swr100 = 190;
  scene(s, "I8k_no_single_dip", "Much is taken in somewhere, with no dip of its own there", GD_I8K, &gx, "c");
}

static void g_tune_sheet(void)
{
  const char *s = "tune";
  scene(s, "T0_need", "G0 > Tune an antenna", GD_T0, NULL, "c");
  scene(s, "T0_need_first", "The same with no guide calibration yet", GD_T0, NULL, "");
  scene(s, "T0_stored_run", "A run was stored (simulator only: nothing stores one yet)", GD_T0, NULL, "cr");
  scene(s, "T1_kind", "T0 > Start", GD_T1, NULL, "c");
  scene(s, "T1_sealed", "T1 > Sealed stick or rubber stub", GD_T1A, NULL, "c");
  scene(s, "T1_board", "T1 > A board or a chip", GD_T1B, NULL, "c");
  scene(s, "T1_not_sure", "T1 > Not sure", GD_T1C, NULL, "c");
  scene(s, "T2_target", "T1 > a kind, then the connector (region 2)", GD_T2, NULL, "c");
  scene(s, "T2_target_region_1", "Settings > ITU region 1", GD_T2, NULL, "cj");
  scene(s, "T2_target_region_3", "Settings > ITU region 3", GD_T2, NULL, "cu");
  scene(s, "T2_number_pad", "T2 > Another frequency", GD_T2A, NULL, "c");
  g_post = p_typed;
  scene(s, "T2_number_pad_typed", "446.5 typed, OK highlighted", GD_T2A, NULL, "c");
  g_post = p_too_high;
  scene(s, "T2_number_pad_refused", "5800 typed, then OK", GD_T2A, NULL, "c");
  scene(s, "T3_coil", "T2 > a target, for a wire to cut", GD_T3, NULL, "c");
  scene(s, "T3_length", "T3 > Yes or Cannot tell", GD_T3A, NULL, "c");
  g_post = p_ones;
  scene(s, "T3_length_ones", "T3 length > NEXT", GD_T3A, NULL, "c");
  scene(s, "T4_setup", "After the target (and the calibration)", GD_T4, NULL, "c");
  scene(s, "T4_stopped", "A press or tap while it measured", GD_T4, NULL, "cs");
  gx = g_tune; gx.phase = GD_PH_HANDS_OFF; gx.count = 3; gx.trace_n = 0;
  scene(s, "T5_hands_off", "T4 > MEASURE (simulator only, as every screen with a figure)", GD_T5, &gx, "c");
  gx = g_tune; gx.phase = GD_PH_MEASURING; gx.trace_n = 420;
  scene(s, "T5_measuring", "A moment later", GD_T5, &gx, "c");
  gx = g_tune; gx.phase = GD_PH_LOOKING;
  scene(s, "T5_looking_closer", "The second pass, around the dip", GD_T5, &gx, "c");
  scene(s, "T6_cut", "The reading is done: the advice", GD_T6_CUT, &g_tune, "c");
  gx = g_tune; gx.cut_mm10 = 20;
  scene(s, "T6_other_amount", "T6 > I cut a different amount", GD_T6M, &gx, "c");
  scene(s, "T7_live", "T6 > Live view (slide types)", GD_T7, &g_tune, "cS");
  scene(s, "T8_touch_test", "T6 > Touch test", GD_T8, &g_tune, "c");
  scene(s, "T8_grip_test", "I7 > Grip test", GD_T8, &g_one, "cg");
  scene(s, "T9_finished", "T6 > Finish, once the dip is on the target", GD_T9, &g_done, "c");
  scene(s, "T9_finished_all_lines", "T6 > Stop here, twice: stopped early, through a cable, touch test NOT QUIET, Reference 75 ohm", GD_T9, &g_tune, "cbtz");
  gx = g_done; gx.n_cuts = 0; gx.total_mm10 = 0; gx.start_khz = gx.dip_khz; gx.start_swr100 = gx.swr_t100;
  scene(s, "T9_finished_quiet", "On the target at the first reading: nothing cut, touch test QUIET", GD_T9, &gx, "cl");
}

// Each outcome with a reading of its own that fits what the screen says (plan D7). The target is
// 915 MHz but for the two outcomes that only a low target has.
static void g_tune_outcomes(void)
{
  const char *s = "tune_outcomes";
  static const struct { uint8_t step; const char *conds, *how; uint32_t target, dip, was; double ohms; uint8_t pct10; } o[] = {
    {GD_T6_CUT, "cb", "Through a cable: the SWR line says so", 915000, 880000, 849000, 66, 0},
    {GD_T6_LEGS, "c", "Two wire legs", 915000, 880000, 849000, 66, 0},
    {GD_T6_SHORTEN, "cS", "A slide type that is too long", 915000, 880000, 0, 66, 40},
    {GD_T6_LENGTHEN, "cS", "A slide type that is too short", 915000, 941000, 0, 66, 30},
    {GD_T6_PUSH_IN, "cS", "A slide type and a target below 167 MHz, no dip in reach", 146000, 0, 0, 0, 0},
    {GD_T6_ROUGH, "c", "The reading cannot be right with this calibration", 915000, 0, 0, 0, 0},
    {GD_T6_NO_DIP, "c", "No dip near the target", 915000, 0, 0, 0, 0},
    {GD_T6_NOT_STEADY, "c", "Two readings in a row disagree (the grey curve is the first)", 915000, 893200, 880000, 66, 0},
    {GD_T6_THIRD, "c", "About three times too long: the same dip is found near a third", 915000, 902000, 0, 66, 0},
    {GD_T6_TOO_LONG, "c", "Target 146 MHz: the dip followed is not the main one", 146000, 152000, 0, 66, 0},
    {GD_T6_WRONG_WAY, "c", "After a cut the dip moved away from the target", 915000, 868000, 880000, 66, 0},
    {GD_T6_NO_MOVE, "c", "After a cut the dip is where it was", 915000, 880400, 880000, 66, 0},
    {GD_T6_FAR_OFF, "c", "The dip is more than a quarter below the target", 915000, 650000, 0, 66, 0},
    {GD_T6_ON_TARGET, "c", "SWR at the target 1.5 or less", 915000, 914000, 899000, 64, 0},
    {GD_T6_RIGHT_LEN, "c", "The dip is on the target, the SWR there above 2", 915000, 914000, 899000, 130, 0},
    {GD_T6_TOO_SHORT, "c", "The dip is above the target: nothing more to cut", 915000, 941000, 0, 66, 0},
    {GD_T6_GOOD, "c", "SWR at the target 2 or less, and the next cut too small to make", 915000, 910000, 899000, 88, 0},
    {GD_T6_CLOSE, "c", "The same with the SWR above 2", 915000, 910000, 899000, 118, 0},
    {GD_T6_ON_FREQ, "cb", "The dip is on the target, measured through a cable", 915000, 914000, 899000, 80, 0},
  };
  g_post = p_armed;
  scene(s, "T6_cut_armed", "T6 > I cut that much: measure, chosen once", GD_T6_CUT, &g_tune, "c");
  g_post = p_armed_stop;
  scene(s, "T6_cut_stop_armed", "T6 > Stop here, chosen once", GD_T6_CUT, &g_tune, "c");
  for (unsigned i = 0; i < sizeof o / sizeof o[0]; i++) {
    char name[48];
    snprintf(name, sizeof name, "%s%s", gd_steps[o[i].step].name, o[i].step == GD_T6_CUT ? "_cable" : "");
    gx = g_reading(o[i].target == G_TARGET ? g_khz_near : g_khz_low, o[i].target, o[i].dip, o[i].ohms, o[i].was);
    if (o[i].pct10) gx.pct10 = o[i].pct10;
    if (o[i].step != GD_T6_CUT && o[i].step != GD_T6_LEGS) gx.cut_mm10 = 0;
    g_post_target = o[i].target;
    scene(s, name, o[i].how, o[i].step, &gx, o[i].conds);
  }
  gx = g_tune; gx.result = GD_T6_ON_TARGET;
  scene(s, "T8_quiet", "T8 > MEASURE: the dip stayed", GD_T8_QUIET, &gx, "c");
  scene(s, "T8_quiet_grip", "The same as the grip test of What is this antenna", GD_T8_QUIET, &g_one, "cg");
  gx.was_khz = 880000; gx.dip_khz = 871500;
  scene(s, "T8_not_quiet", "T8 > MEASURE: the dip moved", GD_T8_NOT_QUIET, &gx, "c");
  gx = g_tune;
  scene(s, "T8_cannot_tell", "T8 > MEASURE: no difference that can be trusted", GD_T8_CANNOT, &gx, "c");
  scene(s, "T8_no_steady_dip", "T8 > MEASURE: no steady dip to compare", GD_T8_REFUSED, &gx, "c");
}

static void g_stops_sheet(void)
{
  const char *s = "stops";
  char name[40], how[96];
  for (int code = 1; code < GD_STOP_CODES; code++) {
    int halt = code == GD_STOP_CANARY || code == GD_STOP_ASSERT;
    gx = g_one; gx.stop_code = (uint8_t)code;
    snprintf(name, sizeof name, "%s_G-%02d", halt ? "X_guide_stopped" : "X_stopped", code);
    snprintf(how, sizeof how, "The guide stopped itself, reason %d (simulator only: nothing stops it yet)", code);
    scene(s, name, how, halt ? GD_X_HALT : GD_X_STOPPED, &gx, "c");
  }
  gx = g_one; gx.stop_code = GD_STOP_FLASH;
  scene(s, "X_stopped_calibrating", "The same while a calibration was being made, an earlier one kept", GD_X_STOPPED, &gx, "co");
  scene(s, "X_stopped_calibrating_first", "The same with no earlier calibration", GD_X_STOPPED, &gx, "o");
  scene(s, "X_usb", "MEASURE with a computer on USB (simulator only)", GD_X_USB, NULL, "c");
  scene(s, "X_battery", "A calibration reading on a low battery (simulator only)", GD_X_BATT, NULL, "c");
  scene(s, "X_not_yet", "In this firmware: anything that would measure", GD_X_NIY, NULL, "");
  scene(s, "G0_breadcrumb", "Switch-on after a run that stopped inside a step (simulator only)", GD_G0, NULL, "ck");
  scene(s, "banner_usb", "The banner line, first text forced (simulator only)", GD_G0, NULL, "c1");
  scene(s, "banner_battery", "The banner line, second text forced", GD_I3, NULL, "ci2");
  scene(s, "banner_calibration_old", "The banner line, third text forced", GD_I7, &g_one, "c3");
  g_enter(GD_G0, NULL, "c");
  idle(2);
  g_pick(0, "How to use");
  expect("the help page fits above its keys, and nothing is drawn over anything", U.view == V_HELP && !g_texts_bad("help_guide", 0));
  shot("help_guide");
  fprintf(gk.list, "%s\thelp_guide\tG0 > How to use, or a verdict > What SWR means\n", s);
  g_off_on();
}

// The graph that takes the most drawing memory: two curves, each with as many points as a curve is
// ever drawn with. (Not a picture of its own: it looks like T6_cut.)
static void g_most_points(void)
{
  int used[3], limit[3];
  gx = g_tune;
  gx.trace = g_tr_full[0]; gx.prev = g_tr_full[1]; gx.trace_khz = g_khz_full; gx.trace_n = G_FULL; gx.trace_total = G_FULL;
  gx.ax_lo_khz = g_khz_full[0]; gx.ax_hi_khz = g_khz_full[G_FULL - 1];
  g_enter(GD_T6_CUT, &gx, "c");
  idle(2);
  g_texts_bad("T6_cut, 960 points a curve", 0);
  dt_gfx_usage(used, limit);
  expect("an advice graph of two curves of 960 points draws each with 240, and stays within 90% of the point values", used[1] >= 960 && used[1] <= 1080);
}

//------------------------------------------------------------------------------
// Text checks over everything a screen can be made of at run time (no picture)
//------------------------------------------------------------------------------
static int g_built_bad(const char *name)
{
  dt_build_model();
  dt_screen_build(&M);
  return g_texts_bad(name, 1);
}
static void g_combinations(void)
{
  // (the last four: one frequency under 2 GHz and one above, which a headline shows in MHz and in GHz)
  static const uint32_t heads[][2] = {{915000, 0}, {144000, 430000}, {868000, 915000}, {2440000, 5500000}, {5825000, 5999000}, {1575400, 1999400}, {100000, 999900},
                                      {915000, 2440000}, {1999400, 2000400}, {999900, 5999900}, {433920, 5825000}};
  static const uint16_t swr_set[] = {0, 100, 124, 125, 1000, 9900};   // (0: as the made-up reading has it)
  static const uint16_t swrs[] = {100, 124, 125, 140, 199, 999, 2500};
  char name[96];
  long n = 0, bad = 0;
  g_section("64. Every combination of words and figures a screen can show");
  // The verdict: confidence word x family x headline format x region x second family x every optional line
  for (int conf = 0; conf < 3; conf++) for (int fam = 0; fam < GD_FAMILIES; fam++) for (int fmt = 0; fmt < 3; fmt++)
    for (int region = 0; region < 3; region++) for (int full = 0; full < 2; full++) for (unsigned h = 0; h < sizeof heads / sizeof heads[0]; h++) {
      gx = g_two;
      gx.conf = (uint8_t)conf; gx.family = (uint8_t)fam; gx.head_fmt = (uint8_t)fmt;
      gx.head_khz[0] = heads[h][0]; gx.head_khz[1] = heads[h][1] ? heads[h][1] : 928000;
      gx.also = full ? (uint8_t)((fam + 3) % GD_FAMILIES) : 255;
      gx.swr100 = swrs[(fam + h) % 7]; gx.dip[0].swr100 = gx.swr100;
      if (!full) gx.dip[0].lo_khz = 0;
      if (full) { gx.dip[0].lo_khz = 5123400; gx.dip[0].hi_khz = 5999900; }
      g_enter(GD_I7, &gx, region == 0 ? (full ? "cjhza" : "cj") : region == 1 ? (full ? "chza" : "c") : (full ? "cuhza" : "cu"));
      snprintf(name, sizeof name, "I7 conf %d family %d format %d region %d %s head %u", conf, fam, fmt, region + 1, full ? "every line" : "fewest lines", (unsigned)heads[h][0]);
      n++; bad += g_built_bad(name) != 0;
      if (full && conf == 0) {
        g_enter(GD_I7W, &gx, region == 0 ? "cjz" : region == 1 ? "cz" : "cuz");
        snprintf(name, sizeof name, "I7w family %d format %d region %d head %u", fam, fmt, region + 1, (unsigned)heads[h][0]);
        n++; bad += g_built_bad(name) != 0;
      }
    }
  // Every screen with a figure, with the longest figures it can be given, each optional line on and off
  static const uint32_t targets[] = {915000, 921500, 2440000, 156800, 2999900, 100000};
  for (int step = 0; step < GD_STEPS; step++) for (unsigned t = 0; t < sizeof targets / sizeof targets[0]; t++) for (int v = 0; v < 6; v++)
   for (unsigned sw = 0; sw < sizeof swr_set / sizeof swr_set[0]; sw++) {
    static const char *const conds[6] = {"c", "cbtzaS", "jbelzmoS", "ubgikhry", "cgsv3", "bikz2o"};
    if (!(gd_steps[step].flags & GD_F_DATA) && v > 1 && t) continue;
    if (sw && (!(gd_steps[step].flags & GD_F_DATA) || step < GD_T0 || (v & 1) || t > 1)) continue;   // (every SWR figure of a tuning screen, at each edge of its words)
    gx = step < GD_T0 ? g_two : g_tune;
    if (sw) gx.swr100 = gx.swr_t100 = gx.start_swr100 = gx.best_swr100 = swr_set[sw];
    if (v & 1) {
      gx.dip_khz = 2999900; gx.was_khz = 2888800; gx.start_khz = 1999900; gx.swr100 = 2500; gx.swr_t100 = 2500; gx.start_swr100 = 2500; gx.best_swr100 = 999;
      gx.cut_mm10 = 995; gx.pct10 = 995; gx.total_mm10 = 9995; gx.n_cuts = 99; gx.count = 9; gx.stop_code = GD_STOP_CODES - 1;
      gx.n_dips = 4; gx.dip_sel = 3;
      for (int k = 0; k < 4; k++) gx.dip[k] = (gd_dip_t){(uint32_t)(1234500 + 1555500 * k), (uint32_t)(1222200 + 1555500 * k), (uint32_t)(1255500 + 1555500 * k), 2500, (uint8_t)(k == 3 ? 1 : 0)};
    }
    if (v == 4) { gx.phase = GD_PH_MEASURING; gx.trace_n = 766; }
    if (v == 5) { gx.phase = GD_PH_HANDS_OFF; gx.count = 3; }
    g_enter(step, &gx, conds[v]);
    G.target_khz = targets[t]; G.len_mm = 3000; G.amount_step = 1;
    if (step == GD_T6M) { G.amount = 500; G.amount_step = 5; }
    if (step == GD_T2A) { snprintf(G.pad, sizeof G.pad, "3000.0"); G.pad_err = v ? "Not above 3000 MHz: up there 1 mm moves the dip too far to tune by." : NULL; }
    if (step == GD_C_PART) G.cal_part = (uint8_t)(v % 3);
    for (int sel = 0; sel < (G.v.n_rows ? G.v.n_rows : 1); sel++) {
      G.sel = (uint8_t)sel; G.armed = (uint8_t)((v & 1) && G.v.n_rows && (G.v.row[sel]->flags & GD_R_ARM) ? sel + 1 : 0);
      snprintf(name, sizeof name, "%s target %u, variant %d (%s), SWR %d, row %d", gd_steps[step].name, (unsigned)targets[t], v, conds[v], swr_set[sw], sel + 1);
      n++; bad += g_built_bad(name) != 0;
    }
  }
  printf("       %ld screens built, %ld with a fault\n", n, bad);
  expect("none has a text without a glyph, off the screen, in the row of keys or over another text; each has its legend; each headline is in the title font and at most 284 wide; none uses more than 90% of the drawing memory", bad == 0);
  // The words themselves, whether a screen shows them or not
  int words = 0, too_long = 0;
  for (int step = 0; step < GD_STEPS; step++) {
    const gd_step_t *st = &gd_steps[step];
    const char *all[4] = {st->label, st->head, st->ask, st->body};
    for (int k = 0; k < 4; k++) if (g_banned_in(all[k])) { words++; printf("       %s says \"%s\"\n", st->name, g_banned_in(all[k])); }
    for (const char *p = st->body; p && *p; ) {       // (gd_body() makes a paragraph in 200 bytes)
      size_t len = strcspn(p, "\n");
      if (len > 199) { too_long++; printf("       a paragraph of %s is %d characters long: \"%.40s...\"\n", st->name, (int)len, p); }
      p += len + (p[len] != 0);
    }
    for (int r = 0; r < st->n_rows; r++) if (g_banned_in(st->rows[r].label) || g_banned_in(st->rows[r].note)) { words++; printf("       a row of %s has a banned word\n", st->name); }
  }
  for (int f = 0; f < GD_FAMILIES; f++) if (g_banned_in(gd_families[f].band) || g_banned_in(gd_families[f].use)) words++;
  if (g_banned_in(gd_help_page)) words++;
  expect("no text of the guide has a banned word or a figure of power or voltage", words == 0);
  expect("no paragraph is longer than the 199 characters one is made in", too_long == 0);
  g_off_on();
}

//------------------------------------------------------------------------------
// The headlines and stop codes against LITEVNA64/doc/guide-headlines.md
//------------------------------------------------------------------------------
#define G_HEADS ((int)(sizeof gk.head / sizeof gk.head[0]))
static void g_head_add(const char *id, const char *text)
{
  if (gk.heads >= G_HEADS) { printf("FAILED: G_HEADS is too small\n"); exit(2); }
  snprintf(gk.head[gk.heads].id, sizeof gk.head[0].id, "%s", id);
  snprintf(gk.head[gk.heads++].text, sizeof gk.head[0].text, "%s", text);
}
static void g_headlines(void)
{
  const char *file = "../../LITEVNA64/doc/guide-headlines.md";
  char line[400], b[40];
  int rows = 0, unknown = 0, missing = 0;
  g_section("65. The headlines, headings and stop codes, and the page that explains them");
  // A headline (title font), and the heading (big font) of every screen that states something and
  // asks nothing: a card. Read off the screen as drawn; a heading of two lines is joined by a space.
  for (int step = 0; step < GD_STEPS; step++) {
    const gd_step_t *st = &gd_steps[step];
    if (!st->head && !(st->kind == GD_CARD && st->ask)) continue;
    gx = step < GD_T0 ? g_one : g_tune;
    gx.stop_code = GD_STOP_DEADLINE;
    g_enter(step, &gx, st->skip_when == 'c' ? "" : "c");   // (You will need is passed over on a calibrated unit)
    dt_build_model(); dt_screen_build(&M);
    b[0] = 0;
    if (st->head) {
      for (int i = 0; i < sim.n_txt; i++) if (sim_txt_font[i] == &dt_font_title && sim.txt[i].y < DT_KEYS_Y) snprintf(b, sizeof b, "%s", sim.txt[i].s);
    } else {
      int top = -1;                                   // the topmost line in the big font: the heading, or its first line
      for (int i = 0; i < sim.n_txt; i++) if (sim_txt_font[i] == &dt_font_big && sim.txt[i].x == GD_X && (top < 0 || sim.txt[i].y < sim.txt[top].y)) top = i;
      const char *line = top < 0 ? "" : sim.txt[top].s;
      if (strchr(st->ask, '$')) snprintf(b, sizeof b, "%s", line);
      else if (*line && !strncmp(st->ask, line, strlen(line))) snprintf(b, sizeof b, "%s", st->ask);
      else printf("       %s does not show its heading \"%s\" in the big font\n", st->name, st->ask);
    }
    g_head_add(st->name, b);
  }
  for (int code = 1; code < GD_STOP_CODES; code++) { snprintf(b, sizeof b, "G-%02d", code); g_head_add(code == GD_STOP_CANARY || code == GD_STOP_ASSERT ? "X_guide_stopped" : "X_stopped", b); }
  FILE *f = fopen(file, "r");
  expect("LITEVNA64/doc/guide-headlines.md is there", f != NULL);
  while (f && fgets(line, sizeof line, f)) {
    char id[64], text[64];
    if (sscanf(line, "| `%63[^`]` | `%63[^`]` |", id, text) != 2) continue;
    rows++;
    int found = 0;
    for (int i = 0; i < gk.heads; i++) if (!strcmp(gk.head[i].id, id) && !strcmp(gk.head[i].text, text)) { gk.head[i].in_doc++; found = 1; }
    if (!found) { unknown++; printf("       the page has %s \"%s\", which the guide does not show\n", id, text); }
    const char *meaning = line;
    for (int bars = 0; *meaning && bars < 3; meaning++) bars += *meaning == '|';
    if (strlen(meaning) < 16) { unknown++; printf("       %s \"%s\" has no meaning written next to it\n", id, text); }
  }
  if (f) fclose(f);
  for (int i = 0; i < gk.heads; i++) if (gk.head[i].in_doc != 1) { missing++; printf("       %s \"%s\" is on the page %d times\n", gk.head[i].id, gk.head[i].text, gk.head[i].in_doc); }
  printf("       %d headlines, headings and stop codes in the guide, %d rows on the page\n", gk.heads, rows);
  expect("every headline, every card's heading and every stop code of the guide has one row on the page", missing == 0 && gk.heads > 55);
  expect("and every row of the page is a headline, a heading or a stop code of the guide, with its meaning", unknown == 0 && rows == gk.heads);
  g_off_on();
}

#endif // DT_GUIDE_TEST

//------------------------------------------------------------------------------
static int t_guide(int argc, char **argv)
{
  if (sim.fuzz) {                                     // made-up presses, from a new unit: the guide is the main menu's first row
    section("50. A new unit, with the Antenna Guide", SAVED_ERASED);
    expect_view(V_MENU, M_GUIDE);
    t_fuzz(sim.fuzz, FZ_SEED_JOG, 0);
    t_fuzz(sim.fuzz, FZ_SEED_TAPS, 1);
    int steps = 0;
    for (int s = 0; s < GD_STEPS; s++) steps += gk.fz_seen[s];
    printf("       the presses came to %d of the guide's screens\n", steps);
    expect("the presses went into the guide: to ten or more of its screens", steps >= 10);
    expect("and the guide was never on a screen that shows a measured figure, and held no measurement and no calibration", gk.figures == 0);
    printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
    return sim.fails != 0;
  }
#ifndef DT_GUIDE_TEST
  (void)argc; (void)argv;
  printf("FAILED: built without the guide's test entry (-DDT_GUIDE_TEST): only --fuzz runs\n");
  return 2;
#else
  g_menu();
  g_firmware(0);
  g_firmware(1);
  g_reach();
  g_all_ways(0);
  g_all_ways(1);
  g_counts();
  g_flows(0);
  g_flows(1);
  g_stops();
  g_rules();
  g_tester();

  g_section("63. Every screen, checked and saved for the contact sheets");
  gk.list = fopen("out_lv/guide_sheets.txt", "w");
  if (!gk.list) { printf("  FAIL can't write out_lv/guide_sheets.txt\n"); sim.fails++; gk.list = stderr; }
  fprintf(gk.list, "build\t%s %s\tEvery figure on these screens is made up in the simulator. Nothing was measured.\n", DT_BUILD, DT_BUILD_ID);
  g_home_sheet();
  g_identify_sheet();
  g_identify_outcomes();
  g_tune_sheet();
  g_tune_outcomes();
  g_stops_sheet();
  g_most_points();
  g_edition();
  g_home_calibrated();
  if (gk.list != stderr && fclose(gk.list)) { printf("  FAIL can't finish out_lv/guide_sheets.txt\n"); sim.fails++; }
  static const int limit[3] = {150, 1200, 2020};
  static const char *const what[3] = {"primitives", "point values", "bytes of text"};
  for (int k = 0; k < 3; k++) printf("       most %s: %d of %d (%d%%), on %s\n", what[k], gk.worst[k], limit[k], gk.worst[k] * 100 / limit[k], gk.worst_at[k]);
  { int used[3], lim[3]; dt_gfx_usage(used, lim); expect("the limits are the real ones: 150 primitives, 1,200 point values, 2,020 bytes of text", lim[0] == limit[0] && lim[1] == limit[1] && lim[2] == limit[2]); }
  expect("every screen and variant was drawn, and none uses more than 90% of any of the three", gk.scenes > 120 && gk.worst[0] <= 135 && gk.worst[1] <= 1080 && gk.worst[2] <= 1818);

  g_combinations();
  g_headlines();

  printf("66. Over the whole run\n");
  expect("every press and tap that waited for the unit to read its inputs was read", sim.unseen == 0);
  if (sim.acted_held_s[0]) printf("       first: %s\n", sim.acted_held_s);
  expect("the unit never acted while the jog, as it last read it, was held", sim.acted_held == 0);
  expect("nor before the jog had read released for 19 ms: not on a hold, not on a click, not on a tap", sim.acted_early == 0 && sim.hold_acts > 100);
  expect("LET GO never came up for a press read as held for less than 0.618 s", sim.cue_early == 0);
  expect("the firmware never broke a flash rule, and the guide wrote nothing to flash: only the settings sector, once per new unit",
         sim.flash_bad == 0 && sim.flash_jog == 0);
  expect("nothing was drawn off the panel", sim.lcd_bad == 0);
  expect("no screen said that the jog is pushed, rolled or held to keep going", sim.jog_words == 0);
  if (sim.salt || sim.disturb) printf("       (--salt or --disturb: no picture was saved or compared)\n");
  else sim.fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
  return sim.fails != 0;
#endif
}
