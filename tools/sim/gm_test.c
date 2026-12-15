/*
 * The Antenna Guide's maths on a PC: the harness of vna_modules/dt_guide_math.c
 * (LITEVNA64/doc/antenna-guide-plan.md, section 6, items 2 and 3).
 *
 * It compiles the same dt_guide_math.c the firmware does, and reads the same
 * table of thresholds and bands (dt_guide_tab.h): no figure of the table is
 * written here a second time. tools/sim/check_lv.sh builds and runs it; its
 * flags are written there.
 *
 *   gm_test                 every case; one PASS or FAIL line each, a count,
 *                           and ALL PASSED or FAILED as the last line
 *   gm_test --print-doc     the tables of LITEVNA64/doc/guide-thresholds.md, as
 *                           the table in the source has them
 *   --doc FILE, --names FILE  that document and vna_modules/dt_guide.c, if they
 *                           are not where the script finds them
 *   --seed N                another run of made-up inputs (the default is fixed)
 *   --show                  the dips of every identification case, for a person to read
 *
 * What the cases are made of. Most of the plan's cases (named "identify",
 * "classifier" and "tune", and the "calibration" ones about a step of it or
 * the empty port) are never a trace filled in by hand: each is a thing (a
 * resonator of a given frequency and Q, a whip with its odd modes, a cable, an
 * open, a short, a load), behind a line of a given delay and loss, read
 * through a model of the raw measurement (the unit's own errors with 1.13 ns
 * of line inside it, a step at each frequency where the hardware changes
 * something, noise, a spike, a drift since the calibration) and then through
 * the real correction with three standards that have errors of their own. A
 * close-up takes the stored calibration on a straight line between two grid
 * points, and only where the off-grid self-test passed (plan D3). The other
 * cases (all those named "dip finder", "boundary", "both hold", "reading" and
 * "property", and those of the first kind whose lines give the figures they
 * were handed) hold one rule each to readings made for the purpose, a little
 * to each side of where it tips, or to made-up inputs by the hundred thousand.
 *
 * No case may sit within a rounding step of a threshold: each says how far it
 * is from the ones it depends on, and the list printed at the end gives, for
 * every boundary, the least distance any case keeps.
 *
 * The model is made up on a PC. It shows that the arithmetic does what the
 * plan says for inputs of that kind, and nothing about what the unit measures
 * or about any real antenna. The thresholds it is run against are mostly
 * starting values (guide-thresholds.md says which).
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#include <complex.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "dt_guide_math.h"

// Here, and only here, single and double precision are mixed on purpose: the plan's rules are
// written a second time in double, to hold the single-precision maths to. dt_guide_math.c is a
// unit of its own and is compiled with the warning on.
#pragma GCC diagnostic ignored "-Wdouble-promotion"

typedef float complex cf;
#define PI 3.14159265f
#define D(x) ((double)(x))

// The survey's own grid, as the firmware has it
static const uint32_t grid[] = {
#include "guide_grid.h"
};
#define GRID_N ((int)(sizeof grid / sizeof grid[0]))
#define DEC 8                                   // every 8th point (plan D4: the antenna-off reading)
#define DEC_N ((GRID_N + DEC - 1) / DEC)

//------------------------------------------------------------------------------
// Cases
//------------------------------------------------------------------------------
static int cases, failed, case_fails;
static const char *case_name;
static uint32_t digest = 2166136261u;           // of every figure the made-up inputs gave: the same on any machine that rounds alike

static void begin(const char *name) { case_name = name; case_fails = 0; }
static void end(void)
{
  cases++;
  if (case_fails) failed++;
  printf("%s %s\n", case_fails ? "FAIL" : "PASS", case_name);
}
#define CHECK(cond, ...) do { if (!(cond)) { if (case_fails++ < 8) { printf("  FAIL %s: ", case_name); printf(__VA_ARGS__); printf("\n"); } } } while (0)
static void mix(uint32_t v) { for (int i = 0; i < 4; i++) { digest = (digest ^ (v & 0xFFu)) * 16777619u; v >>= 8; } }
static void mix_f(float f) { uint32_t u; memcpy(&u, &f, 4); mix(u); }

// Made-up numbers: one run of them, from a fixed seed
static uint32_t rng_state = 0x1234ABCDu, seed0 = 0x1234ABCDu;
static uint32_t rnd(void) { rng_state ^= rng_state << 13; rng_state ^= rng_state >> 17; rng_state ^= rng_state << 5; return rng_state; }
static void rnd_seed(uint32_t s) { rng_state = (s ^ seed0) | 1u; for (int i = 0; i < 4; i++) rnd(); }
static float rnd01(void) { return (float)(rnd() >> 8) * (1.0f / 16777216.0f); }
static float rnd_f(float a, float b) { return a + (b - a) * rnd01(); }
static int rnd_i(int a, int b) { return a + (int)(rnd() % (uint32_t)(b - a + 1)); }
static float rnd_gauss(void) { float s = 0; for (int i = 0; i < 12; i++) s += rnd01(); return s - 6.0f; }
static uint32_t hash_of(const char *s) { uint32_t h = 2166136261u; while (*s) h = (h ^ (uint8_t)*s++) * 16777619u; return h; }
// Noise that is the same every time it is asked for: a calibration is stored, and reads the same at every use
static float hash_gauss(uint32_t seed, uint32_t khz, uint32_t which)
{
  uint32_t x = (seed * 2654435761u) ^ (khz * 40503u + which * 977u + 0x9E3779B9u);
  float s = 0;
  if (!x) x = 1;
  for (int i = 0; i < 12; i++) { x ^= x << 13; x ^= x >> 17; x ^= x << 5; s += (float)(x >> 8) * (1.0f / 16777216.0f); }
  return s - 6.0f;
}

// Margins: how near the named cases come to each boundary, in the unit given. A case that comes
// nearer than the least that is asked fails: no case may sit within a rounding step of a threshold.
enum { M_TRACE, M_FREQ, M_STEP, M_SWR, M_RHO, M_RATIO, M_SHARE, M_KINDS };
static const struct { const char *unit; float need; } m_kinds[M_KINDS] = {
  [M_TRACE] = {"0.01 dB", 2}, [M_FREQ] = {"part of the frequency", 1e-4f}, [M_STEP] = {"steps of 1e-5 of the frequency, of 0.001 mm or of 0.001 %", 10},
  [M_SWR] = {"SWR x 100", 2}, [M_RHO] = {"reflection size", 0.002f}, [M_RATIO] = {"part of the limit", 0.005f}, [M_SHARE] = {"points", 2},
};
enum { M_ROWS = 96 };
static struct { const char *what; int kind, hits; float least; } m_rows[M_ROWS];
static int m_count;
static void margin(const char *what, int kind, float distance)
{
  int i = 0;
  if (distance < 0) distance = -distance;
  while (i < m_count && strcmp(m_rows[i].what, what)) i++;
  if (i == m_count) {
    if (m_count == M_ROWS) { printf("  FAIL too many kinds of boundary for the list\n"); case_fails++; return; }
    m_rows[m_count].what = what; m_rows[m_count].kind = kind; m_rows[m_count].least = distance; m_count++;
  }
  m_rows[i].hits++;
  if (distance < m_rows[i].least) m_rows[i].least = distance;
  CHECK(distance >= m_kinds[kind].need, "this case sits %.6g (%s) from the boundary '%s': at least %.6g is asked", D(distance), m_kinds[kind].unit, what, D(m_kinds[kind].need));
}

//------------------------------------------------------------------------------
// The things measured
//------------------------------------------------------------------------------
typedef struct { float mhz, q, r; } res_t;      // a resonator: where, how sharp, and its resistance there
enum { DV_NOTHING, DV_SHORT, DV_LOAD, DV_RES, DV_WHIP, DV_CABLE };
typedef struct {
  int kind;
  int n_res; res_t res[3];                      // DV_RES: resonators side by side (a dual-band antenna has two)
  float whip_mhz, whip_r, whip_grow;            // DV_WHIP: its main dip, the resistance there, how its loss grows with frequency (0: every odd mode alike)
  float cab_ns, cab_db, cab_z, cab_end;         // DV_CABLE: a length of other cable: delay one way, loss one way at 1 GHz, impedance, and the
                                                // resistance on its far end (0: open)
  float load_gamma;                             // DV_LOAD: what still comes back from it
  float line_ns, line_db;                       // a 50 ohm line in front of it: an adapter, or a cable (loss one way at 1 GHz)
  int off;                                      // the thing is unscrewed: the line ends in nothing
} thing_t;

static cf gamma_of_z(cf z) { return (z - 50.0f) / (z + 50.0f); }
static cf gamma_open(float mhz, float pf) { float x = 2 * PI * mhz * 1e6f * pf * 1e-12f * 50.0f; return (1.0f - I * x) / (1.0f + I * x); }
static cf turn(float mhz, float ns) { return cexpf(-I * (4 * PI * mhz * 1e-3f * ns)); }   // there and back through a line that long

static cf dev_gamma(const thing_t *d, float mhz)
{
  cf g;
  if (d->off || d->kind == DV_NOTHING) g = gamma_open(mhz, 0.05f);         // the bare end of a connector: about 0.05 pF
  else if (d->kind == DV_SHORT) g = gamma_of_z(I * (2 * PI * mhz * 1e6f * 0.2e-9f));
  else if (d->kind == DV_LOAD) g = d->load_gamma * cexpf(I * (0.7f + mhz * 0.001f));
  else if (d->kind == DV_RES) {
    cf y = 0;
    for (int i = 0; i < d->n_res; i++) y += 1.0f / (d->res[i].r * (1.0f + I * d->res[i].q * (mhz / d->res[i].mhz - d->res[i].mhz / mhz)));
    g = gamma_of_z(1.0f / y);
  } else if (d->kind == DV_WHIP) {
    // A straight wire is a line open at its far end: 350 ohm coth((a + j b) l), with a quarter
    // wave at its main dip. It dips again at 3, 5, 7 ... times that.
    float zc = 350.0f, x = atanhf(d->whip_r / zc) * powf(mhz / d->whip_mhz, d->whip_grow), y = 0.5f * PI * mhz / d->whip_mhz;
    g = gamma_of_z(zc / ctanhf(x + I * y));
  } else {
    cf gc = turn(mhz, d->cab_ns) * powf(10.0f, -0.1f * d->cab_db * sqrtf(mhz * 1e-3f));
    if (d->cab_end > 0) gc *= (d->cab_end - d->cab_z) / (d->cab_end + d->cab_z);
    g = gamma_of_z(d->cab_z * (1.0f + gc) / (1.0f - gc));
  }
  if (d->line_ns > 0 || d->line_db > 0) g *= turn(mhz, d->line_ns) * powf(10.0f, -0.1f * d->line_db * sqrtf(mhz * 1e-3f));
  return g;
}

// The three parts of the kit, with errors of their own, and which part was in fact screwed on at each step
enum { P_OPEN, P_SHORT, P_LOAD, P_NOTHING };
typedef struct {
  float open_pf, open_ps, short_ps;             // the OPEN's stray capacitance; the length of the OPEN and of the SHORT
  float load_g3;                                // what comes back from the LOAD at 3 GHz (it grows with frequency)
  float load_gamma;                             // ... or a LOAD that is not one: this comes back at every frequency (0: a LOAD)
  int part[3];                                  // at the OPEN, the SHORT and the LOAD step
  float load_rad;                               // ... and its phase at 0 Hz (it turns by 1.2 rad to the GHz)
  uint32_t seed;                                // of the noise of its three readings
  float noise;                                  // of everything read with it: 1 as the model has it, 0 none
  float drift;                                  // between calibrating and measuring each stretch between two hardware steps has moved by this part
  int have_empty; gm_q_t empty[DEC_N];          // the empty-port reading taken with it
  int have_seg; uint8_t seg_ok[GRID_N];         // the off-grid self-test of the SHORT step: may the calibration be taken between point i and the next?
} kit_t;
static const kit_t kit_good = { .open_pf = 0.03f, .open_ps = 15, .short_ps = 15, .load_g3 = 0.02f, .load_rad = 2.1f, .part = { P_OPEN, P_SHORT, P_LOAD }, .seed = 77, .noise = 1 };
// A poorer kit and a unit that has warmed since it was calibrated: OPEN and SHORT of different
// length, a LOAD that sends back 0.05 at 3 GHz, every stretch moved by 0.15 %
static const kit_t kit_harsh = { .open_pf = 0.05f, .open_ps = 22, .short_ps = 18, .load_g3 = 0.05f, .load_rad = 2.1f, .part = { P_OPEN, P_SHORT, P_LOAD }, .seed = 78, .noise = 1, .drift = 0.0015f };

static cf part_gamma(const kit_t *k, int part, float mhz)
{
  if (part == P_OPEN) return gamma_open(mhz, k->open_pf) * turn(mhz, k->open_ps * 1e-3f);
  if (part == P_SHORT) return -turn(mhz, k->short_ps * 1e-3f);
  if (part == P_LOAD) return (k->load_gamma > 0 ? k->load_gamma : k->load_g3 * mhz / 3000.0f) * cexpf(I * (k->load_rad + mhz * 0.0012f));
  return gamma_open(mhz, 0.05f);
}

// The raw measurement: what the unit reads for a reflection g. Its own errors as tools/sim/lv_sim.c
// has them (directivity, source match, a tracking term with 1.13 ns of line), and a step of its
// own at each frequency where the hardware changes something.
static const float hw_edges[7] = { 187.5f, 375, 750, 1500, 2800, 3000, 5300 };
static float hw_line_ns = 1.13f;                // (how far the reading turns with frequency: only the unit knows)
static cf raw_of(float mhz, cf g)
{
  float x = mhz / 3000.0f;
  cf ed = (0.02f + 0.04f * x) * cexpf(I * (-0.4f + 3.0f * x));
  cf es = (0.06f + 0.10f * x) * cexpf(I * (0.8f + 5.0f * x));
  cf er = (0.62f - 0.18f * x) * cexpf(I * (0.9f + 0.3f * x - 2 * PI * mhz * 1e-3f * hw_line_ns));
  cf raw = ed + er * g / (1.0f - es * g);
  for (int i = 0; i < 7; i++) if (mhz >= hw_edges[i]) raw *= (1.0f + (i & 1 ? -0.035f : 0.045f)) * cexpf(I * (0.11f + 0.03f * (float)i));
  return raw;
}
static float noise_sd(float mhz) { return mhz < 3000 ? 2e-4f : 8e-4f; }
static gm_c_t c_of(cf z) { gm_c_t c = { crealf(z), cimagf(z) }; return c; }

// The stored raw reading of one step of the calibration at one frequency
static gm_c_t kit_raw(const kit_t *k, int step, uint32_t khz)
{
  float mhz = (float)khz * 1e-3f, sd = noise_sd(mhz) * k->noise * 0.7f;    // (two captures a point)
  cf raw = raw_of(mhz, part_gamma(k, k->part[step], mhz));
  raw += sd * hash_gauss(k->seed, khz, (uint32_t)step * 2) + I * sd * hash_gauss(k->seed, khz, (uint32_t)step * 2 + 1);
  return c_of(raw);
}
// The raw reading of a thing now: every stretch a little off where it was when the kit was read
static cf raw_now(const kit_t *k, const thing_t *d, uint32_t khz, float times)
{
  float mhz = (float)khz * 1e-3f, sd = noise_sd(mhz) * k->noise;
  cf raw = raw_of(mhz, dev_gamma(d, mhz)) * times;
  int stretch = 0;
  for (int i = 0; i < 7; i++) stretch += mhz >= hw_edges[i];
  if (k->drift > 0) raw *= (1.0f + k->drift * (stretch & 1 ? -1.0f : 1.0f)) * cexpf(I * (k->drift * (stretch & 2 ? -1.0f : 1.0f)));
  return raw + sd * rnd_gauss() + I * sd * rnd_gauss();
}
// One corrected reading of a thing at a grid frequency, through the real correction. times: the raw
// reading is that many times what it should be (1: as it is; a spike is 2.5)
static int read_gamma(const kit_t *k, const thing_t *d, uint32_t khz, float times, gm_c_t *g)
{
  return gm_correct(c_of(raw_now(k, d, khz, times)), kit_raw(k, 0, khz), kit_raw(k, 1, khz), kit_raw(k, 2, khz), g);
}
// The off-grid self-test (plan D2), as it runs during the SHORT sweep: the SHORT read half-way
// between two grid points against the mean of the two
static void kit_self_test(kit_t *k)
{
  if (k->have_seg) return;
  for (int i = 0; i + 1 < GRID_N; i++) {
    float resid;
    uint8_t pass = 0;
    k->seg_ok[i] = gm_offgrid(kit_raw(k, 1, grid[i]), kit_raw(k, 1, grid[i + 1]), kit_raw(k, 1, grid[i] / 2 + grid[i + 1] / 2), kit_raw(k, 0, grid[i]), kit_raw(k, 1, grid[i]), &resid, &pass) == GM_OK && pass;
  }
  k->seg_ok[GRID_N - 1] = 0;
  k->have_seg = 1;
}
// One corrected reading between two grid points, as a close-up takes it (plan D3): with the stored
// readings of the kit on a straight line between the two points. 0: the frequency is outside the
// grid, or in a segment that did not pass the self-test.
static int read_between(const kit_t *k, const thing_t *d, uint32_t khz, gm_c_t *g)
{
  int i = 0;
  gm_c_t cal[3];
  if (khz < grid[0] || khz > grid[GRID_N - 1] || !k->have_seg) return 0;
  while (i + 2 < GRID_N && grid[i + 1] <= khz) i++;
  if (khz == grid[i]) return read_gamma(k, d, khz, 1.0f, g) == GM_OK;
  if (khz == grid[i + 1]) return read_gamma(k, d, khz, 1.0f, g) == GM_OK;
  if (!k->seg_ok[i]) return 0;
  float part = (float)(khz - grid[i]) / (float)(grid[i + 1] - grid[i]);
  for (int step = 0; step < 3; step++) {
    gm_c_t a = kit_raw(k, step, grid[i]), b = kit_raw(k, step, grid[i + 1]);
    cal[step].re = a.re + (b.re - a.re) * part; cal[step].im = a.im + (b.im - a.im) * part;
  }
  return gm_correct(c_of(raw_now(k, d, khz, 1.0f)), cal[0], cal[1], cal[2], g) == GM_OK;
}
// A trace of it: how far down at each point (bias: every point that much more, for the margins),
// and every 8th point as it is
static int read_trace(const kit_t *k, const thing_t *d, const uint32_t *khz, int n, int spike_at, int bias, int16_t *down, gm_q_t *dec)
{
  for (int i = 0; i < n; i++) {
    gm_c_t g;
    gm_reading_t r;
    if (read_gamma(k, d, khz[i], i == spike_at ? 2.5f : 1.0f, &g) != GM_OK || gm_reading(g, GM.z0_ohm, &r) != GM_OK) return 0;
    int v = r.down + bias;
    down[i] = (int16_t)(v < GM_DOWN_MIN ? GM_DOWN_MIN : v > GM_DOWN_MAX ? GM_DOWN_MAX : v);
    if (dec && i % DEC == 0 && gm_q_of(g, &dec[i / DEC]) != GM_OK) return 0;
  }
  return 1;
}
static void kit_empty(kit_t *k)
{
  thing_t nothing = { .kind = DV_NOTHING };
  int16_t down[GRID_N];
  if (k->have_empty) return;
  float drift = k->drift;
  k->drift = 0;                                 // (it is read right after the three parts: nothing has moved yet)
  k->have_empty = read_trace(k, &nothing, grid, GRID_N, -1, 0, down, k->empty);
  k->drift = drift;
}

//------------------------------------------------------------------------------
// What is this antenna, from the thing to the verdict
//------------------------------------------------------------------------------
typedef struct {
  const char *name;
  thing_t dev;
  kit_t *kit;                                   // NULL: the good one
  gm_answers_t ans;                             // adapter, connector, shape, length, region, recal: the rest is measured here
  int take_off;                                 // the reading with only the antenna off has been taken
  int spike_at;                                 // a point whose raw reading is 2.5 times what it should be (0: none)
} idcase_t;
typedef struct {
  int ok;
  int16_t down[GRID_N];
  gm_q_t dec[DEC_N];
  gm_fit_t fit; gm_dips_t dips; gm_levels_t lv; gm_answers_t ans; gm_id_t id;
  int have_v; gm_verdict_t v;
  int closeups, dropped;
  int cmp_alike, cmp_count;                     // the comparison that was used: points alike, points compared
  float short_cos;                              // the direction of the reading below short_top_khz against -1
  int short_each, short_count;                  // ... and how many of those points point within short_cos of -1, each on its own
} idres_t;
static kit_t kit_default;
static int show;                                // --show: the dips of every identify case

// A close-up of a dip: up to 61 points across it, inside the grid. A point in a segment that did
// not pass the self-test is taken at the grid point nearest to it instead (plan D3). Returns how
// many points it has; 0: it could not be read.
static int closeup_trace(kit_t *k, const thing_t *d, const gm_dip_t *dip, int bias, uint32_t *khz, int16_t *down)
{
  float f = (float)dip->khz, half = 0.03f;
  int n = 0;
  if (dip->hi_khz) { float w = 0.75f * (float)(dip->hi_khz - dip->lo_khz) / f + 0.02f; if (w > half) half = w; }
  if (half > 0.15f) half = 0.15f;
  kit_self_test(k);
  for (int i = 0; i < 61; i++) {
    uint32_t at = (uint32_t)(f * (1.0f - half + 2.0f * half * (float)i / 60.0f));
    gm_c_t g;
    gm_reading_t r;
    int j = 0;
    if (at < grid[0]) at = grid[0];
    if (at > grid[GRID_N - 1]) at = grid[GRID_N - 1];
    while (j + 2 < GRID_N && grid[j + 1] <= at) j++;
    if (at != grid[j] && at != grid[j + 1] && !k->seg_ok[j]) at = at - grid[j] < grid[j + 1] - at ? grid[j] : grid[j + 1];
    if (n && at <= khz[n - 1]) continue;
    if (!read_between(k, d, at, &g) || gm_reading(g, GM.z0_ohm, &r) != GM_OK) return 0;
    int v = r.down + bias;
    khz[n] = at;
    down[n++] = (int16_t)(v < GM_DOWN_MIN ? GM_DOWN_MIN : v > GM_DOWN_MAX ? GM_DOWN_MAX : v);
  }
  return n;
}

static void run_identify(const idcase_t *c, int bias, idres_t *r)
{
  kit_t *k = c->kit ? c->kit : &kit_default;
  memset(r, 0, sizeof *r);
  kit_empty(k);
  rnd_seed(hash_of(c->name));
  if (!k->have_empty || !read_trace(k, &c->dev, grid, GRID_N, c->spike_at ? c->spike_at : -1, bias, r->down, r->dec)) return;
  if (gm_cal_fits(r->down, grid, GRID_N, 1, &r->fit) != GM_OK || gm_find_dips(r->down, grid, GRID_N, &r->dips) != GM_OK) return;
  // Close-ups of the four deepest dips that are no echoes; one that a close-up does not show again is dropped
  uint8_t done[GM_DIPS_MAX] = { 0 };
  for (int round = 0; round < 4; round++) {
    int best = -1;
    for (int i = 0; i < r->dips.n; i++) {
      const gm_dip_t *d = &r->dips.dip[i];
      if (done[i] || d->echo_of || (d->flags & GM_DF_EDGE)) continue;
      if (best < 0 || d->depth > r->dips.dip[best].depth) best = i;
    }
    if (best < 0) break;
    uint32_t khz[61];
    int16_t down[61];
    uint8_t confirmed;
    gm_dip_t fine;
    int points = closeup_trace(k, &c->dev, &r->dips.dip[best], bias, khz, down);
    if (points < 5 || gm_closeup(down, khz, points, &r->dips.dip[best], &fine, &confirmed) != GM_OK) return;
    r->closeups++;
    if (confirmed) { r->dips.dip[best] = fine; done[best] = 1; }
    else {
      for (int i = best; i < r->dips.n - 1; i++) { r->dips.dip[i] = r->dips.dip[i + 1]; done[i] = done[i + 1]; }
      r->dips.n--;
      r->dropped++;
    }
    if (gm_retag(&r->dips) != GM_OK) return;
  }
  if (gm_levels(r->down, grid, GRID_N, &r->lv) != GM_OK) return;
  r->ans = c->ans;
  r->ans.whole = 1;
  if (!r->ans.region) r->ans.region = 2;
  uint8_t flag;
  if (gm_short_like(r->dec, DEC_N, grid, DEC, &flag) != GM_OK) return;
  r->ans.short_like = flag;
  if (gm_same_reading(r->dec, k->empty, DEC_N, grid, DEC, &flag) != GM_OK) return;
  r->ans.cmp_empty = flag ? GM_CMP_SAME : GM_CMP_DIFFERENT;
  r->ans.cmp_off = GM_CMP_NONE;
  const gm_q_t *other = k->empty;
  float sum_re = 0, sum_im = 0;
  for (int i = 0; i < DEC_N; i++) if (grid[i * DEC] < (uint32_t)GM.short_top_khz) {
    sum_re += (float)r->dec[i].re; sum_im += (float)r->dec[i].im;
    r->short_count++;
    if (-(float)r->dec[i].re >= GM.short_cos * hypotf((float)r->dec[i].re, (float)r->dec[i].im)) r->short_each++;
  }
  r->short_cos = -sum_re / (hypotf(sum_re, sum_im) + 1e-9f);
  if (c->take_off) {
    thing_t off = c->dev;
    int16_t down[GRID_N];
    gm_q_t dec[DEC_N];
    off.off = 1;
    static gm_q_t dec_off[DEC_N];
    if (!read_trace(k, &off, grid, GRID_N, -1, 0, down, dec) || gm_same_reading(r->dec, dec, DEC_N, grid, DEC, &flag) != GM_OK) return;
    r->ans.cmp_off = flag ? GM_CMP_SAME : GM_CMP_DIFFERENT;
    memcpy(dec_off, dec, sizeof dec_off);
    other = dec_off;
  }
  if (r->ans.adapter == GM_ADAPTER_ON && !c->take_off) other = NULL;       // (with an adapter on, the stored empty port is not used)
  for (int i = 0; other && i < DEC_N; i++) {
    if (grid[i * DEC] >= (uint32_t)GM.same_top_khz) continue;
    r->cmp_count++;
    if (hypotf((float)(r->dec[i].re - other[i].re), (float)(r->dec[i].im - other[i].im)) <= GM.same_diff * GM_Q_ONE) r->cmp_alike++;
  }
  if (gm_identify(&r->fit, &r->dips, &r->lv, &r->ans, &r->id) != GM_OK) return;
  if (show && !bias) {
    printf("    [%s] outcome %d gates %03X; %d dips found, %d kept; spacing %u kHz x %d, scatter %d per mille, depths span %d; comb %d ripple %d; open-like %d/%d absorbs %d per mille; fit bad %d rough %d\n",
           c->name, r->id.outcome, r->id.gates, r->dips.found, r->dips.n, (unsigned)r->dips.spacing_khz, r->dips.spacings, r->dips.spread_pm, r->dips.depth_span, r->dips.comb, r->dips.ripple,
           r->lv.open_lo_pm, r->lv.open_hi_pm, r->lv.absorb_pm, r->fit.bad, r->fit.top_rough);
    for (int i = 0; i < r->dips.n; i++) printf("      dip %2d: %7u kHz (%u-%u) %5d down, stands out %5d, class %d, echo of %d, flags %X\n", i, (unsigned)r->dips.dip[i].khz,
           (unsigned)r->dips.dip[i].lo_khz, (unsigned)r->dips.dip[i].hi_khz, r->dips.dip[i].depth, r->dips.dip[i].prom, r->dips.dip[i].cls, r->dips.dip[i].echo_of, r->dips.dip[i].flags);
  }
  if (r->id.outcome == GM_ID_VERDICT || r->id.outcome == GM_ID_WEAK) {
    if (gm_classify(&r->dips, r->id.best, &r->ans, grid[GRID_N - 1], &r->v) != GM_OK) return;
    r->have_v = 1;
  }
  r->ok = 1;
}

static const char *const id_names[GM_ID_OUTCOMES] = { "CALIBRATE AGAIN", "Check the three parts", "BELOW 100 MHz", "READS AS A SHORT",
  "NO DIP FOUND (asks for the reading with the antenna off)", "NO CONTACT", "NO DIP FOUND", "READS AS A LOAD", "IT IS THE CABLE", "a verdict", "WEAK DIP", "NO CLEAR DIP",
  "A MATCH BUT NO DIP TO NAME" };

static int sp_y(int down);
// The boundaries an outcome and a verdict hang on: how near the case comes to each
static void id_margins(const idres_t *r)
{
  const gm_dips_t *d = &r->dips;
  // The calibration no longer fits: in each zone, the points over 1 against the share that decides
  int zone_n[6] = { 0 }, zone_over[6] = { 0 };
  for (int i = 0; i < GRID_N; i++) {
    int z = (grid[i] >= (uint32_t)GM.zone_1_khz) + (grid[i] >= (uint32_t)GM.zone_2_khz) + (grid[i] >= (uint32_t)GM.zone_3_khz) + (grid[i] >= (uint32_t)GM.zone_4_khz) + (grid[i] >= (uint32_t)GM.split_khz);
    float limit = z == 5 ? GM.over_unity_hi : GM.over_unity_lo;
    zone_n[z]++;
    if (r->down[i] < (int)lroundf(-2000 * log10f(limit))) zone_over[z]++;
  }
  for (int z = 0; z < 6; z++) {
    int need = (zone_n[z] * GM.over_unity_pct + 99) / 100;
    if (need < GM.over_unity_min_points) need = GM.over_unity_min_points;
    margin(z == 5 ? "over_unity_hi, over_unity_pct: the top zone is rough" : "over_unity_lo, over_unity_pct: the calibration no longer fits", M_SHARE, (float)(zone_over[z] - need) + 0.5f);
  }
  if (r->fit.bad) return;
  // Open-like, a short, the same as another reading
  if (!d->found) {
    margin("open_cdb_lo, open_pct_lo: open-like below 3 GHz", M_SHARE, (float)(r->lv.open_lo_pm - GM.open_pct_lo * 10) * (float)r->lv.n_lo / 1000);
    margin("open_cdb_hi, open_pct_hi: open-like from 3 GHz", M_SHARE, (float)(r->lv.open_hi_pm - GM.open_pct_hi * 10) * (float)r->lv.n_hi / 1000);
  }
  if (r->id.gates & GM_G_REFLECTS) {
    margin("short_cos: reads as a short", M_RATIO, (r->short_cos - GM.short_cos) / GM.short_cos);
    margin("short_pct: reads as a short, point by point", M_SHARE, (float)r->short_each - (float)(GM.short_pct * r->short_count) / 100);
    if (!(r->id.gates & GM_G_SHORT) && r->cmp_count) margin("same_diff, same_pct: the same as the reading with the antenna off, or as the empty port", M_SHARE, (float)r->cmp_alike - (float)(GM.same_pct * r->cmp_count) / 100);
  } else if (!(r->id.gates & GM_G_BELOW)) {
    margin("absorb_cdb, absorb_pct: reads as a load", M_SHARE, (float)(r->lv.absorb_pm - GM.absorb_pct * 10) * (float)GRID_N / 1000);
  }
  // The dip a verdict is on: how deep, and how far it stands out
  if (r->have_v) {
    const gm_dip_t *dip = &d->dip[r->id.best];
    int y = sp_y(dip->depth);
    margin("dip_min_cdb: deep enough to be a dip", M_TRACE, (float)(y - GM.dip_min_cdb));
    margin("dip_moderate_cdb: a moderate dip, not a weak one", M_TRACE, (float)(y - GM.dip_moderate_cdb));
    margin("dip_strong_cdb: a strong dip", M_TRACE, (float)(y - GM.dip_strong_cdb));
    margin("dip_prom_cdb: stands out enough to be a dip", M_TRACE, (float)(dip->prom - GM.dip_prom_cdb));
  }
  if (d->base) {
    float base = (float)d->dip[d->base - 1].khz;
    for (int i = d->base; i < d->n; i++) {
      float ratio = (float)d->dip[i].khz / base;
      int k = (int)((ratio - 1.0f) * 0.5f + 0.5f) * 2 + 1;
      if (k >= GM.echo_first) margin("echo_tol: a dip at 3, 5, 7 ... times the lowest strong dip", M_RATIO, (fabsf(ratio - (float)k) / (float)k - GM.echo_tol) / GM.echo_tol);
    }
  }
  if (d->spacings >= 2 && d->spacing_khz) {
    float at = (float)d->first_khz / (float)d->spacing_khz;
    if (d->even) {
      margin("comb_at_below with comb_ratio_tol: the main dip is below 100 MHz", M_RATIO, (fabsf(at - GM.comb_at_below) / GM.comb_at_below - GM.comb_ratio_tol) / GM.comb_ratio_tol);
      margin("comb_at_antenna with comb_ratio_tol: one antenna and its echoes", M_RATIO, (fabsf(at - GM.comb_at_antenna) / GM.comb_at_antenna - GM.comb_ratio_tol) / GM.comb_ratio_tol);
    }
    if (d->ripple) margin("ripple_spacing_khz: the spacing of a cable's dips", M_FREQ, ((float)d->spacing_khz - (float)GM.ripple_spacing_khz) / (float)GM.ripple_spacing_khz);
    // How evenly they are spaced, and how alike in depth: neither figure may sit at its limit
    if (d->spacings + 1 >= GM.comb_min_dips) CHECK(abs((int)d->spread_pm - (int)(GM.even_cv * 1000)) >= 40, "the dips' spacing scatters by %d per mille: too near the limit of %d", d->spread_pm, (int)(GM.even_cv * 1000));
    if (d->even && d->spacings + 1 >= GM.ripple_min_dips) margin("ripple_depth_cdb: how alike in depth evenly spaced dips are", M_TRACE, (float)(d->depth_span - GM.ripple_depth_cdb));
  }
  if (r->have_v) {
    const gm_dip_t *dip = &d->dip[r->id.best];
    float f = (float)dip->khz;
    for (int k = 0; k < GM_FAMILY_COUNT; k++) {
      const gm_family_t *m = &gm_families[k];
      for (int part = 0; part < 2; part++) {
        float lo = (float)(part ? m->lo2 : m->lo), hi = (float)(part ? m->hi2 : m->hi);
        if (hi <= 0) continue;
        float e[7] = { lo, hi, lo * (1 - GM.near_rel), lo * (1 - GM.far_rel), hi * (1 + GM.near_rel), hi * (1 + GM.far_rel), hi * (1 + GM.ground_rel) };
        for (int j = 0; j < 7; j++) {
          if (j == 5 && (m->flags & GM_FF_GROUND)) continue;               // (above such a band 'up to 10 %' gives more than 'within 6 %': that edge decides nothing)
          if (j == 6 && !(m->flags & GM_FF_GROUND)) continue;
          margin("a band's edges with near_rel, far_rel, ground_rel: the dip's centre", M_FREQ, (f - e[j]) / f);
        }
        if (dip->hi_khz) { margin("score_window: a band wholly inside the dip's 2:1 width", M_FREQ, ((float)dip->lo_khz - lo) / f); margin("score_window: a band wholly inside the dip's 2:1 width", M_FREQ, ((float)dip->hi_khz - hi) / f); }
      }
    }
    margin("uhf_lo_khz, uhf_hi_khz: where 70 cm is listed first", M_FREQ, (f - (float)GM.uhf_lo_khz) / f);
    margin("uhf_lo_khz, uhf_hi_khz: where 70 cm is listed first", M_FREQ, (f - (float)GM.uhf_hi_khz) / f);
    margin("split_khz: a dip from 3 GHz up", M_FREQ, (f - (float)GM.split_khz) / f);
  }
}

// Runs a case as it is and with its whole trace 2 counts up and 2 down: the outcome must be the
// one expected all three times. Leaves the run as it is in *r.
static void expect_identify(const idcase_t *c, int outcome, idres_t *r)
{
  static idres_t other;
  run_identify(c, 0, r);
  CHECK(r->ok, "the measurement or the maths refused");
  if (!r->ok) return;
  CHECK(r->id.outcome == outcome, "outcome: %s, expected %s", id_names[r->id.outcome], id_names[outcome]);
  for (int bias = -2; bias <= 2; bias += 4) {
    run_identify(c, bias, &other);
    CHECK(other.ok && other.id.outcome == r->id.outcome, "with the whole trace %+d (0.01 dB) the outcome is another: %s", bias, other.ok ? id_names[other.id.outcome] : "refused");
    if (other.ok && r->have_v && other.have_v)
      CHECK(other.v.n == r->v.n && other.v.conf == r->v.conf && (!r->v.n || other.v.family[0] == r->v.family[0]) && other.v.head == r->v.head,
            "with the whole trace %+d (0.01 dB) the verdict is another", bias);
  }
  margin("every level a trace is held against (open-like, absorbs, over 1, a dip's depth and how far it stands out): the whole trace 2 up and 2 down", M_TRACE, 2);
  id_margins(r);
  mix(r->id.outcome); mix(r->id.gates); mix(r->dips.n);
  for (int i = 0; i < r->dips.n; i++) { mix(r->dips.dip[i].khz); mix((uint32_t)r->dips.dip[i].depth); mix(r->dips.dip[i].echo_of); }
  if (r->have_v) { mix(r->v.conf); mix(r->v.n ? r->v.family[0] : 255u); mix(r->v.head_khz[0]); }
}

static const char *fam_name(int k)
{
#define GM_ROW(band, use, ...) band,
  static const char *const names[GM_FAMILY_COUNT] = { GM_FAMILIES(GM_ROW) };
#undef GM_ROW
  return k >= 0 && k < GM_FAMILY_COUNT ? names[k] : "none";
}
static int fam_at(uint32_t khz)                  // the first row whose band holds it
{
  for (int k = 0; k < GM_FAMILY_COUNT; k++) {
    const gm_family_t *m = &gm_families[k];
    if ((khz >= m->lo && khz <= m->hi) || (m->hi2 && khz >= m->lo2 && khz <= m->hi2)) return k;
  }
  return -1;
}
static thing_t one_res(float mhz, float q, float r) { thing_t d = { .kind = DV_RES, .n_res = 1, .res = { { mhz, q, r } } }; return d; }
static thing_t two_res(float a, float qa, float b, float qb) { thing_t d = { .kind = DV_RES, .n_res = 2, .res = { { a, qa, 50 }, { b, qb, 50 } } }; return d; }
static thing_t whip(float mhz, float grow) { thing_t d = { .kind = DV_WHIP, .whip_mhz = mhz, .whip_r = 36, .whip_grow = grow }; return d; }
static int has_family(const gm_verdict_t *v, int k) { return (v->all >> k) & 1u; }

static idres_t R;                                // (large: not on the stack)

// Single resonances, at the frequencies of the plan's list
static void t_single(void)
{
  static const struct { float mhz, q; int family; const char *name; } list[] = {
    { 433.9f, 12, 6, "identify: one resonance at 433.9 MHz" }, { 868, 10, 11, "identify: one resonance at 868 MHz" },
    { 915, 10, 12, "identify: one resonance at 915 MHz" }, { 1090, 10, 13, "identify: one resonance at 1090 MHz" },
    { 1575.4f, 25, 15, "identify: one resonance at 1575 MHz" }, { 2440, 8, 17, "identify: one resonance at 2440 MHz" },
    { 5500, 8, 19, "identify: one resonance at 5500 MHz" },
  };
  for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++) {
    idcase_t c = { .name = list[i].name, .dev = one_res(list[i].mhz, list[i].q, 50) };
    begin(c.name);
    expect_identify(&c, GM_ID_VERDICT, &R);
    if (R.ok && R.have_v) {
      const gm_dip_t *d = &R.dips.dip[R.id.best];
      // What still comes back from the kit's LOAD moves the bottom of a dip by about that much over Q
      float f = list[i].mhz * 1000, tol = 0.001f + 1.2f * kit_default.load_g3 * list[i].mhz / 3000.0f / list[i].q;
      CHECK(fabsf((float)d->khz - f) <= tol * f, "dip at %u kHz, the resonance is at %.0f (%.2f %% is allowed for this kit and Q)", (unsigned)d->khz, D(f), D(tol * 100));
      CHECK(d->cls == GM_DIP_STRONG && d->lo_khz && d->lo_khz < d->khz && d->khz < d->hi_khz, "a strong dip with a 2:1 width around its centre");
      // A matched resonator of this Q is SWR 2 or better over 0.707 / Q of its frequency
      float width = (float)(d->hi_khz - d->lo_khz) / f, model = 0.7071f / list[i].q;
      CHECK(fabsf(width - model) <= 0.12f * model, "2:1 width %.4f of the frequency, the model's is %.4f", D(width), D(model));
      CHECK(R.v.n && R.v.family[0] == list[i].family, "first family: %s, expected %s", R.v.n ? fam_name(R.v.family[0]) : "none", fam_name(list[i].family));
      CHECK(R.v.head == GM_HEAD_ONE && R.v.head_khz[0] == d->khz, "the headline is the one dip");
      // No answers were given: no clue besides the frequency, so no confidence word (plan D4)
      CHECK(R.v.conf == GM_CONF_NONE, "no confidence word without a clue that is not the frequency (got %d)", R.v.conf);
      CHECK(!(d->flags & GM_DF_HIGH) == (list[i].mhz < 3000), "the mark 'above 3 GHz'");
      CHECK(R.dropped == 0 && R.closeups >= 1, "the close-up confirmed it");
    }
    end();
  }
}

static void t_narrow(void)
{
  // A helical 433 stub: narrow, and a few per cent high off its radio
  idcase_t c = { .name = "identify: narrow 433 helical, Q 60 (must not read as open)", .dev = one_res(436.5f, 60, 45), .ans = { .connector = GM_CONN_PIN_NUT, .shape = GM_SHAPE_COIL } };
  begin(c.name);
  expect_identify(&c, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    CHECK(R.lv.open_lo_pm >= GM.open_pct_lo * 10, "by its share of open-like points alone (%d per mille) it would pass for an open: the dip decides", R.lv.open_lo_pm);
    CHECK(!(R.id.gates & GM_G_REFLECTS), "not open-like");
    CHECK(has_family(&R.v, 6) && has_family(&R.v, 5), "433 MHz and 70 cm are both listed");
    CHECK(R.v.n >= 2 && R.v.conf == GM_CONF_NONE && R.v.total[0] < GM.likely_total, "0.4 %% above its band it is a toss-up between the two (totals %d and %d): no confidence word", R.v.total[0], R.v.total[1]);
  }
  end();
  // The same kind of stub as narrow as the plan's worst case, in its band, its centre between two grid points
  {
    idcase_t h = { .name = "identify: narrow 433 helical, Q 150, centred between two grid points (must not read as open)", .ans = { .connector = GM_CONN_PIN_NUT, .shape = GM_SHAPE_COIL } };
    int i = 0;
    while (grid[i] < 433000) i++;
    float mhz = (float)(grid[i] + grid[i + 1]) * 0.5e-3f;
    h.dev = one_res(mhz, 150, 50);
    begin(h.name);
    expect_identify(&h, GM_ID_VERDICT, &R);
    if (R.ok && R.have_v) {
      const gm_dip_t *d = &R.dips.dip[R.id.best];
      CHECK(mhz > 433.05f && mhz < 434.79f, "the stub is at %.2f MHz, inside the 433 MHz band", D(mhz));
      CHECK(R.lv.open_lo_pm >= GM.open_pct_lo * 10 && !(R.id.gates & GM_G_REFLECTS), "open-like at %d per mille of the points, and still not read as open: the dip decides", R.lv.open_lo_pm);
      CHECK(fabsf((float)d->khz - mhz * 1000) <= 0.0006f * mhz * 1000 && d->depth >= 2000, "the close-up puts it at %u kHz, %d down", (unsigned)d->khz, d->depth);
      CHECK(R.v.n >= 2 && R.v.family[0] == 6 && has_family(&R.v, 5), "first family: %s, with 70 cm listed too", R.v.n ? fam_name(R.v.family[0]) : "none");
    }
    end();
  }
  // The GPS patch, with the dip's centre between two grid points and on one
  for (int on = 0; on < 2; on++) {
    idcase_t g = { .name = on ? "identify: GPS patch, Q 150, centred on a grid point" : "identify: GPS patch, Q 150, centred between two grid points (must not read as open)" };
    int i = 0;
    while (grid[i] < 1575000) i++;
    float mhz = on ? (float)grid[i] * 1e-3f : (float)(grid[i] + grid[i + 1]) * 0.5e-3f;
    g.dev = one_res(mhz, 150, 50);
    begin(g.name);
    run_identify(&g, 0, &R);
    int deepest = 0;
    for (int j = 0; j < GRID_N; j++) if (R.down[j] > R.down[deepest]) deepest = j;
    if (!on) CHECK(R.down[deepest] >= 800 && R.down[deepest] < 1100, "worst placed, the survey reads it %d (0.01 dB) down: the plan says about 9 dB", R.down[deepest]);
    expect_identify(&g, GM_ID_VERDICT, &R);
    if (R.ok && R.have_v) {
      const gm_dip_t *d = &R.dips.dip[R.id.best];
      CHECK(fabsf((float)d->khz - mhz * 1000) <= 0.0006f * mhz * 1000, "the close-up puts it at %u kHz (the patch: %.0f)", (unsigned)d->khz, D(mhz * 1000));
      CHECK(d->depth >= 2000, "the close-up reads its full depth (%d)", d->depth);
      CHECK(R.v.n && R.v.family[0] == 15, "first family: %s", R.v.n ? fam_name(R.v.family[0]) : "none");
      CHECK(R.lv.open_lo_pm >= 970, "(open-like share %d per mille: only the dip keeps it from reading as open)", R.lv.open_lo_pm);
    }
    end();
  }
}

static void t_two_bands(void)
{
  idcase_t c = { .name = "identify: dual-band WiFi, 2.44 and 5.5 GHz", .dev = two_res(2440, 8, 5500, 6), .ans = { .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_STICK, .adapter = GM_ADAPTER_ON } };
  c.dev.line_ns = 0.09f;
  begin(c.name);
  expect_identify(&c, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    CHECK(R.v.head == GM_HEAD_AND && R.v.head_khz[0] > 2400000 && R.v.head_khz[0] < 2484000 && R.v.head_khz[1] > 5300000 && R.v.head_khz[1] < 5700000,
          "the headline is both dips (%u and %u kHz)", (unsigned)R.v.head_khz[0], (unsigned)R.v.head_khz[1]);
    CHECK(R.v.n && (R.v.family[0] == 17 || R.v.family[0] == 19), "first family is WiFi: %s", R.v.n ? fam_name(R.v.family[0]) : "none");
    CHECK(!R.v.no_dip_5g, "'No dip seen from 5 to 6 GHz' is not said");
    CHECK(R.v.conf == GM_CONF_VERY || R.v.conf == GM_CONF_LIKELY, "a hole-and-nut plug and a stick are clues: a confidence word");
    if (R.dips.dip[R.id.best].flags & GM_DF_HIGH) CHECK(R.v.conf != GM_CONF_VERY, "above 3 GHz never more than LIKELY");
  }
  end();
  idcase_t only = { .name = "identify: 2.44 GHz alone says 'No dip seen from 5 to 6 GHz'", .dev = one_res(2440, 8, 50), .ans = { .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_STICK } };
  begin(only.name);
  expect_identify(&only, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    CHECK(R.v.no_dip_5g, "it is said");
    CHECK(R.v.conf == GM_CONF_VERY, "2.4 GHz with a hole-and-nut plug and a stick: VERY LIKELY (got %d, total %d)", R.v.conf, R.v.n ? R.v.total[0] : 0);
    gm_verdict_t v;
    CHECK(gm_classify(&R.dips, R.id.best, &R.ans, 3000000, &v) == GM_OK && !v.no_dip_5g, "... and not of a survey that ended at 3 GHz");
  }
  end();
  idcase_t cell = { .name = "identify: cellular, two broad dips (790 and 2200 MHz)", .dev = two_res(790, 3.5f, 2200, 3), .ans = { .connector = GM_CONN_PIN_NUT, .shape = GM_SHAPE_BLADE } };
  begin(cell.name);
  expect_identify(&cell, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    CHECK(R.v.head == GM_HEAD_AND, "the headline is both dips");
    CHECK(R.v.n && (R.v.family[0] == 10 || R.v.family[0] == 16), "first family is mobile phones: %s", R.v.n ? fam_name(R.v.family[0]) : "none");
    int echoes = 0;
    for (int i = 0; i < R.dips.n; i++) echoes += R.dips.dip[i].echo_of != 0;
    CHECK(!echoes, "the high band is no echo of the low one, though it lies near 3 times it");
  }
  end();
}

static void t_whips(void)
{
  static const struct { float mhz; int family; const char *name; } list[] = {
    { 146, 1, "identify: whip at 146 MHz with its comb" }, { 433.9f, 5, "identify: whip at 433 MHz with its comb" }, { 750, 10, "identify: whip at 750 MHz with its comb" } };
  for (int i = 0; i < 3; i++) {
    idcase_t c = { .name = list[i].name, .dev = whip(list[i].mhz, 0.5f), .ans = { .shape = GM_SHAPE_WHIP } };
    begin(c.name);
    expect_identify(&c, GM_ID_VERDICT, &R);
    if (R.ok && R.have_v) {
      const gm_dip_t *d = &R.dips.dip[R.id.best];
      float f = list[i].mhz * 1000;
      int echoes = 0, untagged = 0;
      CHECK(fabsf((float)d->khz - f) <= 0.004f * f, "the verdict is on the main dip: %u kHz", (unsigned)d->khz);
      CHECK(R.dips.base == R.id.best + 1, "the main dip is the lowest strong dip");
      for (int j = R.id.best + 1; j < R.dips.n; j++) {
        if (R.dips.dip[j].echo_of) echoes++;
        else if (!(R.dips.dip[j].flags & GM_DF_EDGE)) untagged++;
      }
      CHECK(R.dips.n >= 3 && echoes >= 2, "%d dips, %d of them echoes", R.dips.n, echoes);
      // Of a 146 MHz whip the dip at 3 times it is the 70 cm band: the one pair that is no echo
      CHECK(untagged == (i == 0), "%d dips above the main one are not marked as its echoes", untagged);
      CHECK(R.dips.comb == GM_COMB_ANTENNA, "evenly spaced, the lowest at half the spacing: one antenna (comb %d, spacing %u kHz)", R.dips.comb, (unsigned)R.dips.spacing_khz);
      CHECK(!(R.id.gates & GM_G_RIPPLE), "not a cable's ripple");
      CHECK(R.v.n && R.v.family[0] == list[i].family, "first family: %s", R.v.n ? fam_name(R.v.family[0]) : "none");
      if (i == 0) CHECK(R.v.head == GM_HEAD_AND && R.v.head_khz[1] > 420000 && R.v.head_khz[1] < 450000, "146 MHz: the headline is the 2 m and the 70 cm dip");
      else CHECK(R.v.head == GM_HEAD_ONE, "one frequency in the headline");
      // Its dip covers the whole of the 70 cm band and of the 433 MHz band, and a whip is common for both: the two
      // come out level. 70 cm is first by the table's order alone, so there is no confidence word, and 433 MHz is 'could also be'.
      if (i == 1) CHECK(R.v.n >= 2 && R.v.family[1] == 6 && R.v.also == 6 && R.v.total[0] == R.v.total[1] && R.v.total[0] >= GM.likely_total && R.v.conf == GM_CONF_NONE,
                        "433 MHz: 70 cm first, 433 MHz level with it as 'could also be', and no word (totals %d and %d, word %d)", R.v.total[0], R.v.n > 1 ? R.v.total[1] : -1, R.v.conf);
      // The echo of a 750 MHz whip at 2250 MHz lies in the mobile phones' high band: it is narrow, so it stays an echo
      if (i == 2) CHECK(R.dips.n > R.id.best + 1 && R.dips.dip[R.id.best + 1].echo_of && R.dips.dip[R.id.best + 1].khz > 1710000 && R.dips.dip[R.id.best + 1].khz < 2690000 &&
                        R.dips.dip[R.id.best + 1].hi_khz - R.dips.dip[R.id.best + 1].lo_khz < (uint32_t)GM.pair_window_khz * 3 / 4, "750 MHz: its echo at %u kHz is narrow and stays an echo",
                        R.dips.n > R.id.best + 1 ? (unsigned)R.dips.dip[R.id.best + 1].khz : 0);
    }
    end();
  }
  // A whip for 95 MHz: its main dip is out of sight, its echoes are at 285, 475, 665 ...
  idcase_t fm = { .name = "identify: whip at 95 MHz, no main dip in range", .dev = whip(95, 0.3f), .ans = { .shape = GM_SHAPE_WHIP } };
  begin(fm.name);
  expect_identify(&fm, GM_ID_BELOW_100, &R);
  if (R.ok) {
    CHECK(R.dips.comb == GM_COMB_BELOW && labs((long)R.dips.main_khz - 95000) < 3000, "the spacing puts the main dip at %u kHz", (unsigned)R.dips.main_khz);
    CHECK(labs((long)R.id.khz - 285000) < 3000, "the dips are from %u kHz up", (unsigned)R.id.khz);
    CHECK(R.dips.n && (R.dips.dip[0].flags & GM_DF_EDGE), "the slope at 100 MHz is a dip at the edge, and no verdict is made on it");
  }
  end();
}

static void t_no_dip(void)
{
  // A cable and nothing that dips: 2 m of 75 ohm cable with 30 ohm on its far end. (A cable that
  // is open at its far end sends everything back at every frequency and has no ripple at all:
  // that is the case 'a long thin cable' below.)
  idcase_t cable = { .name = "identify: a cable alone, 2 m of 75 ohm cable with a poor end (ripple)", .dev = { .kind = DV_CABLE, .cab_ns = 10, .cab_db = 0.4f, .cab_z = 75, .cab_end = 30 } };
  begin(cable.name);
  expect_identify(&cable, GM_ID_CABLE, &R);
  if (R.ok) {
    CHECK(R.dips.found > GM_DIPS_MAX && R.dips.ripple, "%d dips found, evenly spaced (%u kHz apart)", R.dips.found, (unsigned)R.dips.spacing_khz);
    CHECK(labs((long)R.dips.spacing_khz - 50000) < 1500, "the spacing is the cable's: 1 / (2 x 10 ns) = 50 MHz");
  }
  end();

  idcase_t open = { .name = "identify: nothing on PORT 1 (open)", .dev = { .kind = DV_NOTHING } };
  begin(open.name);
  expect_identify(&open, GM_ID_NO_CONTACT, &R);
  if (R.ok) CHECK((R.id.gates & GM_G_REFLECTS) && R.dips.found == 0 && R.ans.cmp_empty == GM_CMP_SAME, "open-like, no dip candidate, and the same as the stored empty port");
  end();

  // A kit whose LOAD still reflects: a total reflection then reads up to 1.16 at 3 GHz (plan, section 8)
  static kit_t poor;
  poor = kit_good;
  poor.load_g3 = 0.074f;
  poor.load_rad = 0.63f;                                                  // (at 2.9 GHz its fault is all reactance, which is what bends a total reflection most)
  poor.seed = 91;
  poor.have_empty = 0;
  idcase_t open_poor = { .name = "identify: open, kit error to 1.16 at 3 GHz (the pin test, not Calibrate again)", .dev = { .kind = DV_NOTHING, .line_ns = 0.25f }, .kit = &poor, .ans = { .adapter = GM_ADAPTER_ON } };
  begin(open_poor.name);
  // What comes back from this kit's LOAD is 0.074 at 3 GHz. How much that bends a total reflection
  // depends on its phase and on the adapter's length: the worst of both is looked for (adapters
  // from 4 to 8 cm), since the worst is what the limit must stand above.
  int worst = 0;
  float worst_rad = poor.load_rad;
  for (int p = 0; p < 32; p++) {
    poor.load_rad = 0.1f * (float)p;
    for (int k = 0; k <= 40; k++) {
      static int16_t down[GRID_N];
      thing_t t = { .kind = DV_NOTHING, .line_ns = 0.20f + 0.005f * (float)k };
      int low = 0;
      rnd_seed(7);
      if (!read_trace(&poor, &t, grid, GRID_N, -1, 0, down, NULL)) continue;
      for (int i = 0; i < GRID_N; i++) if (grid[i] < 3000000 && down[i] < low) low = down[i];
      if (low < worst) { worst = low; worst_rad = poor.load_rad; open_poor.dev.line_ns = t.line_ns; }
    }
  }
  poor.load_rad = worst_rad;
  poor.have_empty = 0;
  expect_identify(&open_poor, GM_ID_OPEN_ASK, &R);
  if (R.ok) {
    int low = 0, over = 0, top_n = 0;
    for (int i = 0; i < GRID_N; i++) {
      if (grid[i] < 3000000 && R.down[i] < low) low = R.down[i];
      if (grid[i] >= 3000000) { top_n++; if (R.down[i] < -194) over++; }
    }
    CHECK(low <= -110 && low > -150, "below 3 GHz the reflection reads up to %d (0.01 dB) over 1, a size of %.3f: the kit's 1.16, under the limit of %.2f", -low, D(powf(10, (float)-low / 2000)), D(GM.over_unity_lo));
    margin("over_unity_lo: a poor kit on an open, at its worst", M_TRACE, (float)(low + 158));
    CHECK(!R.fit.bad, "the calibration is not called bad for it");
    CHECK(R.fit.top_rough == (over >= (top_n * 3 + 99) / 100), "from 3 GHz up %d of %d points read over the limit there: the top is %smarked rough, which decides nothing", over, top_n, R.fit.top_rough ? "" : "not ");
  }
  end();

  idcase_t ask = { .name = "identify: open behind an adapter, before the reading with the antenna off", .dev = { .kind = DV_NOTHING, .line_ns = 0.09f }, .ans = { .adapter = GM_ADAPTER_ON } };
  begin(ask.name);
  expect_identify(&ask, GM_ID_OPEN_ASK, &R);
  if (R.ok) CHECK(R.ans.cmp_empty == GM_CMP_DIFFERENT, "against the stored empty port it reads different: the adapter is in between, so that comparison is not used");
  end();
  idcase_t same = ask;
  same.name = "identify: open behind an adapter, the same with the antenna off (no contact)";
  same.take_off = 1;
  begin(same.name);
  expect_identify(&same, GM_ID_NO_CONTACT, &R);
  end();
  // Something that does connect and is not tuned: 15 cm of open wire. All comes back, but not as from the bare adapter.
  idcase_t differs = { .name = "identify: connects but is not tuned (all comes back; differs from antenna-off)", .dev = { .kind = DV_CABLE, .cab_ns = 0.5f, .cab_z = 50, .line_ns = 0.09f },
                       .ans = { .adapter = GM_ADAPTER_ON }, .take_off = 1 };
  begin(differs.name);
  expect_identify(&differs, GM_ID_NO_DIP, &R);
  end();
  // What the comparison cannot see, said so that nobody takes it for more: an antenna made for
  // 7.5 GHz is, below 1.5 GHz, 0.04 pF on the end of the adapter. It reads as the bare adapter does.
  idcase_t tiny = { .name = "identify: a tiny antenna tuned for 7.5 GHz reads as NO CONTACT (a limit of the comparison)", .dev = one_res(7500, 12, 50), .ans = { .adapter = GM_ADAPTER_ON }, .take_off = 1 };
  tiny.dev.line_ns = 0.09f;
  begin(tiny.name);
  expect_identify(&tiny, GM_ID_NO_CONTACT, &R);
  end();
  idcase_t left_off = { .name = "identify: a hole-and-nut plug measured without its adapter (no contact, by the stored empty port)", .dev = { .kind = DV_NOTHING }, .ans = { .adapter = GM_ADAPTER_LEFT_OFF, .connector = GM_CONN_HOLE_NUT } };
  begin(left_off.name);
  expect_identify(&left_off, GM_ID_NO_CONTACT, &R);
  end();

  idcase_t sh = { .name = "identify: a short", .dev = { .kind = DV_SHORT } };
  begin(sh.name);
  expect_identify(&sh, GM_ID_SHORT, &R);
  end();
  idcase_t sh2 = { .name = "identify: a short behind an adapter", .dev = { .kind = DV_SHORT, .line_ns = 0.09f }, .ans = { .adapter = GM_ADAPTER_ON } };
  begin(sh2.name);
  expect_identify(&sh2, GM_ID_SHORT, &R);
  end();
  idcase_t load = { .name = "identify: a load", .dev = { .kind = DV_LOAD, .load_gamma = 0.03f } };
  begin(load.name);
  expect_identify(&load, GM_ID_ABSORBS, &R);
  if (R.ok) CHECK(R.lv.absorb_pm > 900, "nearly every point is 10 dB down or more (%d per mille)", R.lv.absorb_pm);
  end();
  // A long thin cable with nothing on its end: 10 dB of loss one way at 1 GHz. No ripple, no dip: it absorbs.
  idcase_t lossy = { .name = "identify: a long thin cable, open at its end (reads as a load)", .dev = { .kind = DV_NOTHING, .line_ns = 15, .line_db = 10 } };
  begin(lossy.name);
  expect_identify(&lossy, GM_ID_ABSORBS, &R);
  end();
  idcase_t shallow = { .name = "identify: a poor match, 3 dB at best (no clear dip)", .dev = one_res(700, 4, 290) };
  begin(shallow.name);
  expect_identify(&shallow, GM_ID_NO_CLEAR_DIP, &R);
  if (R.ok) CHECK(R.id.down > 200 && R.id.down < 400 && labs((long)R.id.khz - 700000) < 60000, "the best spot is %d down near %u kHz", R.id.down, (unsigned)R.id.khz);
  end();
  idcase_t weak = { .name = "identify: a weak dip, 5 dB", .dev = one_res(915, 10, 180) };
  begin(weak.name);
  expect_identify(&weak, GM_ID_WEAK, &R);
  if (R.ok && R.have_v) CHECK(R.v.conf == GM_CONF_NONE && R.dips.dip[R.id.best].cls == GM_DIP_WEAK, "no confidence word for a weak dip");
  end();
}

static void t_spike(void)
{
  // One raw reading 2.5 times what it should be, on an open: at that point more comes back than went out
  idcase_t c = { .name = "identify: a spike on an open (one point never decides)", .dev = { .kind = DV_NOTHING }, .spike_at = 300 };
  begin(c.name);
  expect_identify(&c, GM_ID_NO_CONTACT, &R);
  if (R.ok) {
    CHECK(R.down[300] < -158, "the point reads over the limit (%d)", R.down[300]);
    CHECK(!R.fit.bad, "... and the calibration is not called bad for it");
    gm_c_t g[3];
    thing_t nothing = { .kind = DV_NOTHING };
    uint8_t out = 0;
    const gm_c_t plus = { 1, 0 }, minus = { -1, 0 };                       // (corrected readings: a full reflection reads 1)
    rnd_seed(5);
    for (int i = 0; i < 3; i++) read_gamma(&kit_default, &nothing, grid[299 + i], i == 1 ? 2.5f : 1.0f, &g[i]);
    CHECK(gm_outlier(g[0], g[1], g[2], &plus, &minus, &out) == GM_OK && out, "the three-point test names it an outlier (it is then measured again)");
    read_gamma(&kit_default, &nothing, grid[300], 1.0f, &g[1]);
    CHECK(gm_outlier(g[0], g[1], g[2], &plus, &minus, &out) == GM_OK && !out, "... and not the point as it should read");
  }
  end();
  // The same on a load, where the wrong reading falls down into a "dip" of one point... on an
  // antenna, where a spike beside the real dip must not become a second one
  idcase_t d = { .name = "identify: a spike beside a real dip (the close-up does not show it again)", .dev = one_res(915, 10, 50), .spike_at = 520 };
  begin(d.name);
  run_identify(&d, 0, &R);
  static gm_dips_t coarse;
  int at_spike = 0;
  CHECK(gm_find_dips(R.down, grid, GRID_N, &coarse) == GM_OK, "the survey's dips");
  for (int i = 0; i < coarse.n; i++) if (coarse.dip[i].idx == 520) at_spike = 1;
  expect_identify(&d, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    int still = 0;
    for (int i = 0; i < R.dips.n; i++) if (R.dips.dip[i].idx == 520 || labs((long)R.dips.dip[i].khz - (long)grid[520]) < 3000) still = 1;
    CHECK(!still, "no dip is left at the spike's point");
    CHECK(at_spike ? R.dropped == 1 : R.dropped == 0, "the survey %s the spike for a dip, and %d was dropped after its close-up", at_spike ? "took" : "did not take", R.dropped);
    CHECK(R.v.n && R.v.family[0] == 12 && R.v.head == GM_HEAD_ONE, "the verdict is the real dip's alone");
  }
  end();
}

static void t_cancelled(void)
{
  begin("identify: survey cancelled at point 1 (nothing is concluded)");
  int16_t down[8] = { 0 };
  static gm_dips_t dips, dips0;
  gm_levels_t lv = { 0 }, lv0;
  gm_fit_t fit = { 0, 0, 0 };
  gm_id_t id, id0;
  gm_answers_t ans = { .region = 2, .whole = 0 };
  memset(&dips, 0x5A, sizeof dips);
  dips0 = dips;
  CHECK(gm_find_dips(down, grid, 1, &dips) == GM_E_ARG && !memcmp(&dips, &dips0, sizeof dips), "one point is no trace: the dip finder refuses and leaves its list alone");
  memset(&dips, 0, sizeof dips);
  CHECK(gm_levels(down, grid, 1, &lv) == GM_OK, "(the levels of one point can be had)");
  lv0 = lv;
  memset(&id, 0x5A, sizeof id);
  id0 = id;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_E_NOT_DONE && !memcmp(&id, &id0, sizeof id), "a survey that did not run to its end is refused, the outcome left alone");
  ans.whole = 1;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK, "(the same with the survey whole is taken)");
  (void)lv0;
  end();
}

// Each way of screwing on the wrong part, on the whole grid and on its first 96 points
// The wrong-part check looks below wp_top_khz only: higher up a few centimetres turn a reading round
static void t_wrong_part_top(void)
{
  begin("calibration: what the parts read above 1.5 GHz does not vote on the wrong part");
  enum { N = 100 };
  static uint32_t khz[N], low[N];
  static gm_c_t open[N], sht[N];
  uint8_t verdict = 9;
  int below = 0;
  for (int i = 0; i < N; i++) {
    khz[i] = 1000000 + (uint32_t)i * 20000;                                // 1 to 3 GHz: a quarter of the points below 1.5 GHz
    low[i] = khz[i] / 4;                                                   // the same count of points, all below it
    float turn = 0.004f * (float)i;
    gm_c_t o = { cosf(turn), -sinf(turn) }, s = { -cosf(turn), sinf(turn) };
    open[i] = o;
    sht[i] = khz[i] < 1500000 ? s : o;                                     // below: a pair. Above: the two read alike
    below += khz[i] < 1500000;
  }
  CHECK(below == 25, "%d of the 100 points are below 1.5 GHz", below);
  CHECK(gm_cal_wrong_part(1, open, sht, NULL, khz, N, &verdict) == GM_OK && verdict == GM_PART_OK, "the 25 points below 1.5 GHz are a pair: nothing is wrong (verdict %d)", verdict);
  CHECK(gm_cal_wrong_part(1, open, sht, NULL, low, N, &verdict) == GM_OK && verdict == GM_PART_OPEN_AGAIN, "the same readings with every point below 1.5 GHz: the OPEN again (verdict %d)", verdict);
  margin("wp_top_khz: the wrong-part check's top", M_FREQ, (1500000.0f - 1480000.0f) / 1500000.0f);
  end();
}

static void t_wrong_part(void)
{
  static const struct { int part[3]; int step, verdict; const char *name; } list[] = {
    { { P_OPEN, P_SHORT, P_LOAD }, 1, GM_PART_OK, "calibration: the right parts, after SHORT" },
    { { P_OPEN, P_SHORT, P_LOAD }, 2, GM_PART_OK, "calibration: the right parts, after LOAD" },
    { { P_OPEN, P_OPEN, P_LOAD }, 1, GM_PART_OPEN_AGAIN, "calibration: the OPEN again at the SHORT step" },
    { { P_OPEN, P_NOTHING, P_LOAD }, 1, GM_PART_OPEN_AGAIN, "calibration: nothing at the SHORT step (reads as the OPEN again)" },
    { { P_OPEN, P_LOAD, P_SHORT }, 1, GM_PART_LOAD_HERE, "calibration: the LOAD at the SHORT step" },
    { { P_LOAD, P_SHORT, P_OPEN }, 1, GM_PART_UNCLEAR, "calibration: the LOAD at the OPEN step" },
    { { P_OPEN, P_SHORT, P_OPEN }, 2, GM_PART_OPEN_AGAIN, "calibration: the OPEN again at the LOAD step" },
    { { P_OPEN, P_SHORT, P_NOTHING }, 2, GM_PART_OPEN_AGAIN, "calibration: nothing at the LOAD step (reads as the OPEN again)" },
    { { P_OPEN, P_SHORT, P_SHORT }, 2, GM_PART_SHORT_AGAIN, "calibration: the SHORT again at the LOAD step" },
    // OPEN and SHORT swapped make a pair like any other: this check cannot see it. The empty port does.
    { { P_SHORT, P_OPEN, P_LOAD }, 2, GM_PART_OK, "calibration: OPEN and SHORT swapped passes the wrong-part check (the empty port catches it)" },
  };
  static gm_c_t o[GRID_N], s[GRID_N], l[GRID_N];
  for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++) {
    kit_t k = kit_good;
    uint8_t whole = 99, chunk = 99;
    memcpy(k.part, list[i].part, sizeof k.part);
    begin(list[i].name);
    for (int j = 0; j < GRID_N; j++) { o[j] = kit_raw(&k, 0, grid[j]); s[j] = kit_raw(&k, 1, grid[j]); l[j] = kit_raw(&k, 2, grid[j]); }
    CHECK(gm_cal_wrong_part(list[i].step, o, s, l, grid, GRID_N, &whole) == GM_OK && whole == list[i].verdict, "on the whole grid: %d, expected %d", whole, list[i].verdict);
    CHECK(gm_cal_wrong_part(list[i].step, o, s, l, grid, 96, &chunk) == GM_OK && chunk == list[i].verdict, "on the first chunk of 96 points: %d, expected %d", chunk, list[i].verdict);
    // The votes are far from the half that decides: count them over
    int votes = 0, judged = 0;
    for (int j = 0; j < GRID_N; j++) {
      uint8_t one;
      if (grid[j] >= (uint32_t)GM.wp_top_khz) continue;
      judged++;
      if (gm_cal_wrong_part(list[i].step, o + j, s + j, l + j, grid + j, 1, &one) == GM_OK && one == list[i].verdict) votes++;
    }
    CHECK(votes * 10 >= judged * 9, "%d of the %d points that vote say so, each on its own", votes, judged);
    margin("the wrong-part check: more than half of the points", M_SHARE, (float)(votes - judged / 2));
    end();
  }
}

static void t_empty_port(void)
{
  static const struct { int part[3]; float load_gamma; int verdict; const char *name; } list[] = {
    { { P_OPEN, P_SHORT, P_LOAD }, 0, GM_EMPTY_OK, "calibration: the empty port reads as an open" },
    { { P_SHORT, P_OPEN, P_LOAD }, 0, GM_EMPTY_SWAPPED, "calibration: OPEN and SHORT swapped (the empty port reads close to -1)" },
    { { P_OPEN, P_SHORT, P_LOAD }, 0.5f, GM_EMPTY_LOAD, "calibration: something that is not the LOAD at the LOAD step (the empty port reads far from 1)" },
  };
  for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++) {
    static kit_t k;
    uint8_t v = 99;
    k = kit_good;
    memcpy(k.part, list[i].part, sizeof k.part);
    k.load_gamma = list[i].load_gamma;
    k.seed = 200 + i;
    begin(list[i].name);
    rnd_seed(hash_of(list[i].name));
    kit_empty(&k);
    CHECK(k.have_empty && gm_cal_empty(k.empty, DEC_N, grid, DEC, &v) == GM_OK && v == list[i].verdict, "verdict %d, expected %d", v, list[i].verdict);
    // How far from the limits: the points that point at +1 or -1, and the open-like ones
    int votes = 0, plus = 0, minus = 0, n_lo = 0, open_lo = 0;
    for (int j = 0; j < DEC_N; j++) {
      float re = (float)k.empty[j].re, im = (float)k.empty[j].im, size = sqrtf(re * re + im * im);
      if (grid[j * DEC] < (uint32_t)GM.empty_top_khz) { votes++; if (re >= 0.75f * size) plus++; if (re <= -0.75f * size) minus++; }
      if (grid[j * DEC] < (uint32_t)GM.split_khz) { n_lo++; if (size > 0.80f * GM_Q_ONE) open_lo++; }
    }
    if (list[i].verdict == GM_EMPTY_OK) { CHECK(plus == votes, "every point below 1.5 GHz points at +1, with room to spare"); margin("empty_cos_min: the empty port's direction, more than half of the points", M_SHARE, (float)(plus - votes / 2)); }
    if (list[i].verdict == GM_EMPTY_SWAPPED) { CHECK(minus == votes, "every point below 1.5 GHz points at -1, with room to spare"); margin("empty_cos_min: the empty port's direction, more than half of the points", M_SHARE, (float)(minus - votes / 2)); }
    if (list[i].verdict == GM_EMPTY_LOAD) {
      // In this model it is given away by reading over 1: the wrong LOAD bends everything but the OPEN itself
      int over = 0, need = (n_lo * GM.over_unity_pct + 99) / 100;
      for (int j = 0; j < DEC_N; j++) {
        float re = (float)k.empty[j].re, im = (float)k.empty[j].im;
        if (grid[j * DEC] < (uint32_t)GM.split_khz && sqrtf(re * re + im * im) > (GM.over_unity_lo + 0.01f) * GM_Q_ONE) over++;
      }
      (void)open_lo;
      CHECK(over >= need + 2, "%d of the %d points below 3 GHz read more than %.2f (%d would do)", over, n_lo, D(GM.over_unity_lo + 0.01f), need);
      margin("over_unity_pct: the empty port after a wrong LOAD", M_SHARE, (float)(over - need));
    }
    end();
  }
  // What this check cannot see, said so that nobody takes it for more: a LOAD that still reflects
  // a fifth leaves the empty port reading as an open, because a reading near +1 or -1 does not
  // depend on the LOAD at all.
  begin("calibration: a LOAD that reflects a fifth is NOT caught by the empty port (a limit of the check)");
  static kit_t k;
  uint8_t v = 99;
  k = kit_good;
  k.load_gamma = 0.2f;
  k.seed = 300;
  rnd_seed(1);
  kit_empty(&k);
  CHECK(k.have_empty && gm_cal_empty(k.empty, DEC_N, grid, DEC, &v) == GM_OK && v == GM_EMPTY_OK, "it passes (verdict %d): only the wrong-part check and a later reading can catch it", v);
  end();
}

static void t_classifier(void)
{
  // Two cases for each region. The dip is the same thing each time; only the region setting differs.
  static const struct { float mhz, q; int region, first, second, foreign, head; uint8_t conn, shape; const char *name; } list[] = {
    { 868, 10, 1, 11, 10, 0, GM_HEAD_ONE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: 868 MHz in Region 1" },
    { 915, 10, 1, 12, 10, 1, GM_HEAD_ONE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: 915 MHz in Region 1 (another region's band: one line more)" },
    { 915, 10, 2, 12, 10, 0, GM_HEAD_ONE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: 915 MHz in Region 2" },
    { 868, 10, 2, 11, 10, 1, GM_HEAD_ONE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: 868 MHz in Region 2 (another region's band: one line more)" },
    { 890, 5, 3, 12, 11, 0, GM_HEAD_RANGE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: one dip across 868 and 915 MHz in Region 3 (915 first)" },
    { 890, 5, 1, 11, 12, 0, GM_HEAD_RANGE, GM_CONN_PIN_NUT, GM_SHAPE_STICK, "classifier: one dip across 868 and 915 MHz in Region 1 (868 first)" },
    { 462.6f, 12, 2, 5, 8, 0, GM_HEAD_ONE, GM_CONN_HOLE_THREAD, GM_SHAPE_STUB, "classifier: 462.6 MHz in Region 2 (70 cm first, then GMRS and FRS)" },
    { 446.1f, 12, 1, 5, 7, 0, GM_HEAD_ONE, GM_CONN_HOLE_THREAD, GM_SHAPE_STUB, "classifier: 446.1 MHz in Region 1 (70 cm first, then PMR446)" },
    { 476.9f, 12, 3, 5, 20, 0, GM_HEAD_ONE, GM_CONN_HOLE_THREAD, GM_SHAPE_STUB, "classifier: 477 MHz in Region 3 (70 cm first, then UHF CB)" },
  };
  for (unsigned i = 0; i < sizeof list / sizeof list[0]; i++) {
    idcase_t c = { .name = list[i].name, .dev = one_res(list[i].mhz, list[i].q, 50), .ans = { .region = (uint8_t)list[i].region, .connector = list[i].conn, .shape = list[i].shape } };
    // PMR446 is 200 kHz wide: a dip in its middle is 0.02 % from either edge, which is what the
    // model's noise moves a centre by. This one is read without noise.
    static kit_t quiet;
    if (list[i].first == 5 && list[i].second == 7) { quiet = kit_good; quiet.noise = 0; c.kit = &quiet; }
    begin(c.name);
    expect_identify(&c, GM_ID_VERDICT, &R);
    if (R.ok && R.have_v) {
      CHECK(R.v.n >= 2 && R.v.family[0] == list[i].first, "first family: %s, expected %s", R.v.n ? fam_name(R.v.family[0]) : "none", fam_name(list[i].first));
      CHECK(R.v.n >= 2 && R.v.family[1] == list[i].second, "second: %s, expected %s", R.v.n > 1 ? fam_name(R.v.family[1]) : "none", fam_name(list[i].second));
      CHECK(R.v.foreign == list[i].foreign, "the line for another region's band: %d", R.v.foreign);
      CHECK(R.v.head == list[i].head, "headline form %d", R.v.head);
      if (list[i].head == GM_HEAD_RANGE) CHECK(R.v.head_khz[0] == 868000 && R.v.head_khz[1] == 915000, "the headline is 868 - 915 MHz");
      // "No family disappears when the region changes"
      for (uint8_t region = 1; region <= 3; region++) {
        gm_answers_t a = R.ans;
        gm_verdict_t v;
        a.region = region;
        CHECK(gm_classify(&R.dips, R.id.best, &a, grid[GRID_N - 1], &v) == GM_OK && v.all == R.v.all && v.n == R.v.n, "in Region %d the same families are listed", region);
        for (int j = 0; j < R.v.n; j++) {
          int there = 0;
          for (int m = 0; m < v.n; m++) there |= v.family[m] == R.v.family[j];
          CHECK(there, "%s is still listed in Region %d", fam_name(R.v.family[j]), region);
        }
      }
    }
    end();
  }

  // The confidence word (plan D4), on the 915 MHz dip
  begin("classifier: the confidence word needs a clue that is not the frequency");
  idcase_t c = { .name = "classifier: 915 MHz in Region 2", .dev = one_res(915, 10, 50), .ans = { .region = 2 } };
  run_identify(&c, 0, &R);
  CHECK(R.ok && R.have_v, "the case runs");
  if (R.ok && R.have_v) {
    gm_verdict_t v;
    gm_answers_t a = R.ans;
    CHECK(R.v.conf == GM_CONF_NONE && R.v.total[0] == 60, "no answers: total %d from the measurement alone, and no word although it is above %d", R.v.total[0], (int)GM.likely_total);
    CHECK(R.v.len_matters, "the length could change it: it is asked");
    a.connector = GM_CONN_PIN_NUT;
    CHECK(gm_classify(&R.dips, R.id.best, &a, 6000000, &v) == GM_OK && v.conf == GM_CONF_LIKELY && v.total[0] == 65, "a pin-and-nut plug: LIKELY (total %d)", v.total[0]);
    a.length = 2;
    CHECK(gm_classify(&R.dips, R.id.best, &a, 6000000, &v) == GM_OK && v.conf == GM_CONF_LIKELY && v.total[0] == 80,
          "and a hand long: total %d, but mobile phones are as near (total %d), so still LIKELY", v.total[0], v.n > 1 ? v.total[1] : -1);
    a.shape = GM_SHAPE_STICK;
    CHECK(gm_classify(&R.dips, R.id.best, &a, 6000000, &v) == GM_OK && v.total[0] == 85 && v.also != GM_FAMILY_NONE, "a stick: total %d, and 'Could also be' names the next", v.total[0]);
    a.connector = GM_CONN_HOLE_NUT; a.length = 4; a.shape = GM_SHAPE_DOME;
    CHECK(gm_classify(&R.dips, R.id.best, &a, 6000000, &v) == GM_OK && v.family[0] == 12, "(answers that fit badly do not take the family away)");
  }
  end();
  // 70 cm first, then the region's own radio service (plan D4), whatever the points say
  idcase_t svc = { .name = "classifier: 462.6 MHz in Region 2, a moderate dip on a long whip (70 cm, then GMRS and FRS, though TV has more points)",
                   .dev = one_res(462.6f, 30, 117), .ans = { .region = 2, .shape = GM_SHAPE_WHIP, .length = 4 } };
  begin(svc.name);
  expect_identify(&svc, GM_ID_VERDICT, &R);
  if (R.ok && R.have_v) {
    CHECK(R.dips.dip[R.id.best].cls == GM_DIP_MODERATE && !R.dips.dip[R.id.best].hi_khz, "the dip is a moderate one, with no 2:1 width (%d)", R.dips.dip[R.id.best].depth);
    CHECK(R.v.n >= 3 && R.v.family[0] == 5 && R.v.family[1] == 8 && R.v.family[2] == 9, "the order is 70 cm, GMRS and FRS, TV (%s, %s, %s)",
          R.v.n > 0 ? fam_name(R.v.family[0]) : "none", R.v.n > 1 ? fam_name(R.v.family[1]) : "none", R.v.n > 2 ? fam_name(R.v.family[2]) : "none");
    CHECK(R.v.n >= 3 && R.v.total[2] > R.v.total[1] && R.v.total[1] > R.v.total[0], "by their points alone it would be the other way round (%d, %d, %d)", R.v.total[0], R.v.total[1], R.v.total[2]);
    gm_answers_t a = R.ans;
    gm_verdict_t v;
    a.region = 1;
    CHECK(gm_classify(&R.dips, R.id.best, &a, grid[GRID_N - 1], &v) == GM_OK && v.n >= 3 && v.family[0] == 5 && v.family[1] == 7 && v.family[2] == 9 && v.all == R.v.all,
          "in Region 1 the service is PMR446: it comes second, GMRS takes its place by its points after TV, and all are still listed (%s %d, %s %d, %s %d)",
          fam_name(v.family[0]), v.total[0], v.n > 1 ? fam_name(v.family[1]) : "none", v.total[1], v.n > 2 ? fam_name(v.family[2]) : "none", v.total[2]);
  }
  end();
  begin("classifier: an antenna that needs a ground reads high off its radio: 500 MHz still lists GMRS and FRS");
  idcase_t high = { .name = "classifier: 500 MHz", .dev = one_res(500, 30, 50), .ans = { .region = 2 } };
  run_identify(&high, 0, &R);
  CHECK(R.ok && R.have_v && R.v.n && R.v.family[0] == 9, "first family is TV, whose band it is in (%s)", R.ok && R.have_v && R.v.n ? fam_name(R.v.family[0]) : "none");
  if (R.ok && R.have_v) {
    int at = -1;
    for (int j = 0; j < R.v.n; j++) if (R.v.family[j] == 8) at = j;
    CHECK(at > 0 && R.v.meas[at] == GM.score_ground, "GMRS and FRS, 6.9 %% below it, is listed with %d points (score_ground is %d)", at > 0 ? R.v.meas[at] : -1, (int)GM.score_ground);
    CHECK(!(R.v.all & (1u << 5)), "70 cm, 11 %% below it, is not");
    float f = (float)R.dips.dip[R.id.best].khz;
    margin("ground_rel, far_rel: a ground antenna that reads high", M_FREQ, (f - 467725.0f * (1 + GM.far_rel)) / f);
    margin("ground_rel, far_rel: a ground antenna that reads high", M_FREQ, (467725.0f * (1 + GM.ground_rel) - f) / f);
    margin("ground_rel, far_rel: a ground antenna that reads high", M_FREQ, (f - 450000.0f * (1 + GM.ground_rel)) / f);
  }
  end();
  begin("classifier: a dip in the partner band adds to the score (narrow 2.44 GHz with and without 5.5 GHz)");
  idcase_t narrow = { .name = "classifier: narrow 2.44 GHz", .dev = one_res(2440, 40, 50), .ans = { .region = 2 } };
  idcase_t both = { .name = "classifier: narrow 2.44 GHz and 5.5 GHz", .dev = two_res(2440, 40, 5500, 6), .ans = { .region = 2 } };
  for (int pass = 0; pass < 2; pass++) {
    int at = -1, want = pass ? 55 : 45;
    run_identify(pass ? &both : &narrow, 0, &R);
    for (int j = 0; R.ok && R.have_v && j < R.v.n; j++) if (R.v.family[j] == 17) at = j;
    CHECK(at >= 0 && R.v.meas[at] == want, "%s: %d points for 2.4 GHz, expected %d (the dip is narrower than the band, so its centre counts)", pass ? "with a dip at 5.5 GHz" : "alone", at >= 0 ? R.v.meas[at] : -1, want);
    if (pass && at >= 0) CHECK(R.v.family[0] == 17 || R.v.family[0] == 19, "and WiFi is now first, before mobile phones (%s)", fam_name(R.v.family[0]));
  }
  end();
  begin("classifier: a band made for 75 ohm is never more than LIKELY");
  idcase_t tv = { .name = "classifier: 600 MHz", .dev = one_res(570, 2.2f, 50), .ans = { .region = 1, .connector = GM_CONN_OTHER, .shape = GM_SHAPE_WHIP, .length = 3 } };
  run_identify(&tv, 0, &R);
  CHECK(R.ok && R.have_v && R.v.n && R.v.family[0] == 9, "first family is TV (%s)", R.ok && R.have_v && R.v.n ? fam_name(R.v.family[0]) : "none");
  if (R.ok && R.have_v && R.v.n) {
    int next = R.v.n > 1 ? R.v.total[1] : 0;
    CHECK(R.v.total[0] >= GM.very_total && R.v.total[0] - next >= GM.very_lead && R.v.meas[0] >= GM.very_meas, "by its points (total %d, lead %d, measurement %d) it would be VERY LIKELY", R.v.total[0], R.v.total[0] - next, R.v.meas[0]);
    CHECK(R.v.conf == GM_CONF_LIKELY, "it is LIKELY");
  }
  end();
  begin("classifier: above 3 GHz never more than LIKELY, and a moderate dip counts as a strong one");
  idcase_t hi = { .name = "classifier: 5.5 GHz moderate", .dev = one_res(5500, 8, 125), .ans = { .region = 2, .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_DOME, .length = 1 } };
  run_identify(&hi, 0, &R);
  CHECK(R.ok && R.have_v && R.v.n && R.v.family[0] == 19, "first family is 5 GHz");
  if (R.ok && R.have_v && R.v.n) {
    CHECK(R.dips.dip[R.id.best].cls == GM_DIP_MODERATE && R.v.meas[0] == GM.score_centre, "a moderate dip (%d down) with the measurement score of a strong one: %d", R.dips.dip[R.id.best].depth, R.v.meas[0]);
    static idres_t low;
    idcase_t lo = { .name = "classifier: 2.44 GHz moderate", .dev = one_res(2440, 8, 125), .ans = hi.ans };
    run_identify(&lo, 0, &low);
    CHECK(low.ok && low.have_v && low.v.n && low.v.family[0] == 17 && low.v.meas[0] == GM.score_centre * GM.mult_moderate_pct / 100, "the same dip at 2.44 GHz scores %d: three quarters of it",
          low.ok && low.have_v && low.v.n ? low.v.meas[0] : -1);
    CHECK(R.v.total[0] >= GM.very_total && R.v.conf == GM_CONF_LIKELY, "total %d, and LIKELY", R.v.total[0]);
  }
  end();
  begin("classifier: a dip at no band lists nothing");
  idcase_t none = { .name = "classifier: 1350 MHz", .dev = one_res(1400, 12, 50), .ans = { .region = 2, .connector = GM_CONN_PIN_NUT } };
  run_identify(&none, 0, &R);
  CHECK(R.ok && R.have_v && R.id.outcome == GM_ID_VERDICT && R.v.n == 0 && R.v.conf == GM_CONF_NONE && R.v.also == GM_FAMILY_NONE && R.v.head == GM_HEAD_ONE, "a verdict on the frequency alone");
  end();
}

//------------------------------------------------------------------------------
// Tune an antenna, from the wire to the advice
//------------------------------------------------------------------------------
static const char *const t_names[GM_T_OUTCOMES] = { "CALIBRATE AGAIN", "ALL THE WAY IN", "NO DIP FOUND", "NOT STEADY", "FAR TOO LONG", "TOO LONG TO SEE", "WRONG WAY", "DID NOT MOVE",
  "FAR OFF TARGET", "ON FREQUENCY", "ON TARGET", "RIGHT LENGTH", "TOO SHORT", "LENGTHEN", "GOOD ENOUGH", "CLOSE AS IT GETS", "NOT QUIET (no cut amount)", "SHORTEN", "CUT", "EACH LEG" };

// THE ORDER as the plan has it (D7), written here a second time on purpose, in double precision
// and from the plan's sentences, not from the code: what gm_tune_decide() says is held to this
// for every made-up input. *near: how close the input comes to any boundary, 1 being the least
// that single and double precision can be trusted to agree on.
enum { SP_CMP = 40 };
typedef struct { int outcome, cut10, pct10, drop, mult, n; double near, est; const char *what[SP_CMP]; double dist[SP_CMP]; } spec_t;
// a < b, and how far from tipping that is, in steps of `scale`
static int sp_lt(spec_t *s, const char *what, double a, double b, double scale)
{
  double m = fabs(a - b) / scale;
  if (m < s->near) s->near = m;
  if (s->n < SP_CMP) { s->what[s->n] = what; s->dist[s->n] = m; s->n++; }
  return a < b;
}
static double sp_rho(int down) { return pow(10.0, -(double)down / 2000.0); }
static int sp_y(int down) { return down > GM.dip_cap_cdb ? GM.dip_cap_cdb : down; }
static void spec_tune(const gm_tune_in_t *in, spec_t *s)
{
  double T = in->target_khz, wire = (double)GM.wire_mm_mhz * 1000.0;
  int slide = in->kind == GM_KIND_SLIDE, loaded = in->coil && !slide;
  s->near = 1e9; s->cut10 = s->pct10 = s->drop = s->mult = s->n = 0; s->est = 0;
  if (!in->cal_ok) { s->outcome = GM_T_ROUGH; return; }
  if (slide && in->first && sp_lt(s, "find_lo against tune_lo_khz: ALL THE WAY IN", (double)GM.find_lo * T, GM.tune_lo_khz, 1e-5 * T)) { s->outcome = GM_T_PUSH_IN; return; }
  if (!in->have_dip) { s->outcome = GM_T_NO_DIP; return; }
  if (!in->have_dip2) { s->outcome = GM_T_NOT_STEADY; return; }            // the second reading did not show the dip again
  double Dk = (double)(in->dip.khz / 2 + in->dip2.khz / 2 + (in->dip.khz & in->dip2.khz & 1u));
  // NOT STEADY: two readings differ by more than max(0.3 %, 5 % of the 2:1 width), or by 0.03 in size
  double apart = fabs((double)in->dip.khz - (double)in->dip2.khz), tol2 = (double)GM.tol_read * ((double)in->dip.khz + (double)in->dip2.khz) / 2;
  double width = (double)GM.steady_width * ((double)in->dip.hi_khz - (double)in->dip.lo_khz);
  if (width > tol2) tol2 = width;
  int unsteady = sp_lt(s, "tol_read, steady_width: NOT STEADY, by frequency", tol2, apart, 1e-5 * Dk) | sp_lt(s, "steady_rho: NOT STEADY, by size (steps of 0.0001)", GM.steady_rho, fabs(sp_rho(in->dip.depth) - sp_rho(in->dip2.depth)), 1e-4);
  if (unsteady) { s->outcome = GM_T_NOT_STEADY; return; }
  // Third mode, or TOO LONG TO SEE
  if (in->low_khz && (sp_y(in->low_down) >= GM.third_abs_cdb || sp_y(in->low_down) >= sp_y(in->dip.depth) - GM.third_rel_cdb)) {
    double ratio = Dk / (double)in->low_khz;
    int third = in->target_khz >= (uint32_t)GM.third_min_khz && !sp_lt(s, "echo_tol at third_mult: third mode", (double)GM.echo_tol * GM.third_mult, fabs(ratio - GM.third_mult), 1e-5 * ratio);
    int fifth = in->target_khz >= (uint32_t)GM.fifth_min_khz && !sp_lt(s, "echo_tol at fifth_mult: fifth mode", (double)GM.echo_tol * GM.fifth_mult, fabs(ratio - GM.fifth_mult), 1e-5 * ratio);
    if (third || fifth) { s->outcome = GM_T_THIRD; s->mult = third ? GM.third_mult : GM.fifth_mult; return; }
    // (a dip at 3/5 of the one followed, where a fifth of it would be below 100 MHz: the 3/4-wave mode under a 5/4-wave one)
    if (sp_lt(s, "fifth_mult times tune_lo_khz: the main dip of a 5/4-wave mode would be out of sight", Dk, (double)GM.fifth_mult * GM.tune_lo_khz, 1e-5 * Dk) &&
        !sp_lt(s, "echo_tol at mode_ratio: TOO LONG TO SEE, by the dip further down", (double)GM.echo_tol * (double)GM.mode_ratio, fabs(ratio - (double)GM.mode_ratio), 1e-5 * ratio)) { s->outcome = GM_T_TOO_LONG; return; }
  }
  // (the next dip up is tested for every target below 300 MHz, and whenever a third of the dip followed is below 100 MHz)
  if (in->next_khz && (in->target_khz < (uint32_t)GM.third_min_khz || sp_lt(s, "third_mult times tune_lo_khz: the main dip of a 3/4-wave mode would be out of sight", Dk, (double)GM.third_mult * GM.tune_lo_khz, 1e-5 * Dk))) {
    double ratio = (double)in->next_khz / Dk;
    if (!sp_lt(s, "echo_tol at mode_ratio: TOO LONG TO SEE", (double)GM.echo_tol * (double)GM.mode_ratio, fabs(ratio - (double)GM.mode_ratio), 1e-5 * ratio)) { s->outcome = GM_T_TOO_LONG; return; }
  }
  // After a confirmed cut: WRONG WAY, DID NOT MOVE, or moved more than a cut can
  double cut_sum = 0, cs = 0, cc = 0;
  for (int i = 0; i < in->n_cuts; i++) {
    double was = in->was_khz[i], cut = in->cut_mm10[i] / 10.0, now = i + 1 < in->n_cuts ? (double)in->was_khz[i + 1] : Dk;
    double before = loaded ? (double)in->len_mm - cut_sum : wire / was;
    cut_sum += cut;
    cs += cut_sum * ((now - (double)in->was_khz[0]) / now);   // (how much shorter its period is than before the first cut, as a part of that)
    cc += cut_sum * cut_sum;
    if (i + 1 == in->n_cuts) {
      double moved = Dk - was, predicted = was * cut / (before - cut), read = (double)GM.tol_read * was;
      double least = (double)(loaded ? GM.plaus_lo_loaded : GM.plaus_lo_plain) * predicted;
      if (sp_lt(s, "tol_read: WRONG WAY", moved, -read, 1e-5 * was)) { s->outcome = GM_T_WRONG_WAY; return; }
      if (!sp_lt(s, "plaus_lo against tol_read: a cut large enough to judge", least, read, 1e-5 * was) && sp_lt(s, "plaus_lo_plain, plaus_lo_loaded: DID NOT MOVE", moved, least, 1e-5 * was)) { s->outcome = GM_T_NO_MOVE; return; }
      if (sp_lt(s, "plaus_hi: moved more than a cut can", read, moved - (double)GM.plaus_hi * predicted, 1e-5 * was)) { s->outcome = GM_T_NOT_STEADY; s->drop = 1; return; }
    }
  }
  if (sp_lt(s, "far_off: FAR OFF TARGET", Dk, T * (1.0 - (double)GM.far_off), 1e-5 * T)) { s->outcome = GM_T_FAR_OFF; return; }
  double tol = (double)GM.tol_read * T;
  int above = sp_lt(s, "tol_read: TOO SHORT", tol, Dk - T, 1e-5 * T), on = !above && !sp_lt(s, "tol_read: on frequency", tol, T - Dk, 1e-5 * T), below = !above && !on;
  // What is left to take off, and the antenna's own figure once it has earned its place
  int learned = 0;
  double est = 0, k_own = in->n_cuts ? cs / cc : 0;
  if (in->n_cuts) learned = !sp_lt(s, "the antenna's own figure is above nothing", k_own, 1e-9, 1e-4 * fabs(k_own) + 1e-9) && !sp_lt(s, "learn_shift_x: the dip has moved enough to learn from", Dk - (double)in->was_khz[0], GM.learn_shift_x * (double)GM.tol_read * Dk, 1e-5 * Dk) &&
                            !sp_lt(s, "learn_cut_x: enough was cut to learn from", cut_sum * 10.0, (double)(GM.learn_cut_x * GM.tol_cut_mm10), 1e-3);
  if (Dk < T) {
    double own = learned ? (double)in->was_khz[0] * (T - Dk) / (Dk * T) / k_own : 0;
    if (loaded) {
      est = ((double)in->len_mm - cut_sum) * (T - Dk) / T;
      if (learned) { double most = est / (double)GM.plaus_lo_loaded; est = own < most ? own : most; }   // (the smaller of two: nothing tips where they meet)
    } else {
      est = wire / Dk - wire / T;
      if (learned && own < est) est = own;
    }
  }
  s->est = below && !slide ? est : 0;
  int step = in->target_khz < (uint32_t)GM.min_step_khz ? GM.min_step_lo_mm10 : GM.min_step_hi_mm10;
  double pct = (T - Dk) / T * 1000.0;
  int small = below && (slide ? sp_lt(s, "slide_min_pct10: the smallest slide", pct, GM.slide_min_pct10, 1e-2) : sp_lt(s, "min_step_lo_mm10, min_step_hi_mm10: the next cut is under the smallest step", est * 10.0, step, 1e-2));
  int swr_good = in->swr_t100 <= GM.swr_good_x100, swr_high = in->swr_t100 > GM.swr_ok_x100;
  if (in->cable) { if (on || small) { s->outcome = GM_T_ON_FREQ; return; } }
  else {
    if (swr_good) { s->outcome = GM_T_ON_TARGET; return; }
    if (on && swr_high) { s->outcome = GM_T_RIGHT_LEN; return; }
  }
  if (above) {
    if (!slide) { s->outcome = GM_T_TOO_SHORT; return; }
    double up = (Dk - T) / T * 1000.0;
    int p = (int)floor(up / GM.slide_round_pct10) * GM.slide_round_pct10;
    sp_lt(s, "slide_round_pct10: rounding a slide", up, (double)(p + GM.slide_round_pct10), 1e-2); sp_lt(s, "slide_round_pct10: rounding a slide", up, (double)p, 1e-2);
    s->outcome = GM_T_LENGTHEN;
    s->pct10 = p < GM.slide_min_pct10 ? GM.slide_min_pct10 : p;
    return;
  }
  if (on) { s->outcome = GM_T_GOOD; return; }
  if (small) { s->outcome = swr_high ? GM_T_CLOSE : GM_T_GOOD; return; }
  if (!slide && in->touch == GM_TOUCH_NOT_QUIET) { s->outcome = GM_T_NOT_QUIET; return; }
  if (slide) {
    int p = (int)floor(pct / GM.slide_round_pct10) * GM.slide_round_pct10;
    sp_lt(s, "slide_round_pct10: rounding a slide", pct, (double)(p + GM.slide_round_pct10), 1e-2); sp_lt(s, "slide_round_pct10: rounding a slide", pct, (double)p, 1e-2);
    s->outcome = GM_T_SHORTEN;
    s->pct10 = p;
    return;
  }
  // The advice: 60 % of what is reckoned (80 % once a plain wire's own figure is learned), rounded down to 0.5 mm, never less than the smallest step
  double part = (double)(learned && !loaded ? GM.cut_learned : GM.cut_first) * est * 10.0;
  int cut = (int)floor(part / GM.cut_round_mm10) * GM.cut_round_mm10;
  sp_lt(s, "cut_first, cut_learned, cut_round_mm10: rounding the cut", part, (double)(cut + GM.cut_round_mm10), 1e-2); sp_lt(s, "cut_first, cut_learned, cut_round_mm10: rounding the cut", part, (double)cut, 1e-2);
  s->outcome = in->kind == GM_KIND_LEGS ? GM_T_LEGS : GM_T_CUT;
  s->cut10 = cut < step ? step : cut;
}

// A wire being tuned
typedef struct {
  int kind, coil;
  float len_mm;                                 // its length now
  float mm_mhz;                                 // plain: its main dip is at this / length (the plan reckons with 71250)
  float ref_mhz, ref_mm, grow;                  // with a coil: at ref_mm it dips at ref_mhz, and that goes up with (ref_mm / length) to the power grow
  float l0_mm;                                  // ... or, if this is not 0, with (ref_mm + l0_mm) / (length + l0_mm): a coil worth that much wire
  float r_ohm;                                  // its resistance at the dip
  float cable_ns, cable_db;
  float drift;                                  // between the two readings it moves by this part
  int cable, touch;
} wire_t;
typedef struct { int n; uint16_t cut_mm10[GM_CUTS_MAX]; uint32_t was_khz[GM_CUTS_MAX]; } hist_t;
static float wire_mhz(const wire_t *w)
{
  if (!w->coil) return w->mm_mhz / w->len_mm;
  return w->l0_mm > 0 ? w->ref_mhz * (w->ref_mm + w->l0_mm) / (w->len_mm + w->l0_mm) : w->ref_mhz * powf(w->ref_mm / w->len_mm, w->grow);
}
static thing_t wire_dev(const wire_t *w, float drift)
{
  thing_t d = { .kind = DV_WHIP, .whip_mhz = wire_mhz(w) * (1 + drift), .whip_r = w->r_ohm > 0 ? w->r_ohm : 36, .whip_grow = 0.3f, .line_ns = w->cable_ns, .line_db = w->cable_db };
  return d;
}

// One MEASURE of the tune flow: the find sweep with its look further down, two close-ups, the decision
static int tune_round(const wire_t *w, uint32_t target_khz, const hist_t *h, int first, gm_tune_in_t *in, gm_tune_out_t *out)
{
  static int16_t down[GRID_N];
  static gm_dips_t dips;
  gm_window_t win;
  thing_t d = wire_dev(w, 0), d2 = wire_dev(w, w->drift);
  memset(in, 0, sizeof *in);
  in->done = 1; in->kind = (uint8_t)w->kind; in->coil = (uint8_t)w->coil; in->cable = (uint8_t)w->cable; in->cal_ok = 1; in->first = (uint8_t)first;
  in->touch = (uint8_t)w->touch; in->target_khz = target_khz; in->swr_t100 = 9999;
  in->len_mm = (uint16_t)(w->coil ? w->ref_mm + 0.5f : 0);
  in->n_cuts = (uint8_t)h->n;
  memcpy(in->cut_mm10, h->cut_mm10, sizeof in->cut_mm10);
  memcpy(in->was_khz, h->was_khz, sizeof in->was_khz);
  if (gm_tune_window(target_khz, &win) != GM_OK) return 0;
  // The points of the grid from where the look further down ends to the top of the find window.
  // Where a third of a dip in the window would be below the trace, the next dip up must be in
  // sight as well: the window says how far up that is.
  uint32_t top = win.up_khz;
  int a = 0, b = GRID_N - 1;
  while (grid[a] < win.down_khz) a++;
  while (grid[b] > top) b--;
  int n = b - a + 1;
  if (n < 5 || !read_trace(&kit_default, &d, grid + a, n, -1, 0, down, NULL)) return 0;
  if (gm_find_dips(down, grid + a, n, &dips) != GM_OK) return 0;
  // The dip followed: the deepest inside the find window
  int at = -1;
  for (int i = 0; i < dips.n; i++) {
    const gm_dip_t *p = &dips.dip[i];
    if ((p->flags & GM_DF_EDGE) || p->khz < win.lo_khz || p->khz > win.hi_khz) continue;
    if (at < 0 || p->depth > dips.dip[at].depth) at = i;
  }
  if (grid[a] <= target_khz && target_khz <= grid[b]) gm_swr_at(down, grid + a, n, target_khz, &in->swr_t100);
  if (at >= 0) {
    uint32_t khz[61];
    int16_t close[61];
    uint8_t ok1 = 0;
    int points = closeup_trace(&kit_default, &d, &dips.dip[at], 0, khz, close);
    if (points < 5 || gm_closeup(close, khz, points, &dips.dip[at], &in->dip, &ok1) != GM_OK) return 0;
    in->have_dip = ok1;
    // The second reading: the same close-up once more, and the dip in it, wherever it is by now
    points = closeup_trace(&kit_default, &d2, &dips.dip[at], 0, khz, close);
    if (points < 5 || gm_trace_dip(close, khz, points, &in->dip2, &in->have_dip2) != GM_OK) return 0;
    // The dip further down that lies nearest a third or a fifth of it, and the next one up
    float best = 1e9f;
    for (int i = 0; i < at; i++) {
      float ratio = (float)dips.dip[at].khz / (float)dips.dip[i].khz, off3 = fabsf(ratio - 3) / 3, off5 = fabsf(ratio - 5) / 5, off = off3 < off5 ? off3 : off5;
      float off53 = fabsf(ratio - GM.mode_ratio) / GM.mode_ratio;
      if (dips.dip[i].flags & GM_DF_EDGE) continue;
      if (dips.dip[at].khz < (uint32_t)(GM.fifth_mult * GM.tune_lo_khz) && off53 < off) off = off53;
      if (off < best) { best = off; in->low_khz = dips.dip[i].khz; in->low_down = dips.dip[i].depth; }
    }
    for (int i = at + 1; i < dips.n && !in->next_khz; i++) if (!(dips.dip[i].flags & GM_DF_EDGE)) in->next_khz = dips.dip[i].khz;
  }
  return gm_tune_decide(in, out) == GM_OK;
}

// The margins of a tuning case, from the plan's order written in double precision
static void tune_margins(const gm_tune_in_t *in, const gm_tune_out_t *out)
{
  spec_t s;
  spec_tune(in, &s);
  CHECK(s.outcome == out->outcome, "the plan's order, written a second time, gives %s; the maths gives %s", t_names[s.outcome], t_names[out->outcome]);
  CHECK(s.cut10 == out->cut_mm10 && s.pct10 == out->pct10 && s.drop == out->drop && s.mult == out->mult, "... and %d (0.1 mm) / %d (0.1 %%), against %d / %d", s.cut10, s.pct10, out->cut_mm10, out->pct10);
  // near is in units of 1e-5 of a frequency (or 0.001 mm, or 1e-4 in size): at least 20 of them are asked of a named case
  for (int i = 0; i < s.n; i++) margin(s.what[i], M_STEP, (float)(s.dist[i] > 1e6 ? 1e6 : s.dist[i]));
  margin("swr_good_x100: SWR at the target (ON TARGET)", M_SWR, (float)(in->swr_t100 - GM.swr_good_x100) + 0.5f);
  margin("swr_ok_x100: SWR at the target (RIGHT LENGTH, CLOSE AS IT GETS)", M_SWR, (float)(in->swr_t100 - GM.swr_ok_x100) + 0.5f);
  mix(out->outcome); mix(out->cut_mm10); mix(out->pct10); mix(out->dip_khz); mix_f(out->est_mm);
}
static int expect_tune(const wire_t *w, uint32_t target, const hist_t *h, int first, int outcome, gm_tune_in_t *in, gm_tune_out_t *out)
{
  rnd_seed(hash_of(case_name) + (uint32_t)h->n);
  int ok = tune_round(w, target, h, first, in, out);
  CHECK(ok, "the measurement or the maths refused");
  if (!ok) return 0;
  CHECK(out->outcome == outcome, "outcome %s, expected %s (dip %u kHz, SWR at the target %d, reckoned %.2f mm)", t_names[out->outcome], t_names[outcome], (unsigned)out->dip_khz, in->swr_t100, D(out->est_mm));
  tune_margins(in, out);
  return out->outcome == outcome;
}
static wire_t plain_wire(float dip_mhz) { wire_t w = { .kind = GM_KIND_CUT, .mm_mhz = 71250, .len_mm = 71250 / dip_mhz }; return w; }
static const hist_t no_cuts = { 0, { 0 }, { 0 } };

static void t_tune_cuts(void)
{
  gm_tune_in_t in;
  gm_tune_out_t out;
  float mm = 0;
  begin("tune: what is reckoned for a coil, and that the decision reckons the same");
  {
    gm_tune_in_t t = { .done = 1, .kind = GM_KIND_CUT, .coil = 1, .cal_ok = 1, .first = 1, .have_dip = 1, .have_dip2 = 1, .len_mm = 100, .target_khz = 1000000, .swr_t100 = 300 };
    gm_tune_out_t o;
    t.dip.khz = t.dip2.khz = 800000; t.dip.depth = t.dip2.depth = 1500; t.dip.lo_khz = t.dip2.lo_khz = 790000; t.dip.hi_khz = t.dip2.hi_khz = 810000;
    CHECK(gm_cut_loaded(800000, 1000000, 100, &mm) == GM_OK && mm == 20.0f, "100 mm at 800 MHz for 1000 MHz: (1000 - 800) / 1000 of it, %.3f mm", D(mm));
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_CUT && o.est_mm == mm && o.cut_mm10 == 120, "the decision reckons the same %.3f mm and advises %d.%d mm", D(o.est_mm), o.cut_mm10 / 10, o.cut_mm10 % 10);
    t.coil = 0; t.len_mm = 0;
    CHECK(gm_cut_plain(800000, 1000000, &mm) == GM_OK && gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_CUT && o.est_mm == mm && fabsf(mm - 17.8125f) < 0.001f && o.cut_mm10 == 105,
          "plain wire: %.3f mm by the formula and by the decision, CUT %d.%d mm", D(mm), o.cut_mm10 / 10, o.cut_mm10 % 10);
    mix_f(o.est_mm);
  }
  end();
  begin("tune: 880 to 915 MHz shows CUT 1.5 mm");
  CHECK(gm_cut_plain(880000, 915000, &mm) == GM_OK && fabsf(mm - 3.10f) < 0.005f, "71250 / 880 - 71250 / 915 = %.3f mm (the plan: 3.10)", D(mm));
  wire_t w = plain_wire(880);
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_CUT, &in, &out)) {
    CHECK(out.cut_mm10 == 15, "CUT %d.%d mm", out.cut_mm10 / 10, out.cut_mm10 % 10);
    CHECK(gm_cut_plain(out.dip_khz, 915000, &mm) == GM_OK && out.est_mm == mm && fabsf(mm - 3.10f) < 0.15f, "reckoned from the measured dip: %.2f mm", D(out.est_mm));
    CHECK(labs((long)out.dip_khz - 880000) < 1500, "the dip is read at %u kHz", (unsigned)out.dip_khz);
  }
  end();
  begin("tune: 900 to 915 MHz shows CUT 1.0 mm (the smallest step)");
  CHECK(gm_cut_plain(900000, 915000, &mm) == GM_OK && fabsf(mm - 1.30f) < 0.005f, "reckoned %.3f mm (the plan: 1.30)", D(mm));
  w = plain_wire(900);
  w.r_ohm = 25;                                                            // (SWR 2 at its dip: at 915 MHz it is not yet 'on target')
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_CUT, &in, &out)) CHECK(out.cut_mm10 == 10 && out.est_mm * 0.6f < 1.0f && out.est_mm >= 1.0f, "60 %% of %.2f mm is under the step, so the step itself: %d (0.1 mm)", D(out.est_mm), out.cut_mm10);
  end();
  begin("tune: two legs, 880 to 915 MHz shows EACH LEG 1.5 mm");
  w = plain_wire(880);
  w.kind = GM_KIND_LEGS;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_LEGS, &in, &out)) CHECK(out.cut_mm10 == 15, "EACH LEG %d (0.1 mm)", out.cut_mm10);
  end();

  // A whole run: cut what is advised until the guide says stop. The wire is the plan's (71250)
  // and one that is 6 % "faster" and one 6 % "slower" than the plan reckons.
  static const struct { float mm_mhz; const char *name; } runs[] = {
    { 71250, "tune: converge, 842 to 915 MHz, cutting what is advised" },
    { 67000, "tune: converge, a wire that needs 6 % less cut than the plan reckons" },
    { 75500, "tune: converge, a wire that needs 6 % more cut than the plan reckons" } };
  for (int k = 0; k < 3; k++) {
    begin(runs[k].name);
    hist_t h = no_cuts;
    wire_t run = { .kind = GM_KIND_CUT, .mm_mhz = runs[k].mm_mhz, .len_mm = runs[k].mm_mhz / 842 };
    float need = run.len_mm - run.mm_mhz / 915;                            // what must really come off
    int rounds = 0, stopped = 0, learned_used = 0;
    while (rounds < GM_CUTS_MAX && !stopped) {
      rnd_seed(hash_of(case_name) + (uint32_t)rounds);
      if (!tune_round(&run, 915000, &h, rounds == 0, &in, &out)) { CHECK(0, "round %d refused", rounds); break; }
      tune_margins(&in, &out);
      if (out.conds & GM_C_LEARNED) learned_used = 1;
      if (out.outcome == GM_T_CUT) {
        float left = run.len_mm - run.mm_mhz / 915;
        CHECK((float)out.cut_mm10 * 0.1f <= left + 0.05f, "round %d: CUT %.1f mm with %.2f mm left to go: never more than is left", rounds, D((float)out.cut_mm10 * 0.1f), D(left));
        CHECK((float)out.cut_mm10 * 0.1f <= out.est_mm + 0.001f, "never above what is reckoned");
        h.cut_mm10[h.n] = out.cut_mm10; h.was_khz[h.n] = out.dip_khz; h.n++;
        run.len_mm -= (float)out.cut_mm10 * 0.1f;
      } else stopped = 1;
      rounds++;
    }
    float end_mhz = wire_mhz(&run);
    CHECK(stopped && (out.outcome == GM_T_ON_TARGET || out.outcome == GM_T_GOOD), "it ends in %s after %d cuts", t_names[out.outcome], h.n);
    CHECK(end_mhz <= 915 * 1.003f, "the wire ends at %.1f MHz: not above the target by more than the reading tolerance", D(end_mhz));
    CHECK(end_mhz >= 915 * 0.985f, "... and within 1.5 %% below it (%.1f MHz), of %.1f mm that had to come off", D(end_mhz), D(need));
    CHECK(h.n >= 2 && h.n <= 8, "%d cuts", h.n);
    CHECK(learned_used, "the antenna's own figure came into use on the way");
    end();
  }

  // The same start, but the person cuts 3.2 mm and confirms the 4 mm advised
  begin("tune: 842 to 915 MHz with a cut smaller than confirmed");
  w = plain_wire(842);
  hist_t h = no_cuts;
  if (expect_tune(&w, 915000, &h, 1, GM_T_CUT, &in, &out)) {
    CHECK(out.cut_mm10 == 40, "first advice: CUT %d (0.1 mm)", out.cut_mm10);
    h.cut_mm10[0] = out.cut_mm10; h.was_khz[0] = out.dip_khz; h.n = 1;
    w.len_mm -= 3.2f;
    float left = w.len_mm - 71250.0f / 915;
    if (expect_tune(&w, 915000, &h, 0, GM_T_CUT, &in, &out)) {
      float formula = 0;
      gm_cut_plain(out.dip_khz, 915000, &formula);
      CHECK(out.conds & GM_C_LEARNED, "the wire's own figure counts by now (it moved %u kHz for 4 mm said)", (unsigned)(out.dip_khz - h.was_khz[0]));
      CHECK(fabsf(out.est_mm - formula) < 0.01f, "it says more is left than the formula does, and the formula's %.2f mm stands: learning only ever makes a cut smaller", D(formula));
      CHECK((float)out.cut_mm10 * 0.1f <= left && out.cut_mm10 == 25, "CUT %.1f mm, with %.2f mm really left", D((float)out.cut_mm10 * 0.1f), D(left));
    }
  }
  end();
}

static void t_tune_stops(void)
{
  gm_tune_in_t in;
  gm_tune_out_t out;
  wire_t w;
  hist_t h;

  begin("tune: wrong way (after a confirmed cut the dip is lower)");
  w = plain_wire(880);
  h = no_cuts;
  h.n = 1; h.cut_mm10[0] = 15; h.was_khz[0] = 890000;
  if (expect_tune(&w, 915000, &h, 0, GM_T_WRONG_WAY, &in, &out)) CHECK(!out.cut_mm10 && !out.pct10, "no amount is shown");
  end();
  begin("tune: did not move (a confirmed cut of 3 mm moved the dip by a tenth of what it should)");
  w = plain_wire(883.4f);
  h.cut_mm10[0] = 30; h.was_khz[0] = 880000;
  if (expect_tune(&w, 915000, &h, 0, GM_T_NO_MOVE, &in, &out)) CHECK(!out.cut_mm10, "no amount is shown");
  end();
  begin("tune: moved far more than the cut can (shown as NOT STEADY; the cuts so far no longer count)");
  w = plain_wire(905);
  h.cut_mm10[0] = 10; h.was_khz[0] = 860000;
  if (expect_tune(&w, 915000, &h, 0, GM_T_NOT_STEADY, &in, &out)) CHECK(out.drop && !out.cut_mm10, "drop is set and no amount is shown");
  end();
  begin("tune: a cut too small to read is not judged (DID NOT MOVE needs a move that could be seen)");
  w = plain_wire(140.05f);
  h.cut_mm10[0] = 10; h.was_khz[0] = 140000;                               // 1 mm of 509: 0.2 %, of which 70 % is under the reading tolerance
  if (expect_tune(&w, 146000, &h, 0, GM_T_CUT, &in, &out)) CHECK(!(out.conds & (GM_C_STUCK | GM_C_AWAY)), "neither DID NOT MOVE nor WRONG WAY");
  end();

  begin("tune: not steady (the second reading is 1 % off the first)");
  w = plain_wire(880);
  w.drift = 0.01f;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_NOT_STEADY, &in, &out)) CHECK(!out.drop && !out.cut_mm10, "no amount; the cuts so far still count");
  end();
  begin("tune: too short (the dip is above the target)");
  w = plain_wire(940);
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_TOO_SHORT, &in, &out)) CHECK(!out.cut_mm10 && out.est_mm == 0, "never a cut");
  end();
  begin("tune: on target (SWR at the target 1.5 or less)");
  w = plain_wire(913);
  expect_tune(&w, 915000, &no_cuts, 1, GM_T_ON_TARGET, &in, &out);
  end();
  begin("tune: poor match, on frequency (RIGHT LENGTH: the SWR is stuck high)");
  w = plain_wire(915.5f);
  w.r_ohm = 14;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_RIGHT_LEN, &in, &out)) CHECK(in.swr_t100 > 300, "SWR at the target %d", in.swr_t100);
  end();
  begin("tune: poor match, the next cut under the smallest step (CLOSE AS IT GETS)");
  w = plain_wire(909);
  w.r_ohm = 14;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_CLOSE, &in, &out)) CHECK(out.est_mm > 0.3f && out.est_mm < 0.9f && !out.cut_mm10, "%.2f mm reckoned, under the 1 mm step: no cut", D(out.est_mm));
  end();
  begin("tune: fair match, the next cut under the smallest step (GOOD ENOUGH)");
  w = plain_wire(909);
  w.r_ohm = 28;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_GOOD, &in, &out)) CHECK(in.swr_t100 > 150 && in.swr_t100 <= 200, "SWR at the target %d", in.swr_t100);
  end();
  begin("tune: far off target (the dip is more than a quarter below)");
  w = plain_wire(640);
  expect_tune(&w, 915000, &no_cuts, 1, GM_T_FAR_OFF, &in, &out);
  end();
  begin("tune: no dip in the window");
  w = plain_wire(1500);
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_NO_DIP, &in, &out)) CHECK(!in.have_dip, "nothing was followed");
  end();
  begin("tune: the touch test read NOT QUIET (no cut amount)");
  w = plain_wire(880);
  w.touch = GM_TOUCH_NOT_QUIET;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_NOT_QUIET, &in, &out)) CHECK(!out.cut_mm10, "no amount is shown");
  w.touch = GM_TOUCH_QUIET;
  expect_tune(&w, 915000, &no_cuts, 1, GM_T_CUT, &in, &out);
  end();

  // A wire three times too long: what dips near the target is its third mode
  begin("tune: third mode at 915 MHz (a wire three times too long)");
  w = plain_wire(303);
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_THIRD, &in, &out)) {
    CHECK(labs((long)out.dip_khz - 909000) < 6000 && labs((long)out.main_khz - 303000) < 2500, "the dip followed is at %u kHz, its main dip at %u", (unsigned)out.dip_khz, (unsigned)out.main_khz);
    CHECK((out.conds & GM_C_ON_FREQ) || (out.conds & GM_C_SMALL) || !(out.conds & GM_C_FAR), "(without the look further down this would have been a small cut or a stop)");
  }
  end();
  begin("tune: third mode at 2440 MHz");
  w = plain_wire(800);
  if (expect_tune(&w, 2440000, &no_cuts, 1, GM_T_THIRD, &in, &out)) CHECK(labs((long)out.main_khz - 800000) < 6000, "its main dip is at %u kHz", (unsigned)out.main_khz);
  end();
  begin("tune: fifth mode at 2440 MHz (a wire five times too long)");
  w = plain_wire(484);
  if (expect_tune(&w, 2440000, &no_cuts, 1, GM_T_THIRD, &in, &out)) CHECK(labs((long)out.main_khz - 484000) < 4000, "its main dip is at %u kHz", (unsigned)out.main_khz);
  end();
  // Low targets: the main dip of an element far too long is below 100 MHz, out of sight
  begin("tune: 146 MHz with a 1.2 m element (TOO LONG TO SEE)");
  w = plain_wire(71250.0f / 1200);
  if (expect_tune(&w, 146000, &no_cuts, 1, GM_T_TOO_LONG, &in, &out)) {
    CHECK(labs((long)out.dip_khz - 178125) < 1500, "the dip followed is its 3/4-wave mode at %u kHz (59.4 MHz x 3)", (unsigned)out.dip_khz);
    CHECK(labs((long)in.next_khz - 296875) < 2500, "the next dip up is at %u kHz: 5/3 of it", (unsigned)in.next_khz);
  }
  end();
  begin("tune: 222 MHz with a 1 m element (TOO LONG TO SEE)");
  w = plain_wire(71.25f);
  if (expect_tune(&w, 222000, &no_cuts, 1, GM_T_TOO_LONG, &in, &out)) CHECK(labs((long)out.dip_khz - 213750) < 1500, "the dip followed is at %u kHz", (unsigned)out.dip_khz);
  end();
  begin("tune: 146 MHz with an element a little too long (a cut: its next dip up is at 3 times, not 5/3)");
  w = plain_wire(138);
  if (expect_tune(&w, 146000, &no_cuts, 1, GM_T_CUT, &in, &out)) CHECK(in.next_khz == 0 || in.next_khz > 2 * out.dip_khz, "no dip near 5/3 of the one followed");
  end();

  // Through a cable with 2 dB of loss the SWR reads better than it is: the guide stops on frequency
  begin("tune: through a lossy cable with the dip on target (ON FREQUENCY)");
  w = plain_wire(915.8f);
  w.r_ohm = 14; w.cable = 1; w.cable_ns = 5; w.cable_db = 2;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_ON_FREQ, &in, &out)) {
    int bare;
    wire_t direct = w;
    gm_tune_in_t in2;
    gm_tune_out_t out2;
    direct.cable = 0; direct.cable_ns = 0; direct.cable_db = 0;
    rnd_seed(3);
    bare = tune_round(&direct, 915000, &no_cuts, 1, &in2, &out2);
    CHECK(bare && in.swr_t100 + 100 < in2.swr_t100, "through the cable the SWR at the target reads %d, without it %d", in.swr_t100, bare ? in2.swr_t100 : 0);
  }
  end();
  begin("tune: through a cable, the dip too low (a cut all the same)");
  w = plain_wire(880);
  w.cable = 1; w.cable_ns = 5; w.cable_db = 2;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_CUT, &in, &out)) CHECK(out.cut_mm10 == 15, "CUT %d (0.1 mm)", out.cut_mm10);
  end();
  begin("tune: through a cable, the dip too high (TOO SHORT is unchanged)");
  w = plain_wire(940);
  w.cable = 1; w.cable_ns = 5; w.cable_db = 2;
  expect_tune(&w, 915000, &no_cuts, 1, GM_T_TOO_SHORT, &in, &out);
  end();

  // With a coil: the length is entered, the steps are small until the antenna's own figure is known
  begin("tune: with a coil, 408 to 433.9 MHz, length entered (60 % of the entered-length estimate)");
  wire_t coil = { .kind = GM_KIND_CUT, .coil = 1, .len_mm = 120, .ref_mm = 120, .ref_mhz = 408, .grow = 0.6f };
  if (expect_tune(&coil, 433920, &no_cuts, 1, GM_T_CUT, &in, &out)) {
    float est = 120.0f * (433.92f - 408) / 433.92f;
    CHECK(fabsf(out.est_mm - est) < 0.15f, "reckoned %.2f mm (length x the part the dip is low: %.2f)", D(out.est_mm), D(est));
    CHECK(out.cut_mm10 == 40, "CUT %d (0.1 mm): 60 %% of it, rounded down", out.cut_mm10);
    // After cuts enough for the floor, its own figure (it moves 0.6 of what a plain wire would) takes over
    h = no_cuts;
    for (int i = 0; i < 2; i++) {
      h.cut_mm10[h.n] = out.cut_mm10; h.was_khz[h.n] = out.dip_khz; h.n++;
      coil.len_mm -= (float)out.cut_mm10 * 0.1f;
      rnd_seed(hash_of(case_name) + 10u + (uint32_t)i);
      if (!tune_round(&coil, 433920, &h, 0, &in, &out) || out.outcome != GM_T_CUT) break;
      tune_margins(&in, &out);
    }
    float left = coil.len_mm - 120.0f * powf(408.0f / 433.92f, 1 / 0.6f);
    CHECK(out.outcome == GM_T_CUT && (out.conds & GM_C_LEARNED), "after two cuts its own figure is in use (%s)", t_names[out.outcome]);
    CHECK((float)out.cut_mm10 * 0.1f <= left, "CUT %.1f mm with %.2f mm really left", D((float)out.cut_mm10 * 0.1f), D(left));
    CHECK(out.est_mm > (coil.len_mm) * (433.92f - (float)out.dip_khz * 1e-3f) / 433.92f, "it reckons more than length x part (%.2f mm): this antenna moves less to the mm than a plain one", D(out.est_mm));
  }
  end();

  // Slide types: per cent, nothing is cut
  begin("tune: slide type, dip 4.5 % low (SHORTEN)");
  w = plain_wire(874);
  w.kind = GM_KIND_SLIDE;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_SHORTEN, &in, &out)) CHECK(out.pct10 == 40 && !out.cut_mm10, "SHORTEN %d.%d %%", out.pct10 / 10, out.pct10 % 10);
  end();
  begin("tune: slide type, dip 3.3 % high (LENGTHEN, not TOO SHORT)");
  w = plain_wire(945);
  w.kind = GM_KIND_SLIDE;
  if (expect_tune(&w, 915000, &no_cuts, 1, GM_T_LENGTHEN, &in, &out)) CHECK(out.pct10 == 30, "LENGTHEN %d.%d %%", out.pct10 / 10, out.pct10 % 10);
  end();
  begin("tune: slide type, target 146 MHz, first reading (ALL THE WAY IN)");
  w = plain_wire(130);
  w.kind = GM_KIND_SLIDE;
  expect_tune(&w, 146000, &no_cuts, 1, GM_T_PUSH_IN, &in, &out);
  if (expect_tune(&w, 146000, &no_cuts, 0, GM_T_SHORTEN, &in, &out)) CHECK(out.pct10 == 105, "on the next reading: SHORTEN %d (0.1 %%)", out.pct10);
  end();
  begin("tune: slide type, target 433.9 MHz, first reading (the window is whole: no ALL THE WAY IN)");
  w = plain_wire(415);
  w.kind = GM_KIND_SLIDE;
  expect_tune(&w, 433920, &no_cuts, 1, GM_T_SHORTEN, &in, &out);
  end();
}

static gm_tune_in_t base_in(void)
{
  gm_tune_in_t in;
  memset(&in, 0, sizeof in);
  in.done = 1; in.kind = GM_KIND_CUT; in.cal_ok = 1; in.have_dip = in.have_dip2 = 1; in.target_khz = 915000; in.swr_t100 = 300;
  in.dip.khz = in.dip2.khz = 880000; in.dip.depth = in.dip2.depth = 1500; in.dip.lo_khz = 860000; in.dip.hi_khz = 900000; in.dip.cls = in.dip2.cls = GM_DIP_STRONG;
  return in;
}

// For each pair of neighbours in the plan's order: an input for which both hold. The earlier wins.
static void t_tune_pairs(void)
{
  enum { X_ROUGH, X_PUSH, X_NODIP, X_UNSTEADY, X_THIRD, X_TOOLONG, X_AWAY, X_STUCK, X_JUMP, X_FAR, X_SWRGOOD, X_ONFREQ_HIGH, X_ABOVE, X_SMALL, X_TOUCH, X_N };
  static const struct { int first, second, outcome; const char *name; } pairs[] = {
    { X_ROUGH, X_PUSH, GM_T_ROUGH, "tune, both hold: calibration bad and ALL THE WAY IN" },
    { X_ROUGH, X_NODIP, GM_T_ROUGH, "tune, both hold: calibration bad and NO DIP FOUND" },
    { X_PUSH, X_NODIP, GM_T_PUSH_IN, "tune, both hold: ALL THE WAY IN and NO DIP FOUND" },
    { X_NODIP, X_SWRGOOD, GM_T_NO_DIP, "tune, both hold: NO DIP FOUND and a good SWR at the target" },
    { X_UNSTEADY, X_THIRD, GM_T_NOT_STEADY, "tune, both hold: NOT STEADY and third mode" },
    { X_THIRD, X_AWAY, GM_T_THIRD, "tune, both hold: third mode and WRONG WAY" },
    { X_TOOLONG, X_STUCK, GM_T_TOO_LONG, "tune, both hold: TOO LONG TO SEE and DID NOT MOVE" },
    { X_AWAY, X_FAR, GM_T_WRONG_WAY, "tune, both hold: WRONG WAY and FAR OFF TARGET" },
    { X_STUCK, X_FAR, GM_T_NO_MOVE, "tune, both hold: DID NOT MOVE and FAR OFF TARGET" },
    { X_JUMP, X_SWRGOOD, GM_T_NOT_STEADY, "tune, both hold: moved more than a cut can and ON TARGET" },
    { X_FAR, X_SWRGOOD, GM_T_FAR_OFF, "tune, both hold: FAR OFF TARGET and ON TARGET" },
    { X_SWRGOOD, X_ABOVE, GM_T_ON_TARGET, "tune, both hold: ON TARGET and TOO SHORT" },
    { X_ONFREQ_HIGH, X_TOUCH, GM_T_RIGHT_LEN, "tune, both hold: RIGHT LENGTH and a touch test that read NOT QUIET" },
    { X_ABOVE, X_TOUCH, GM_T_TOO_SHORT, "tune, both hold: TOO SHORT and a touch test that read NOT QUIET" },
    { X_SMALL, X_TOUCH, GM_T_CLOSE, "tune, both hold: CLOSE AS IT GETS and a touch test that read NOT QUIET" },
    { X_TOUCH, X_N, GM_T_NOT_QUIET, "tune, both hold: a touch test that read NOT QUIET and a cut amount" },
    { X_UNSTEADY, X_SWRGOOD, GM_T_NOT_STEADY, "tune, both hold: NOT STEADY and ON TARGET" },
    { X_THIRD, X_SWRGOOD, GM_T_THIRD, "tune, both hold: third mode and ON TARGET" },
  };
  for (unsigned i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
    gm_tune_in_t in = base_in();
    gm_tune_out_t out, alone = { 0 };
    begin(pairs[i].name);
    for (int pass = 0; pass < 3; pass++) {                                 // the second alone, the first alone, both
      in = base_in();
      for (int which = 0; which < 2; which++) {
        int x = which ? pairs[i].second : pairs[i].first;
        if (pass == which) continue;                                       // pass 0 leaves out the first, pass 1 the second
        switch (x) {
          case X_ROUGH: in.cal_ok = 0; break;
          case X_PUSH: in.kind = GM_KIND_SLIDE; in.target_khz = 146000; in.first = 1; in.dip.khz = in.dip2.khz = 140000; in.dip.lo_khz = 138000; in.dip.hi_khz = 142000; break;
          case X_NODIP: in.have_dip = in.have_dip2 = 0; break;
          case X_UNSTEADY: in.dip2.khz = in.dip.khz + in.dip.khz / 50; break;
          case X_THIRD: in.low_khz = in.dip.khz / 3; in.low_down = 1500; break;
          case X_TOOLONG: in.target_khz = 222000; in.dip.khz = in.dip2.khz = 213000; in.dip.lo_khz = 210000; in.dip.hi_khz = 216000; in.next_khz = 355000; break;
          case X_AWAY: in.n_cuts = 1; in.cut_mm10[0] = 20; in.was_khz[0] = in.dip.khz + in.dip.khz / 50; break;
          case X_STUCK: in.n_cuts = 1; in.cut_mm10[0] = 300; in.was_khz[0] = in.dip.khz - in.dip.khz / 100; break;
          case X_JUMP: in.n_cuts = 1; in.cut_mm10[0] = 5; in.was_khz[0] = in.dip.khz - in.dip.khz / 20; break;
          case X_FAR: in.dip.khz = in.dip2.khz = in.target_khz / 100 * 60; in.dip.lo_khz = in.dip.khz - 9000; in.dip.hi_khz = in.dip.khz + 9000;
                      if (in.n_cuts) in.was_khz[0] = in.was_khz[0] > 880000 ? in.dip.khz + in.dip.khz / 50 : in.dip.khz - in.dip.khz / 100;
                      if (in.low_khz) in.low_khz = in.dip.khz / 3;
                      break;
          case X_SWRGOOD: in.swr_t100 = 120; break;
          case X_ONFREQ_HIGH: in.dip.khz = in.dip2.khz = 915500; in.dip.lo_khz = 0; in.dip.hi_khz = 0; in.swr_t100 = 320; break;
          case X_ABOVE: in.dip.khz = in.dip2.khz = 940000; in.dip.lo_khz = 930000; in.dip.hi_khz = 950000; break;
          case X_SMALL: in.dip.khz = in.dip2.khz = 909000; in.dip.lo_khz = 0; in.dip.hi_khz = 0; in.swr_t100 = 320; break;
          case X_TOUCH: in.touch = GM_TOUCH_NOT_QUIET; break;
          default: break;
        }
      }
      CHECK(gm_tune_decide(&in, &out) == GM_OK, "the input is taken");
      spec_t s;
      spec_tune(&in, &s);
      CHECK(s.outcome == out.outcome && s.near >= 20, "the plan's order written a second time agrees (%s), far from any boundary (%.0f steps)", t_names[s.outcome], s.near);
      if (pass == 0 && pairs[i].second != X_N) CHECK(out.outcome != pairs[i].outcome, "with the second alone it is not %s (it is %s)", t_names[pairs[i].outcome], t_names[out.outcome]);
      if (pass == 1) { alone = out; CHECK(out.outcome == pairs[i].outcome, "with the first alone: %s, expected %s", t_names[out.outcome], t_names[pairs[i].outcome]); }
      if (pass == 2) CHECK(out.outcome == pairs[i].outcome && out.outcome == alone.outcome, "with both: %s, expected %s", t_names[out.outcome], t_names[pairs[i].outcome]);
    }
    end();
  }
  // Through a cable the four stops that go by the SWR become one
  begin("tune, through a cable: ON FREQUENCY takes the place of ON TARGET, RIGHT LENGTH, GOOD ENOUGH and CLOSE AS IT GETS");
  static const struct { uint32_t dip; uint16_t swr; int bare; } stops[] = { { 915500, 120, GM_T_ON_TARGET }, { 915500, 320, GM_T_RIGHT_LEN }, { 915500, 180, GM_T_GOOD }, { 909000, 180, GM_T_GOOD }, { 909000, 320, GM_T_CLOSE } };
  for (unsigned i = 0; i < 5; i++) {
    gm_tune_in_t in = base_in();
    gm_tune_out_t out;
    in.dip.khz = in.dip2.khz = stops[i].dip; in.dip.lo_khz = in.dip.hi_khz = 0; in.swr_t100 = stops[i].swr;
    CHECK(gm_tune_decide(&in, &out) == GM_OK && out.outcome == stops[i].bare, "without a cable: %s", t_names[out.outcome]);
    in.cable = 1;
    CHECK(gm_tune_decide(&in, &out) == GM_OK && out.outcome == GM_T_ON_FREQ, "through one: %s", t_names[out.outcome]);
  }
  gm_tune_in_t in = base_in();
  gm_tune_out_t out;
  in.cable = 1; in.swr_t100 = 120;
  CHECK(gm_tune_decide(&in, &out) == GM_OK && out.outcome == GM_T_CUT, "a dip 3.8 %% low with a good SWR through a cable is still a cut (%s): the SWR is not believed", t_names[out.outcome]);
  end();
}

static void t_tune_misc(void)
{
  begin("tune: touch test with two flat readings (CANNOT TELL, never QUIET)");
  gm_touch_t flat = { 0, 0, 0 }, dip = { 1, 915000, 140 }, moved = { 1, 930000, 140 }, worse = { 1, 915500, 190 }, same = { 1, 916000, 150 };
  uint8_t r = 99;
  CHECK(gm_touch_test(&flat, &flat, &r) == GM_OK && r == GM_TT_CANNOT_TELL, "two flat readings: %d", r);
  CHECK(gm_touch_test(&flat, &dip, &r) == GM_OK && r == GM_TT_CANNOT_TELL, "flat, then a dip: nothing to compare with (%d)", r);
  CHECK(gm_touch_test(&dip, &flat, &r) == GM_OK && r == GM_TT_NOT_QUIET, "a dip that goes away when held: NOT QUIET (%d)", r);
  CHECK(gm_touch_test(&dip, &moved, &r) == GM_OK && r == GM_TT_NOT_QUIET, "a dip that moves 1.6 %%: NOT QUIET (%d)", r);
  CHECK(gm_touch_test(&dip, &worse, &r) == GM_OK && r == GM_TT_NOT_QUIET, "an SWR that changes by 0.5: NOT QUIET (%d)", r);
  CHECK(gm_touch_test(&dip, &same, &r) == GM_OK && r == GM_TT_QUIET, "a dip that stays (0.1 %%, SWR 0.1): QUIET (%d)", r);
  margin("touch_shift: the touch test", M_RATIO, (1000.0f / 915000.0f - GM.touch_shift) / GM.touch_shift);
  margin("touch_shift: the touch test", M_RATIO, (15000.0f / 915000.0f - GM.touch_shift) / GM.touch_shift);
  margin("touch_swr_x100: the touch test", M_SWR, 50 - (float)GM.touch_swr_x100);
  margin("touch_swr_x100: the touch test", M_SWR, 10 - (float)GM.touch_swr_x100);
  end();

  begin("tune: a find job stopped half-way (nothing is concluded, no cut amount)");
  gm_tune_in_t in = base_in();
  gm_tune_out_t out, out0;
  memset(&out, 0x5A, sizeof out);
  out0 = out;
  in.done = 0;
  CHECK(gm_tune_decide(&in, &out) == GM_E_NOT_DONE && !memcmp(&out, &out0, sizeof out), "refused, and the advice left as it was");
  in.done = 1;
  CHECK(gm_tune_decide(&in, &out) == GM_OK && out.outcome == GM_T_CUT, "(the same reading from a job that ran to its end is a cut)");
  end();

  begin("tune: the find window and the look further down");
  // (up: 1.9 times the top of the window, 5/3 and twice 7 % more, wherever a dip in the window could have its third below 100 MHz)
  static const struct { uint32_t target, lo, hi, down, up; int third, fifth, low, clipped; } w[] = {
    { 915000, 549000, 1281000, 166363, 1281000, 1, 1, 0, 0 }, { 433920, 260352, 607488, 100000, 1154227, 1, 0, 0, 0 }, { 146000, 100000, 204400, 100000, 388360, 0, 0, 1, 1 },
    { 222000, 133200, 310800, 100000, 590520, 0, 0, 1, 0 }, { 2440000, 1464000, 3000000, 443636, 3000000, 1, 1, 0, 0 }, { 3000000, 1800000, 3000000, 545454, 3000000, 1, 1, 0, 0 },
    { 100000, 100000, 140000, 100000, 266000, 0, 0, 1, 1 }, { 520000, 312000, 728000, 100000, 728000, 1, 1, 0, 0 }, { 490000, 294000, 686000, 100000, 1303400, 1, 0, 0, 0 } };
  for (unsigned i = 0; i < sizeof w / sizeof w[0]; i++) {
    gm_window_t g;
    CHECK(gm_tune_window(w[i].target, &g) == GM_OK, "target %u is taken", (unsigned)w[i].target);
    CHECK(labs((long)g.lo_khz - (long)w[i].lo) <= 1 && labs((long)g.hi_khz - (long)w[i].hi) <= 1 && labs((long)g.down_khz - (long)w[i].down) <= 1,
          "target %u: %u to %u, down to %u", (unsigned)w[i].target, (unsigned)g.lo_khz, (unsigned)g.hi_khz, (unsigned)g.down_khz);
    CHECK(g.third == w[i].third && g.fifth == w[i].fifth && g.low_target == w[i].low && g.clipped == w[i].clipped, "target %u: third %d fifth %d low %d clipped %d", (unsigned)w[i].target, g.third, g.fifth, g.low_target, g.clipped);
    CHECK(labs((long)g.up_khz - (long)w[i].up) <= 2, "target %u: the sweep goes up to %u kHz", (unsigned)w[i].target, (unsigned)g.up_khz);
    margin("find_lo against tune_lo_khz: the find window is cut off", M_FREQ, ((float)w[i].target * GM.find_lo - (float)GM.tune_lo_khz) / (float)w[i].target);
    margin("find_lo against third_mult times tune_lo_khz: the sweep goes on up for the next dip", M_FREQ, ((float)w[i].target * GM.find_lo - (float)(GM.third_mult * GM.tune_lo_khz)) / (float)w[i].target);
  }
  gm_window_t g, g0;
  memset(&g, 0x5A, sizeof g);
  g0 = g;
  CHECK(gm_tune_window(3000001, &g) == GM_E_ARG && gm_tune_window(99999, &g) == GM_E_ARG && !memcmp(&g, &g0, sizeof g), "a target above 3 GHz or below 100 MHz is refused");
  end();
}

//------------------------------------------------------------------------------
// Properties: made-up inputs by the hundred thousand
//------------------------------------------------------------------------------
static gm_c_t rnd_c(float size) { gm_c_t c = { rnd_f(-size, size), rnd_f(-size, size) }; return c; }

static void t_prop_correction(void)
{
  begin("property: the correction returns the three parts as exactly +1, -1 and 0 (200,000 made-up calibrations)");
  rnd_seed(11);
  int solved = 0, refused = 0, bad = 0, terms_off = 0;
  float worst = 0;
  for (int i = 0; i < 200000; i++) {
    float size = i % 3 == 0 ? 1e-3f : i % 3 == 1 ? 1.0f : 300.0f;
    gm_c_t o = rnd_c(size), s = rnd_c(size), l = rnd_c(size * (i % 7 == 0 ? 1.0f : 0.2f)), g = { 9, 9 };
    int st = gm_correct(o, o, s, l, &g);
    if (st != GM_OK) { refused++; if (g.re != 9 || g.im != 9) bad++; continue; }
    solved++;
    if (g.re != 1.0f || g.im != 0.0f) bad++;
    if (gm_correct(s, o, s, l, &g) != GM_OK || g.re != -1.0f || g.im != 0.0f) bad++;
    if (gm_correct(l, o, s, l, &g) != GM_OK || g.re != 0.0f || g.im != 0.0f) bad++;
    // The same through the three error terms: not to the last bit, but to a few parts in 100,000
    gm_terms_t t;
    gm_c_t m = rnd_c(size), g1, g2;
    if (gm_cal_terms(o, s, l, &t) != GM_OK) { bad++; continue; }
    if (gm_correct(m, o, s, l, &g1) == GM_OK && gm_cal_apply(&t, m, &g2) == GM_OK && g1.re * g1.re + g1.im * g1.im < 9) {
      float d = hypotf(g1.re - g2.re, g1.im - g2.im);
      if (d > worst) worst = d;
      if (d > 2e-3f) terms_off++;
      mix_f(g1.re); mix_f(g1.im);
    }
  }
  CHECK(!bad, "%d of them did not", bad);
  CHECK(solved > 100000 && refused > 2000, "%d were solved, %d refused as too close to one another (and left the output alone)", solved, refused);
  CHECK(!terms_off, "by way of the three error terms a reading comes out the same to within 0.002 (worst %.2g; %d were further off)", D(worst), terms_off);
  end();
}

static void t_prop_swr(void)
{
  begin("property: SWR and how far down agree with each other (100,000 made-up reflections)");
  rnd_seed(12);
  int bad = 0, n = 0;
  for (int i = 0; i < 100000; i++) {
    float rho = i % 2 ? rnd_f(0.0f, 1.3f) : powf(10.0f, rnd_f(-3.2f, 0.1f)), ang = rnd_f(0, 2 * PI);
    gm_c_t g = { rho * cosf(ang), rho * sinf(ang) };
    gm_reading_t r;
    uint16_t swr = 0;
    if (gm_reading(g, 50, &r) != GM_OK || gm_swr100_of_down(r.down, &swr) != GM_OK) { bad++; continue; }
    double p = (double)g.re * g.re + (double)g.im * g.im, true_down = -1000.0 * log10(p), true_rho = sqrt(p);
    double true_swr = true_rho < 0.98 ? (1 + true_rho) / (1 - true_rho) * 100 : 9999;
    if (true_swr > 9999) true_swr = 9999;
    // How far down: the maths' own logarithm against the library's, to half a count of rounding and a little
    if (fabs((double)r.down - (true_down < GM_DOWN_MIN ? GM_DOWN_MIN : true_down > GM_DOWN_MAX ? GM_DOWN_MAX : true_down)) > 0.52) bad++;
    if (fabs((double)r.rho - true_rho) > 1e-5 + 1e-6 * true_rho) bad++;
    if (fabs((double)r.swr100 - true_swr) > 0.51 + 2e-5 * true_swr * true_swr) bad++;
    // SWR worked back from the trace's 0.01 dB: the same but for what 0.01 dB is worth there
    if (r.down > 0) {
      double slack = 0.6 + 100 * 2 * true_rho * 1.2e-3 / ((1 - true_rho) * (1 - true_rho));
      if (true_rho < 0.97 && fabs((double)swr - true_swr) > slack) bad++;
      if (true_rho < 0.97) n++;
    } else if (swr != 9999) bad++;
    if (r.pct_back != (p >= 1 ? 100 : (int)(p * 100 + 0.5)) && fabs(p * 100 + 0.5 - floor(p * 100 + 0.5)) > 1e-3 && fabs(p * 100 + 0.5 - ceil(p * 100 + 0.5)) > 1e-3) bad++;
    mix((uint32_t)r.down); mix(r.swr100); mix(swr); mix(r.pct_back);
  }
  CHECK(!bad && n > 50000, "%d disagree (of %d compared)", bad, n);
  // Named figures: the levels the guide's words hang on
  gm_reading_t r;
  gm_c_t third = { 1.0f / 3, 0 }, fifth = { 0, -0.2f };
  uint16_t swr;
  CHECK(gm_reading(third, 50, &r) == GM_OK && r.swr100 == 200 && r.down == 954 && r.pct_back == 11 && !r.swr_floor && !r.pct_floor, "a third comes back: SWR %d, %d down, %d %%", r.swr100, r.down, r.pct_back);
  // The figures stop at 'SWR 1.2 or better' and 'under 1% bounces back' (plan D5)
  gm_c_t g110 = { 0.11f, 0 }, g080 = { 0.08f, 0 }, g098 = { 0, 0.098f }, g105 = { 0.105f, 0 };
  CHECK(gm_reading(g110, 50, &r) == GM_OK && r.swr100 == 125 && !r.swr_floor && !r.pct_floor && r.pct_back == 1, "0.11 comes back: SWR %d, in figures", r.swr100);
  CHECK(gm_reading(g080, 50, &r) == GM_OK && r.swr100 == 117 && r.swr_floor && r.pct_floor, "0.08: SWR %d, shown as 'SWR 1.2 or better' and 'under 1%%'", r.swr100);
  CHECK(gm_reading(g098, 50, &r) == GM_OK && r.swr_floor == 0 && r.swr100 == 122 && r.pct_floor, "0.098: SWR %d in figures, 0.96 %% as 'under 1%%'", r.swr100);
  CHECK(gm_reading(g105, 50, &r) == GM_OK && !r.pct_floor, "0.105: 1.1 %% in figures");
  margin("swr_floor_x100: 'SWR 1.2 or better'", M_SWR, 122 - ((float)GM.swr_floor_x100 - 0.5f));
  margin("swr_floor_x100: 'SWR 1.2 or better'", M_SWR, 117 - ((float)GM.swr_floor_x100 - 0.5f));
  margin("pct_floor: 'under 1% bounces back'", M_RATIO, (0.9604f - (float)GM.pct_floor) / (float)GM.pct_floor);
  margin("pct_floor: 'under 1% bounces back'", M_RATIO, (1.1025f - (float)GM.pct_floor) / (float)GM.pct_floor);
  CHECK(gm_reading(fifth, 50, &r) == GM_OK && r.swr100 == 150 && r.down == 1398 && r.pct_back == 4, "a fifth: SWR %d, %d down, %d %%", r.swr100, r.down, r.pct_back);
  CHECK(gm_swr100_of_down(954, &swr) == GM_OK && swr == 200 && gm_swr100_of_down(1398, &swr) == GM_OK && swr == 150, "and back from the trace's figures");
  // The reference in use: a 75 ohm load is SWR 1.5 against 50 ohm and 1.0 against 75
  gm_c_t z75 = { 0.2f, 0 }, z50 = { 0, 0 };
  CHECK(gm_reading(z75, 50, &r) == GM_OK && r.swr100 == 150, "75 ohm against 50: SWR %d", r.swr100);
  CHECK(gm_reading(z75, 75, &r) == GM_OK && r.swr100 == 100 && r.down > 5000, "75 ohm against 75: SWR %d", r.swr100);
  CHECK(gm_reading(z50, 75, &r) == GM_OK && r.swr100 == 150, "50 ohm against 75: SWR %d", r.swr100);
  uint8_t word;
  CHECK(gm_swr_word(150, &word) == GM_OK && word == GM_WORD_GOOD && gm_swr_word(151, &word) == GM_OK && word == GM_WORD_OK &&
        gm_swr_word(200, &word) == GM_OK && word == GM_WORD_OK && gm_swr_word(201, &word) == GM_OK && word == GM_WORD_HIGH, "GOOD to 1.50, OK to 2.00, HIGH above");
  end();
}

// A made-up trace: noise, a level, resonances, a random walk, ripple, or garbage
static int rnd_trace(int16_t *down, uint32_t *khz)
{
  int n = rnd_i(0, 9) ? GRID_N : rnd_i(5, GRID_N), kind = rnd_i(0, 9);
  if (rnd_i(0, 5)) memcpy(khz, grid, (size_t)n * sizeof khz[0]);
  else { uint32_t f = (uint32_t)rnd_i(50000, 200000); for (int i = 0; i < n; i++) { khz[i] = f; f += (uint32_t)rnd_i(1, (int)(f / 120) + 2); } }
  float level = rnd_f(-300, 1500), walk = level;
  int n_res = rnd_i(1, 5);
  float fr[5], qr[5], dr[5], period = rnd_f(20000, 400000), swing = rnd_f(100, 1500), comb = powf(10.0f, rnd_f(4.5f, 5.8f)), comb_depth = rnd_f(300, 3000), comb_fall = rnd_f(0, 0.4f);
  for (int k = 0; k < 5; k++) { fr[k] = powf(10.0f, rnd_f(5.0f, 6.78f)); qr[k] = rnd_f(2, 200); dr[k] = rnd_f(0.0f, 1.0f); }
  for (int i = 0; i < n; i++) {
    float v, f = (float)khz[i];
    switch (kind) {
      case 0: v = rnd_f(GM_DOWN_MIN, GM_DOWN_MAX); break;                   // garbage over the whole range
      case 1: v = level + 30 * rnd_gauss(); break;                         // flat
      case 2: case 3: {                                                    // resonances on an open
        float p = 1;
        for (int k = 0; k < n_res; k++) { float x = qr[k] * (f / fr[k] - fr[k] / f), g2 = (dr[k] * dr[k] + x * x) / ((2 - dr[k]) * (2 - dr[k]) + x * x); p *= g2 > 1e-6f ? g2 : 1e-6f; }
        v = -1000 * log10f(p) + (kind == 3 ? level * 0.1f : 0) + 3 * rnd_gauss();
        break; }
      case 4: walk += 60 * rnd_gauss(); v = walk; break;                   // a random walk
      case 5: v = level * 0.5f + swing * (1 + sinf(2 * PI * f / period)) * 0.5f + 5 * rnd_gauss(); break;   // ripple
      case 6: v = (i / rnd_i(1, 40)) % 2 ? level : level + swing; break;    // steps
      case 8: case 9: {                                                    // a wire and its echoes at 3, 5, 7 ... times; the main dip may be out of sight
        float odd = 2 * floorf(f / comb * 0.5f) + 1, off = fabsf(f - odd * comb) / (0.1f * comb), deep = comb_depth / (1 + comb_fall * (odd - 1));
        v = (off < 1 ? deep * (1 - off) : 0) + rnd_f(0, 100) * (kind == 9) + 4 * rnd_gauss();
        break; }
      default: v = rnd_i(0, 20) ? rnd_f(-50, 150) : rnd_f(GM_DOWN_MIN, GM_DOWN_MAX); break;   // an open with wild points
    }
    down[i] = (int16_t)(v < GM_DOWN_MIN ? GM_DOWN_MIN : v > GM_DOWN_MAX ? GM_DOWN_MAX : v);
  }
  return n;
}

// THE ORDER of the identify outcomes as the plan has it (D4), a second time: each outcome with
// the conditions that pick it, written so that they can be counted. Exactly one may hold.
static int spec_identify(const gm_fit_t *fit, const gm_dips_t *dips, const gm_levels_t *lv, const gm_answers_t *a, int *how_many)
{
  int best = 0, real = 0;
  for (int i = 0; i < dips->n; i++) {
    const gm_dip_t *d = &dips->dip[i];
    if (d->echo_of || (d->flags & (GM_DF_EDGE | GM_DF_PAIR))) continue;
    if (d->hi_khz && (double)d->hi_khz >= (double)GM.dip_wide_ratio * (double)d->lo_khz) continue;   // too wide to be a dip to name
    real = 1;
    if (sp_y(d->depth) > best) best = sp_y(d->depth);
  }
  int cal = fit->bad, below = dips->comb == GM_COMB_BELOW;
  int reflects = dips->found == 0 && lv->n_lo > 0 && lv->open_lo_pm >= GM.open_pct_lo * 10 && (lv->n_hi == 0 || lv->open_hi_pm >= GM.open_pct_hi * 10);
  int absorbs = lv->absorb_pm >= GM.absorb_pct * 10;
  int ripple = dips->ripple && dips->comb != GM_COMB_ANTENNA && (dips->spacing_khz < (uint32_t)GM.ripple_spacing_khz || a->shape == GM_SHAPE_MAGNET);
  int cmp = a->adapter == GM_ADAPTER_ON || a->cmp_empty == GM_CMP_NONE ? a->cmp_off : a->cmp_empty;
  int open = !cal && !below && reflects, later = !cal && !below && !reflects, dipped = later && !absorbs && !ripple;
  int holds[GM_ID_OUTCOMES] = {
    [GM_ID_CAL_AGAIN] = cal && !a->recal,
    [GM_ID_CHECK_PARTS] = cal && a->recal,
    [GM_ID_BELOW_100] = !cal && below,
    [GM_ID_SHORT] = open && a->short_like,
    [GM_ID_OPEN_ASK] = open && !a->short_like && cmp == GM_CMP_NONE,
    [GM_ID_NO_CONTACT] = open && !a->short_like && cmp == GM_CMP_SAME,
    [GM_ID_NO_DIP] = open && !a->short_like && cmp == GM_CMP_DIFFERENT,
    [GM_ID_ABSORBS] = later && absorbs,
    [GM_ID_CABLE] = later && !absorbs && ripple,
    [GM_ID_VERDICT] = dipped && real && best >= GM.dip_moderate_cdb,
    [GM_ID_WEAK] = dipped && real && best < GM.dip_moderate_cdb,
    [GM_ID_NO_CLEAR_DIP] = dipped && !real && lv->best < GM.dip_min_cdb,
    [GM_ID_DEEP_NO_DIP] = dipped && !real && lv->best >= GM.dip_min_cdb,
  };
  int count = 0, which = -1;
  for (int i = 0; i < GM_ID_OUTCOMES; i++) if (holds[i]) { count++; which = i; }
  *how_many = count;
  return which;
}

static gm_answers_t rnd_answers(void)
{
  gm_answers_t a = { .whole = 1, .adapter = (uint8_t)rnd_i(0, 2), .connector = (uint8_t)rnd_i(0, 5), .shape = (uint8_t)rnd_i(0, 9), .length = (uint8_t)rnd_i(0, 4),
                     .region = (uint8_t)rnd_i(1, 3), .recal = (uint8_t)rnd_i(0, 1), .short_like = (uint8_t)rnd_i(0, 1), .cmp_off = (uint8_t)rnd_i(0, 2), .cmp_empty = (uint8_t)rnd_i(0, 2) };
  return a;
}

// What must hold of any list of dips the finder gives, whatever the trace
// What must hold of any list of dips the finder gives, whatever the trace: 0, or the number of the rule broken
static int dips_sane(const int16_t *down, const uint32_t *khz, int n, const gm_dips_t *d)
{
  if (d->n > GM_DIPS_MAX || d->n > d->found || (d->found <= GM_DIPS_MAX && d->n != d->found)) return 1;
  if (d->base > d->n || d->comb > GM_COMB_BELOW || (d->ripple && !d->even)) return 2;
  for (int i = 0; i < d->n; i++) {
    const gm_dip_t *p = &d->dip[i];
    if (p->idx >= n || p->depth != down[p->idx] || sp_y(p->depth) < GM.dip_min_cdb || p->prom < GM.dip_prom_cdb) return 3;
    if (i && p->idx <= d->dip[i - 1].idx) return 4;                         // lowest first, no point twice
    if (p->idx > 0 && sp_y(down[p->idx - 1]) >= sp_y(p->depth)) return 5;   // a bottom: the points beside it are not deeper
    if (p->idx < n - 1 && sp_y(down[p->idx + 1]) > sp_y(p->depth)) return 6;
    if ((p->idx == 0 || p->idx == n - 1) && !(p->flags & GM_DF_EDGE)) return 7;
    if (!!(p->flags & GM_DF_HIGH) != (khz[p->idx] >= (uint32_t)GM.split_khz)) return 8;
    if (p->khz < khz[0] || p->khz > khz[n - 1]) return 9;                   // the centre lies in the trace, and near its deepest point
    if (fabs((double)p->khz - (double)khz[p->idx]) > 0.26 * (double)khz[p->idx] + 2) return 10;
    if (p->cls != (sp_y(p->depth) >= GM.dip_strong_cdb ? GM_DIP_STRONG : sp_y(p->depth) >= GM.dip_moderate_cdb ? GM_DIP_MODERATE : GM_DIP_WEAK)) return 11;
    if (p->hi_khz ? !(p->lo_khz <= khz[p->idx] && khz[p->idx] <= p->hi_khz && p->depth >= 954) : (p->lo_khz || p->depth >= 955)) return 12;
    if (p->echo_of) {
      const gm_dip_t *b = &d->dip[p->echo_of - 1];
      if (p->echo_of != d->base || p->echo_of > i || b->cls != GM_DIP_STRONG || (b->flags & GM_DF_EDGE)) return 13;
    }
  }
  return 0;
}

static void t_prop_identify(void)
{
  begin("property: exactly one identify outcome for each of 120,000 made-up traces and answers; nothing out of range");
  static int16_t down[GRID_N];
  static uint32_t khz[GRID_N];
  static gm_dips_t dips;
  int seen[GM_ID_OUTCOMES] = { 0 }, bad = 0, not_one = 0, differs = 0, insane = 0, verdicts = 0, region_lost = 0, conf_bad = 0;
  rnd_seed(13);
  for (int run = 0; run < 120000; run++) {
    int n = rnd_trace(down, khz), count = 0;
    gm_fit_t fit;
    gm_levels_t lv;
    gm_id_t id;
    gm_answers_t a = rnd_answers();
    if (gm_cal_fits(down, khz, n, 1, &fit) != GM_OK || gm_find_dips(down, khz, n, &dips) != GM_OK || gm_levels(down, khz, n, &lv) != GM_OK ||
        gm_identify(&fit, &dips, &lv, &a, &id) != GM_OK) { bad++; continue; }
    int broken = dips_sane(down, khz, n, &dips);
    if (broken) { insane++; if (insane <= 3) printf("  (rule %d of the list of dips is broken)\n", broken); }
    int expected = spec_identify(&fit, &dips, &lv, &a, &count);
    if (count != 1) not_one++;
    if (expected != id.outcome) differs++;
    if (id.outcome >= GM_ID_OUTCOMES) { bad++; continue; }
    seen[id.outcome]++;
    mix(id.outcome); mix(id.gates); mix(dips.n); mix(dips.found); mix(dips.spacing_khz); mix(lv.open_lo_pm); mix(lv.absorb_pm);
    if (id.outcome == GM_ID_VERDICT || id.outcome == GM_ID_WEAK) {
      gm_verdict_t v, w;
      const gm_dip_t *d = &dips.dip[id.best];
      if (id.best >= dips.n || d->echo_of || (d->flags & (GM_DF_EDGE | GM_DF_PAIR)) || (d->hi_khz && d->hi_khz >= 2 * (uint64_t)d->lo_khz + 2) ||
          gm_classify(&dips, id.best, &a, khz[n - 1], &v) != GM_OK) { bad++; continue; }
      verdicts++;
      mix(v.n); mix(v.conf); mix(v.all); mix(v.head_khz[0]); mix(v.head_khz[1]); mix(v.also);
      // What the plan forbids as a conclusion
      if (v.n > GM_LISTED_MAX || v.conf > GM_CONF_VERY || v.head > GM_HEAD_AND) conf_bad++;
      if (v.conf != GM_CONF_NONE && (!v.n || d->cls == GM_DIP_WEAK)) conf_bad++;               // no word without a family, none for a weak dip
      if (v.conf == GM_CONF_VERY && ((d->flags & GM_DF_HIGH) || (gm_families[v.family[0]].flags & GM_FF_OHM75))) conf_bad++;
      if (v.conf == GM_CONF_VERY && (v.total[0] < GM.very_total || v.meas[0] < GM.very_meas)) conf_bad++;
      if (v.conf == GM_CONF_LIKELY && v.total[0] < GM.likely_total) conf_bad++;
      if (v.conf != GM_CONF_NONE) {                                                               // a clue that is not the frequency
        const gm_family_t *m = &gm_families[v.family[0]];
        int clue = (a.connector && m->conn[a.connector - 1] > 0) || (a.shape && ((m->shape_hi | m->shape_lo) & GM_SH(a.shape))) || (a.length && (m->len_fit & GM_LEN(a.length)));
        if (!clue) conf_bad++;
      }
      for (int j = 0; j < v.n; j++) if (v.meas[j] < GM.list_min || v.meas[j] > GM.score_meas_max || v.total[j] > 100 || v.family[j] >= GM_FAMILY_COUNT || !((v.all >> v.family[j]) & 1u)) conf_bad++;
      // 'Could also be' is the other family with the most points; no word when another is level with the first or
      // ahead of it and the region does not tell them apart; none for a hole-and-nut plug with its adapter left off
      int most = -1, level = 0;
      for (int j = 1; j < v.n; j++) {
        if (most < 0 || v.total[j] > v.total[most]) most = j;
        if (v.total[j] > v.total[0]) level = 1;
      }
      if (v.also != GM_FAMILY_NONE && (most < 0 || v.also != v.family[most] || v.total[0] - v.total[most] > GM.also_within)) conf_bad++;
      if (v.also == GM_FAMILY_NONE && most >= 0 && v.total[0] - v.total[most] <= GM.also_within) conf_bad++;
      if (v.conf != GM_CONF_NONE && (level || (a.adapter == GM_ADAPTER_LEFT_OFF && a.connector == GM_CONN_HOLE_NUT))) conf_bad++;
      if (v.conf == GM_CONF_VERY && v.partner < dips.n && (dips.dip[v.partner].flags & GM_DF_HIGH)) conf_bad++;   // a pair with a dip above 3 GHz
      if (!!(id.gates & GM_G_NO_ADAPTER) != (a.adapter == GM_ADAPTER_LEFT_OFF && a.connector == GM_CONN_HOLE_NUT)) conf_bad++;
      if (v.head == GM_HEAD_ONE ? v.head_khz[0] != d->khz : v.head_khz[0] >= v.head_khz[1]) conf_bad++;
      if (v.head == GM_HEAD_AND && (v.partner >= dips.n || dips.dip[v.partner].echo_of)) conf_bad++;   // never a headline on an echo
      // Changing only the region never makes a family disappear
      for (uint8_t region = 1; region <= 3; region++) {
        gm_answers_t b = a;
        b.region = region;
        if (gm_classify(&dips, id.best, &b, khz[n - 1], &w) != GM_OK || w.all != v.all || w.n != v.n) { region_lost++; continue; }
        if (v.n < GM_LISTED_MAX) for (int j = 0; j < v.n; j++) { int there = 0; for (int m = 0; m < w.n; m++) there |= w.family[m] == v.family[j]; if (!there) region_lost++; }
      }
    }
  }
  CHECK(!bad, "%d inputs were refused or gave something out of range", bad);
  CHECK(!not_one, "for %d inputs the plan's conditions, written a second time, picked none or more than one outcome", not_one);
  CHECK(!differs, "for %d inputs the maths picked another outcome than they do", differs);
  CHECK(!insane, "%d lists of dips break a rule every list must keep", insane);
  CHECK(!conf_bad, "%d verdicts say something the plan forbids", conf_bad);
  CHECK(!region_lost, "%d times a family was lost by changing the region alone", region_lost);
  CHECK(verdicts > 20000, "%d of them came to a verdict", verdicts);
  for (int i = 0; i < GM_ID_OUTCOMES; i++) CHECK(seen[i] >= 200, "the outcome '%s' was reached %d times", id_names[i], seen[i]);
  end();
}

static gm_dip_t rnd_dip(uint32_t khz)
{
  gm_dip_t d = { .khz = khz, .depth = (int16_t)rnd_i(300, 4500), .cls = GM_DIP_STRONG };
  if (rnd_i(0, 3)) { uint32_t half = (uint32_t)rnd_i(100, (int)(khz / 8)); d.lo_khz = khz - half; d.hi_khz = khz + half; }
  return d;
}
static void rnd_tune(gm_tune_in_t *in)
{
  static const uint32_t presets[] = { 433920, 868000, 915000, 921500, 1090000, 2440000, 146000, 145000, 156800, 462600 };
  memset(in, 0, sizeof *in);
  in->done = 1;
  in->kind = (uint8_t)rnd_i(GM_KIND_CUT, GM_KIND_LEGS);
  in->coil = (uint8_t)(rnd_i(0, 2) == 0);
  in->cable = (uint8_t)(rnd_i(0, 3) == 0);
  in->cal_ok = (uint8_t)(rnd_i(0, 30) != 0);
  in->first = (uint8_t)rnd_i(0, 1);
  in->touch = (uint8_t)(rnd_i(0, 5) ? rnd_i(0, 1) : 2);
  in->have_dip = (uint8_t)(rnd_i(0, 20) != 0);
  in->have_dip2 = (uint8_t)(rnd_i(0, 30) != 0);
  in->len_mm = (uint16_t)rnd_i(10, rnd_i(0, 1) ? 300 : 3000);
  in->target_khz = rnd_i(0, 1) ? presets[rnd_i(0, 9)] : (uint32_t)rnd_i(100000, 3000000);
  float t = (float)in->target_khz, off;
  switch (rnd_i(0, 5)) {                                                   // where the dip is against the target
    case 0: off = rnd_f(-0.006f, 0.006f); break;
    case 1: off = rnd_f(-0.05f, 0.0f); break;
    case 2: off = rnd_f(-0.4f, 0.4f); break;
    case 3: off = rnd_f(-0.02f, 0.02f); break;
    default: off = rnd_f(-0.27f, 0.02f); break;
  }
  uint32_t dip = (uint32_t)(t * (1 + off));
  in->dip = rnd_dip(dip);
  in->dip2 = in->dip;
  if (rnd_i(0, 3) == 0) in->dip2.khz = (uint32_t)((float)dip * (1 + rnd_f(-0.008f, 0.008f)));
  if (rnd_i(0, 3) == 0) in->dip2.depth = (int16_t)(in->dip.depth + rnd_i(-150, 150));
  in->swr_t100 = (uint16_t)(rnd_i(0, 2) ? rnd_i(100, 320) : rnd_i(100, 9999));
  if (rnd_i(0, 3) == 0) { in->low_khz = (uint32_t)((float)dip / (rnd_i(0, 2) == 0 ? 1.6667f : rnd_i(0, 1) ? 3.0f : 5.0f) * (1 + rnd_f(-0.12f, 0.12f))); in->low_down = (int16_t)rnd_i(0, 3000); if (in->low_khz < 1000) in->low_khz = 1000; }
  if (rnd_i(0, 3) == 0) in->next_khz = (uint32_t)((float)dip * (rnd_i(0, 1) ? 1.6667f : 3.0f) * (1 + rnd_f(-0.12f, 0.12f)));
  // The cuts so far: a wire that was cut, more or less as predicted, or not at all like it
  if (rnd_i(0, 1)) {
    int n = rnd_i(1, rnd_i(0, 3) ? 3 : GM_CUTS_MAX);
    float f = (float)dip, sense = rnd_i(0, 3) ? rnd_f(0.5f, 1.6f) : rnd_f(-1.0f, 4.0f);
    float len = in->coil && in->kind != GM_KIND_SLIDE ? (float)in->len_mm : 71250000.0f / f;
    for (int i = n - 1; i >= 0; i--) {                                     // backwards from the dip now
      float cut = (float)rnd_i(5, 60) * 0.1f, back = f * cut / len * sense * rnd_f(0.9f, 1.1f);
      if (cut > 0.3f * len) cut = (float)(int)(len * 3) * 0.1f;
      if (cut < 0.1f) cut = 0.1f;
      f -= back;
      if (f < 2000) f = 2000;
      in->cut_mm10[i] = (uint16_t)(cut * 10 + 0.5f);
      if (!in->cut_mm10[i]) in->cut_mm10[i] = 1;
      in->was_khz[i] = (uint32_t)f;
    }
    in->n_cuts = (uint8_t)n;
  }
}

static void t_prop_tune(void)
{
  begin("property: exactly one tune outcome for each of 300,000 made-up readings; no NaN, no negative length, no cut longer than the element");
  int seen[GM_T_OUTCOMES] = { 0 }, taken = 0, refused = 0, near = 0, differs = 0, bad = 0, untouched_bad = 0, rule[16] = { 0 };
#define RULE(k, broken) do { if (broken) { bad++; rule[k]++; } } while (0)
  rnd_seed(14);
  for (int run = 0; run < 300000; run++) {
    gm_tune_in_t in;
    gm_tune_out_t out, out0;
    spec_t s;
    rnd_tune(&in);
    memset(&out, 0xA5, sizeof out);
    out0 = out;
    int st = gm_tune_decide(&in, &out);
    if (st != GM_OK) { refused++; if (memcmp(&out, &out0, sizeof out)) untouched_bad++; continue; }
    taken++;
    mix(out.outcome); mix(out.cut_mm10); mix(out.pct10); mix(out.conds); mix_f(out.est_mm); mix(out.dip_khz);
    if (out.outcome >= GM_T_OUTCOMES) { bad++; continue; }
    seen[out.outcome]++;
    // Nothing that is not a number, nothing negative, nothing longer than the element
    float element = in.coil && in.kind != GM_KIND_SLIDE ? (float)in.len_mm : 71250000.0f / (float)(out.dip_khz ? out.dip_khz : 1);
    RULE(0, !(out.est_mm == out.est_mm) || out.est_mm < 0 || out.est_mm > 1e6f);
    RULE(1, (out.outcome == GM_T_CUT || out.outcome == GM_T_LEGS) != (out.cut_mm10 > 0));
    RULE(2, (out.outcome == GM_T_SHORTEN || out.outcome == GM_T_LENGTHEN) != (out.pct10 > 0));
    if (out.cut_mm10) {
      int step = in.target_khz < (uint32_t)GM.min_step_khz ? GM.min_step_lo_mm10 : GM.min_step_hi_mm10;
      RULE(3, (float)out.cut_mm10 * 0.1f > out.est_mm + 1e-3f);                                  // never above what is reckoned
      RULE(4, (float)out.cut_mm10 * 0.1f >= element);                                            // never the whole element
      RULE(5, out.est_mm >= element * 0.7f);
      RULE(6, out.cut_mm10 % GM.cut_round_mm10 || out.cut_mm10 < step);                           // in steps of 0.5 mm, never under the smallest
      RULE(7, in.kind == GM_KIND_SLIDE || in.touch == GM_TOUCH_NOT_QUIET || !in.cal_ok || !in.have_dip || !in.have_dip2);
      RULE(8, out.dip_khz >= in.target_khz);                                                     // never a cut with the dip at or above the target
    }
    RULE(9, out.pct10 && (out.pct10 > 1000 || out.pct10 % GM.slide_round_pct10 || in.kind != GM_KIND_SLIDE));
    RULE(10, (out.outcome == GM_T_THIRD) != (out.main_khz != 0) || (out.outcome == GM_T_THIRD ? out.mult != GM.third_mult && out.mult != GM.fifth_mult : out.mult != 0));
    RULE(11, out.drop && out.outcome != GM_T_NOT_STEADY);
    RULE(12, out.outcome <= GM_T_FAR_OFF && out.est_mm != 0);
    // The plan's order, written a second time: the same outcome and the same figure, unless the
    // input sits on a boundary to within what single and double precision can differ by
    spec_tune(&in, &s);
    if (s.near < 1.0) { near++; continue; }
    if (s.outcome != out.outcome || s.cut10 != out.cut_mm10 || s.pct10 != out.pct10 || s.drop != out.drop || s.mult != out.mult) {
      if (differs++ < 3) printf("  (differs: maths %s %d/%d, the order %s %d/%d; target %u dip %u/%u kind %d coil %d cuts %d near %.3g)\n", t_names[out.outcome], out.cut_mm10, out.pct10,
                                t_names[s.outcome], s.cut10, s.pct10, (unsigned)in.target_khz, (unsigned)in.dip.khz, (unsigned)in.dip2.khz, in.kind, in.coil, in.n_cuts, s.near);
    }
    RULE(13, fabs((double)out.est_mm - s.est) > 2e-3 + 1e-4 * s.est);
  }
  CHECK(!bad, "%d results break a rule every result must keep", bad);
  for (int k = 0; k < 16; k++) CHECK(!rule[k], "rule %d was broken %d times", k, rule[k]);
#undef RULE
  CHECK(!differs, "for %d inputs the maths and the plan's order written a second time disagree", differs);
  CHECK(!untouched_bad, "%d refusals changed the output", untouched_bad);
  CHECK(taken > 200000 && near * 100 < taken, "%d inputs were taken (%d refused as impossible, with the output left alone); %d sat on a boundary and were not compared", taken, refused, near);
  for (int i = 0; i < GM_T_OUTCOMES; i++) CHECK(seen[i] >= 100, "the outcome '%s' was reached %d times", t_names[i], seen[i]);
  end();
}

static void t_prop_monotonic(void)
{
  begin("property: the cut arithmetic goes the way physics does (100,000 made-up pairs)");
  int bad = 0;
  rnd_seed(15);
  for (int i = 0; i < 100000; i++) {
    uint32_t target = (uint32_t)rnd_i(100000, 3000000), lo = (uint32_t)((float)target * rnd_f(0.76f, 0.99f)), hi = lo + (uint32_t)rnd_i(1, (int)(target - lo));
    float a = 0, b = 0, c = 0;
    // The lower the dip, the more comes off; a dip on the target, nothing; above it, less than nothing
    if (gm_cut_plain(lo, target, &a) != GM_OK || gm_cut_plain(hi, target, &b) != GM_OK || !(a > b) || !(b >= 0) || a != a) bad++;
    if (gm_cut_plain(target, target, &c) != GM_OK || c != 0) bad++;
    if (gm_cut_plain(target + 1 + (uint32_t)rnd_i(0, 100000), target, &c) != GM_OK || !(c < 0)) bad++;
    // The higher the target, the more comes off for the same dip
    if (target < 3000000) { uint32_t t2 = target + (uint32_t)rnd_i(1, (int)(3000000 - target)); if (gm_cut_plain(lo, t2, &c) != GM_OK || !(c > a)) bad++; }
    // With a coil: the longer the element, the more comes off; never as much as the element
    uint32_t len = (uint32_t)rnd_i(10, 2999);
    float e1 = 0, e2 = 0;
    if (gm_cut_loaded(lo, target, len, &e1) != GM_OK || gm_cut_loaded(lo, target, len + 1, &e2) != GM_OK || !(e2 > e1) || !(e1 > 0) || !(e1 < (float)len)) bad++;
    // The advice never grows as the dip nears the target (same antenna, no cuts yet)
    gm_tune_in_t in = base_in();
    gm_tune_out_t o1, o2;
    in.target_khz = target; in.swr_t100 = 400; in.coil = (uint8_t)(i & 1); in.len_mm = (uint16_t)len; in.kind = i % 3 == 0 ? GM_KIND_LEGS : GM_KIND_CUT;
    in.dip.khz = in.dip2.khz = lo; in.dip.lo_khz = in.dip.hi_khz = 0;
    if (gm_tune_decide(&in, &o1) != GM_OK) { bad++; continue; }
    in.dip.khz = in.dip2.khz = hi;
    if (gm_tune_decide(&in, &o2) != GM_OK) { bad++; continue; }
    if (o2.cut_mm10 > o1.cut_mm10 && o1.cut_mm10) bad++;
    if (o2.est_mm > o1.est_mm) bad++;
    mix_f(a); mix_f(e1); mix(o1.cut_mm10); mix(o2.cut_mm10);
  }
  CHECK(!bad, "%d did not", bad);
  end();
}

// Pairs of identify outcomes that are neighbours in the plan's order, with both conditions true
static void t_identify_pairs(void)
{
  enum { Y_CAL, Y_RECAL, Y_BELOW, Y_REFLECTS, Y_SHORT, Y_SAME, Y_DIFF, Y_ABSORBS, Y_RIPPLE, Y_DIP, Y_WEAKDIP, Y_N };
  static const struct { int first, second, outcome; const char *name; } pairs[] = {
    { Y_CAL, Y_BELOW, GM_ID_CAL_AGAIN, "identify, both hold: calibration bad and main dip below 100 MHz" },
    { Y_CAL, Y_ABSORBS, GM_ID_CAL_AGAIN, "identify, both hold: calibration bad and reads as a load" },
    { Y_CAL, Y_DIP, GM_ID_CAL_AGAIN, "identify, both hold: calibration bad and a strong dip" },
    { Y_BELOW, Y_ABSORBS, GM_ID_BELOW_100, "identify, both hold: main dip below 100 MHz and reads as a load" },
    { Y_BELOW, Y_RIPPLE, GM_ID_BELOW_100, "identify, both hold: main dip below 100 MHz and a cable's ripple" },
    { Y_REFLECTS, Y_ABSORBS, GM_ID_OPEN_ASK, "identify, both hold: open-like and reads as a load (a made-up contradiction: the open wins)" },
    { Y_SHORT, Y_SAME, GM_ID_SHORT, "identify, both hold: reads as a short and the same as the empty port" },
    { Y_ABSORBS, Y_RIPPLE, GM_ID_ABSORBS, "identify, both hold: reads as a load and a cable's ripple" },
    { Y_ABSORBS, Y_DIP, GM_ID_ABSORBS, "identify, both hold: reads as a load and a strong dip" },
    { Y_RIPPLE, Y_DIP, GM_ID_CABLE, "identify, both hold: a cable's ripple and a strong dip" },
    { Y_DIP, Y_WEAKDIP, GM_ID_VERDICT, "identify, both hold: a strong dip and a weak one" },
  };
  for (unsigned i = 0; i < sizeof pairs / sizeof pairs[0]; i++) {
    begin(pairs[i].name);
    int alone = -1;
    for (int pass = 1; pass < 3; pass++) {                                 // the first alone, then both
      gm_fit_t fit = { 0, 0, 0 };
      static gm_dips_t dips;
      gm_levels_t lv = { 0, 0, 0, 682, 85, 150, 915000 };
      gm_answers_t a = { .whole = 1, .region = 2 };
      gm_id_t id;
      int count = 0;
      memset(&dips, 0, sizeof dips);
      for (int which = 0; which < 2; which++) {
        int y = which ? pairs[i].second : pairs[i].first;
        if (pass == 1 && which == 1) continue;
        switch (y) {
          case Y_CAL: fit.bad = 1; break;
          case Y_RECAL: fit.bad = 1; a.recal = 1; break;
          case Y_BELOW: dips.comb = GM_COMB_BELOW; dips.even = 1; dips.spacings = 3; dips.spacing_khz = 190000; dips.first_khz = 285000; dips.main_khz = 95000; break;
          case Y_SHORT: a.short_like = 1; /* fall through */
          case Y_REFLECTS: lv.open_lo_pm = 1000; lv.open_hi_pm = 1000; break;
          case Y_SAME: a.cmp_empty = GM_CMP_SAME; break;
          case Y_DIFF: a.cmp_empty = GM_CMP_DIFFERENT; break;
          case Y_ABSORBS: lv.absorb_pm = 900; break;
          case Y_RIPPLE: dips.even = dips.ripple = 1; if (!dips.spacings) { dips.spacings = 30; dips.spacing_khz = 50000; dips.first_khz = 125000; } break;
          case Y_DIP: case Y_WEAKDIP: {
            gm_dip_t d = { .khz = y == Y_DIP ? 915000 : 1500000, .lo_khz = y == Y_DIP ? 900000 : 0, .hi_khz = y == Y_DIP ? 930000 : 0, .depth = y == Y_DIP ? 2000 : 500,
                           .prom = 500, .idx = (uint16_t)(y == Y_DIP ? 444 : 543), .cls = y == Y_DIP ? GM_DIP_STRONG : GM_DIP_WEAK };
            dips.dip[dips.n++] = d;
            dips.found = dips.n;
            break; }
          default: break;
        }
      }
      if ((dips.comb || dips.ripple) && !dips.n) {                         // evenly spaced dips are dips
        for (int j = 0; j < 4; j++) { gm_dip_t d = { .khz = dips.first_khz + (uint32_t)j * dips.spacing_khz, .depth = 700, .prom = 400, .idx = (uint16_t)(100 + j), .cls = GM_DIP_MODERATE }; dips.dip[dips.n++] = d; }
        dips.found = dips.n;
      }
      CHECK(gm_identify(&fit, &dips, &lv, &a, &id) == GM_OK, "the input is taken");
      CHECK(spec_identify(&fit, &dips, &lv, &a, &count) == id.outcome && count == 1, "the plan's conditions, written a second time, pick the same one outcome");
      if (pass == 1) { alone = id.outcome; CHECK(id.outcome == pairs[i].outcome, "with the first alone: %s, expected %s", id_names[id.outcome], id_names[pairs[i].outcome]); }
      else CHECK(id.outcome == pairs[i].outcome && id.outcome == alone, "with both: %s, expected %s", id_names[id.outcome], id_names[pairs[i].outcome]);
    }
    end();
  }
  begin("identify: a second 'Calibrate again' straight after a fresh calibration is 'Check the three parts'");
  gm_fit_t fit = { 1, 2, 0 };
  static gm_dips_t dips;
  gm_levels_t lv = { 0, 0, 0, 682, 85, 150, 915000 };
  gm_answers_t a = { .whole = 1, .region = 1 };
  gm_id_t id;
  memset(&dips, 0, sizeof dips);
  CHECK(gm_identify(&fit, &dips, &lv, &a, &id) == GM_OK && id.outcome == GM_ID_CAL_AGAIN, "the first time: %s", id_names[id.outcome]);
  a.recal = 1;
  CHECK(gm_identify(&fit, &dips, &lv, &a, &id) == GM_OK && id.outcome == GM_ID_CHECK_PARTS, "the second: %s", id_names[id.outcome]);
  end();
}

// The calibration no longer fits: by zones, one point never decides, the top zone never alone, and early
static void t_cal_fits(void)
{
  begin("calibration: 'no longer fits' by zones (3 % of one zone, never one point, never the top zone alone, as soon as a zone is whole)");
  static int16_t down[GRID_N];
  gm_fit_t fit, fit0;
  int z2a = 0, z2b = 0, top = 0;
  while (grid[z2a] < 375000) z2a++;
  z2b = z2a;
  while (grid[z2b] < 750000) z2b++;
  top = z2b;
  while (grid[top] < 3000000) top++;
  int zone_n = z2b - z2a, need = (zone_n * 3 + 99) / 100;
  memset(down, 0, sizeof down);
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.bad && !fit.top_rough, "a reflection of exactly 1 everywhere fits");
  down[z2a + 5] = -400;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.bad, "one point at a size of 1.58 does not decide");
  for (int i = 0; i < need - 2; i++) down[z2a + 10 + 3 * i] = -165;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.bad, "%d points of the %d in 375-750 MHz over the limit: one short of 3 %%", need - 1, zone_n);
  down[z2a + 7] = -165;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && fit.bad && fit.zone == 2, "%d points: it no longer fits (zone %d)", need, fit.zone);
  // -158 is a size of 1.20 to the trace's rounding: at the limit is not over it
  for (int i = z2a; i < z2b; i++) if (down[i]) down[i] = -157;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.bad, "the same points at 1.198: under the limit of %.2f", D(GM.over_unity_lo));
  for (int i = z2a; i < z2b; i++) if (down[i]) down[i] = -160;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && fit.bad, "... and at 1.202: over it");
  // A stretch of few points: 3 % of 20 is under one point, and one point never decides
  {
    static int16_t few[20];
    memset(few, 0, sizeof few);
    few[4] = -400;
    CHECK(gm_cal_fits(few, grid + z2a, 20, 1, &fit) == GM_OK && !fit.bad, "of 20 points, one over the limit does not decide");
    few[11] = -400;
    CHECK(gm_cal_fits(few, grid + z2a, 20, 1, &fit) == GM_OK && fit.bad && fit.zone == 2, "... and two do");
  }
  // While the survey runs: only once the zone has been measured to its end
  CHECK(gm_cal_fits(down, grid, z2b, 0, &fit) == GM_OK && !fit.bad, "with the survey at the zone's last point: not yet");
  CHECK(gm_cal_fits(down, grid, z2b + 1, 0, &fit) == GM_OK && fit.bad && fit.zone == 2, "one point into the next zone: it stops the survey");
  // The top zone alone never decides
  memset(down, 0, sizeof down);
  for (int i = top; i < GRID_N; i++) down[i] = -300;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.bad && fit.top_rough, "every point from 3 GHz up at 1.41: marked rough, and decides nothing");
  for (int i = top; i < GRID_N; i++) down[i] = -190;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_OK && !fit.top_rough, "at 1.245, under the limit of %.2f there, not even that", D(GM.over_unity_hi));
  memset(&fit, 0x5A, sizeof fit);
  fit0 = fit;
  down[3] = GM_DOWN_MIN - 1;
  CHECK(gm_cal_fits(down, grid, GRID_N, 1, &fit) == GM_E_ARG && !memcmp(&fit, &fit0, sizeof fit), "a trace with a value no trace can hold is refused");
  end();
}

// The dip finder on traces whose answer is known
static void t_finder(void)
{
  begin("a real unit's curve: a 915 MHz stick read on a LiteVNA 64 (read off a photo of its screen), deeper above 3 GHz than where it is tuned");
  {
    static const float at[][2] = { { 100, 0 }, { 430, 0.2f }, { 560, 0.7f }, { 640, 2 }, { 720, 3.7f }, { 770, 4.5f }, { 800, 6.2f }, { 820, 6.9f }, { 840, 6.3f },
      { 870, 4 }, { 920, 1.9f }, { 1000, 1 }, { 1100, 0.6f }, { 1300, 1 }, { 1500, 1.6f }, { 1750, 2.8f }, { 1850, 4.9f }, { 1900, 1.2f }, { 2100, 1.5f }, { 2400, 2.5f },
      { 2600, 3.5f }, { 2685, 8.1f }, { 2750, 2 }, { 3000, 2.3f }, { 3300, 2.5f }, { 3500, 6 }, { 3584, 12.7f }, { 3680, 6 }, { 3850, 3.5f }, { 4535, 8.1f }, { 5000, 5 },
      { 5541, 8.5f }, { 5750, 3 }, { 6001, 5 } };
    static int16_t down[GRID_N];
    static gm_dips_t dips;
    gm_fit_t fit = { 0, 0, 0 };
    gm_levels_t lv;
    gm_answers_t ans = { .whole = 1, .region = 2, .shape = GM_SHAPE_STICK };
    gm_id_t id;
    for (int i = 0, j = 0; i < GRID_N; i++) {
      float f = (float)grid[i] * 1e-3f;
      while (f >= at[j + 1][0]) j++;
      down[i] = (int16_t)(100 * (at[j][1] + (at[j + 1][1] - at[j][1]) * (f - at[j][0]) / (at[j + 1][0] - at[j][0])) + 0.5f);
    }
    CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && gm_levels(down, grid, GRID_N, &lv) == GM_OK && gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK, "the curve is taken");
    CHECK(id.outcome == GM_ID_VERDICT && id.best < dips.n && abs((int)dips.dip[id.best < dips.n ? id.best : 0].khz - 820000) < 12000,
          "named: %s, %u kHz", id_names[id.outcome], id.best < dips.n ? (unsigned)dips.dip[id.best].khz : 0);
  }
  end();

  begin("dip finder: a model dip between grid points is centred to 0.1 %, with its 2:1 width to 6 %");
  static int16_t down[GRID_N];
  static gm_dips_t dips, dips0;
  float worst = 0, worst_w = 0;
  int bad = 0;
  rnd_seed(16);
  for (int k = 0; k < 400; k++) {
    float mhz = powf(10.0f, rnd_f(2.1f, 3.7f)), q = rnd_f(4, 40);
    for (int i = 0; i < GRID_N; i++) { float f = (float)grid[i] * 1e-3f, x = q * (f / mhz - mhz / f); down[i] = (int16_t)(-1000 * log10f(x * x / (4 + x * x) + 1e-6f) + 0.5f); }
    if (gm_find_dips(down, grid, GRID_N, &dips) != GM_OK || dips.n != 1) { bad++; continue; }
    float err = fabsf((float)dips.dip[0].khz * 1e-3f - mhz) / mhz, width = (float)(dips.dip[0].hi_khz - dips.dip[0].lo_khz) * 1e-3f / mhz, model = 0.70711f / q;
    if (err > worst) worst = err;
    if (fabsf(width - model) / model > worst_w) worst_w = fabsf(width - model) / model;
    mix(dips.dip[0].khz); mix(dips.dip[0].lo_khz); mix(dips.dip[0].hi_khz);
  }
  CHECK(!bad, "%d of 400 were not found as one dip", bad);
  CHECK(worst < 1e-3f, "the worst centre is %.4f %% off (the points are 0.5 %% apart, 1 %% from 3 GHz)", D(worst * 100));
  CHECK(worst_w < 0.06f, "the worst 2:1 width is %.2f %% off the model's 0.707 / Q", D(worst_w * 100));
  end();

  begin("dip finder: what is and is not a dip");
  for (int i = 0; i < GRID_N; i++) down[i] = 50;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 0 && dips.found == 0, "a flat trace has none");
  for (int i = 300; i <= 310; i++) down[i] = 399;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 0, "3.99 dB is no candidate");
  for (int i = 300; i <= 310; i++) down[i] = 402;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && dips.dip[0].idx == 300 && dips.dip[0].cls == GM_DIP_WEAK && !dips.dip[0].hi_khz, "4.02 dB is one, weak, with no 2:1 width");
  CHECK(dips.n == 1 && dips.dip[0].khz > grid[304] && dips.dip[0].khz < grid[306], "a flat bottom is centred on its middle (%u kHz)", dips.n ? (unsigned)dips.dip[0].khz : 0);
  for (int i = 0; i < GRID_N; i++) down[i] = 250;
  for (int i = 300; i <= 310; i++) down[i] = 548;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 0, "5.48 dB on a floor of 2.5 dB stands out by 2.98: no candidate");
  for (int i = 300; i <= 310; i++) down[i] = 552;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1, "5.52 dB stands out by 3.02: one");
  // A slope that only rises inside the search window is no dip; one far wider than the window is none either
  for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(300 + 9 * i);
  CHECK(gm_find_dips(down, grid, 400, &dips) == GM_OK && dips.n == 1 && (dips.dip[0].flags & GM_DF_EDGE) && dips.dip[0].idx == 399, "a trace that ends on a steep slope down has one dip, at its edge");
  for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(100 + i);
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 0, "a slope of under 3 dB within a quarter of its frequency is none");
  // A bottom three points before the end, with the far side unseen: a dip at the edge, never one a verdict is made on
  for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(i < 600 ? 100 : 100 + 20 * (i - 600));
  down[GRID_N - 1] = down[GRID_N - 2] = (int16_t)(down[GRID_N - 3] - 20);
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && (dips.dip[0].flags & GM_DF_EDGE) && dips.dip[0].idx == GRID_N - 3, "a bottom three points before the end, the far side unseen: a dip at the edge");
  for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(900 - (i > 400 ? i - 400 : 400 - i) * 2);
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 0, "a hump that falls less than 3 dB within a quarter of its frequency either way is none");
  // Two bottoms of the very same depth, 2 dB between them: one dip, the lower
  for (int i = 0; i < GRID_N; i++) down[i] = 0;
  for (int i = 300; i <= 320; i++) down[i] = 1300;
  down[300] = down[320] = 1500;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && dips.dip[0].idx == 300, "two equal bottoms 2 dB above the saddle between them are one dip");
  for (int i = 301; i < 320; i++) down[i] = 1100;
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 2, "... and with 4 dB between them, two");
  // More dips than the list holds: the deepest are kept, all are counted
  for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(i % 12 == 6 ? 800 + (i * 7) % 300 : 0);
  CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == GM_DIPS_MAX && dips.found == GRID_N / 12 + (GRID_N % 12 > 6), "%d found, %d kept", dips.found, dips.n);
  int least = 9999;
  for (int i = 0; i < dips.n; i++) if (dips.dip[i].depth < least) least = dips.dip[i].depth;
  int deeper = 0;
  for (int i = 0; i < GRID_N; i++) if (down[i] > least) deeper++;
  CHECK(deeper < GM_DIPS_MAX, "the %d kept are the deepest (the shallowest kept is %d, %d points are deeper)", dips.n, least, deeper);
  // Refusals
  uint32_t khz[8] = { 100, 200, 300, 300, 500, 600, 700, 800 };
  memset(&dips, 0x5A, sizeof dips);
  dips0 = dips;
  CHECK(gm_find_dips(down, khz, 8, &dips) == GM_E_ARG && gm_find_dips(down, grid, 4, &dips) == GM_E_ARG && gm_find_dips(NULL, grid, 9, &dips) == GM_E_ARG &&
        gm_find_dips(down, grid, GM_POINTS_MAX + 1, &dips) == GM_E_ARG && !memcmp(&dips, &dips0, sizeof dips), "frequencies that do not rise, too few points, no trace: refused, the list left alone");
  end();

  begin("dip finder: echoes at 3, 5, 7 times the lowest strong dip, to 7 %, and the pairs that are none");
  static const struct { uint32_t base, other, width; int depth_base, echo; const char *why; } e[] = {
    { 915000, 2745000, 0, 1500, 1, "3 times" }, { 915000, 2562000, 0, 1500, 1, "6.7 % under 3 times" }, { 915000, 2928000, 0, 1500, 1, "6.7 % over 3 times" },
    { 915000, 2540000, 0, 1500, 0, "7.5 % under 3 times" }, { 915000, 2950000, 0, 1500, 0, "7.5 % over 3 times" }, { 915000, 1830000, 0, 1500, 0, "twice" }, { 915000, 3660000, 0, 1500, 0, "4 times" }, { 915000, 5490000, 0, 1500, 0, "6 times" },
    { 915000, 4575000, 0, 1500, 1, "5 times" }, { 915000, 2745000, 0, 950, 0, "the lower dip is not a strong one" },
    { 146000, 438000, 0, 1500, 0, "the 2 m and 70 cm pair" }, { 160000, 470000, 0, 1500, 0, "the pair, near its ends" }, { 180000, 540000, 0, 1500, 1, "above the pair's low end" },
    { 700000, 2100000, 500000, 1500, 0, "mobile phones low and high, the high dip 500 MHz wide" }, { 700000, 2100000, 300000, 1500, 1, "the same, 300 MHz wide: a whip's echo" },
    { 2440000, 5500000, 0, 1500, 0, "2.25 times" }, { 433000, 1299000, 0, 1500, 1, "3 times" } };
  for (unsigned k = 0; k < sizeof e / sizeof e[0]; k++) {
    memset(&dips, 0, sizeof dips);
    gm_dip_t a = { .khz = e[k].base, .depth = (int16_t)e[k].depth_base, .cls = e[k].depth_base >= 1000 ? GM_DIP_STRONG : GM_DIP_MODERATE, .idx = 10 };
    gm_dip_t b = { .khz = e[k].other, .lo_khz = e[k].width ? e[k].other - e[k].width / 2 : 0, .hi_khz = e[k].width ? e[k].other + e[k].width / 2 : 0, .depth = 1200, .cls = GM_DIP_STRONG, .idx = 20 };
    dips.dip[0] = a; dips.dip[1] = b; dips.n = dips.found = 2;
    CHECK(gm_retag(&dips) == GM_OK && (dips.dip[1].echo_of != 0) == e[k].echo, "%u kHz %s an echo of %u kHz (%s)", (unsigned)e[k].other, e[k].echo ? "is" : "is not", (unsigned)e[k].base, e[k].why);
    float ratio = (float)e[k].other / (float)e[k].base;
    int odd = (int)((ratio - 1) * 0.5f + 0.5f) * 2 + 1;
    if (odd >= 3) margin("echo_tol: a dip at 3, 5, 7 ... times the lowest strong dip", M_RATIO, (fabsf(ratio - (float)odd) / (float)odd - GM.echo_tol) / GM.echo_tol);
    margin("dip_strong_cdb: the lowest strong dip", M_TRACE, (float)(e[k].depth_base - GM.dip_strong_cdb));
    if (e[k].width) margin("pair_window_khz: a wide dip in the band that makes a pair", M_FREQ, ((float)e[k].width - (float)GM.pair_window_khz) / (float)e[k].other);
    // A dip that only a pair keeps from being an echo is marked, and is never the one a verdict is made on
    int pair = !e[k].echo && odd >= 3 && fabsf(ratio - (float)odd) / (float)odd < GM.echo_tol && e[k].depth_base >= 1000;
    CHECK(!!(dips.dip[1].flags & GM_DF_PAIR) == pair, "%u kHz with %u kHz: the mark 'a pair' is %s", (unsigned)e[k].other, (unsigned)e[k].base, pair ? "missing" : "set");
    if (pair) {
      gm_fit_t fit = { 0, 0, 0 };
      gm_levels_t lv = { 0, 0, 0, 682, 85, 1500, e[k].base };
      gm_answers_t ans = { .whole = 1, .region = 2 };
      gm_id_t id;
      dips.dip[1].depth = 3000;
      CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK && id.outcome == GM_ID_VERDICT && id.best == 0, "the verdict is on the lower dip, though the upper is deeper");
    }
  }
  end();

  begin("dip finder: what an even spacing means (one antenna and its echoes, a main dip below 100 MHz, a cable, none of these)");
  {
    static const struct { uint32_t khz[6]; int16_t depth[6]; int n, edge_last, comb, ripple; uint32_t main_khz; const char *why; } sp[] = {
      { { 146000, 438000, 730000, 1022000 }, { 1500, 1200, 1100, 1050 }, 4, 0, GM_COMB_ANTENNA, 1, 0, "the lowest at half the spacing: one antenna and its echoes (evenly spaced and alike, but never taken for a cable)" },
      { { 150000, 250000, 350000, 450000 }, { 1500, 1200, 1100, 1050 }, 4, 0, GM_COMB_BELOW, 1, 50000, "the lowest at one and a half times a spacing of 100 MHz: the main dip is at 50 MHz" },
      { { 450000, 750000, 1050000, 1350000 }, { 1500, 1200, 1100, 1050 }, 4, 0, GM_COMB_NONE, 1, 0, "the same shape with a spacing of 300 MHz: a main dip at 150 MHz would be in sight, so it is not 'below 100 MHz'" },
      { { 150000, 250000, 350000, 600000 }, { 1500, 1200, 1100, 1050 }, 4, 1, GM_COMB_BELOW, 0, 50000, "a dip at the edge of the trace is left out of the spacing" },
      { { 130000, 190000, 250000, 310000, 370000 }, { 500, 520, 480, 510, 490 }, 5, 0, GM_COMB_NONE, 1, 0, "five alike, 60 MHz apart: a cable's ripple" },
      { { 130000, 190000, 250000, 310000, 370000 }, { 500, 520, 1300, 510, 490 }, 5, 0, GM_COMB_NONE, 0, 0, "the same with one 8 dB deeper than the rest: not ripple (an antenna on that cable)" },
      { { 130000, 190000, 270000, 310000, 370000 }, { 500, 520, 480, 510, 490 }, 5, 0, GM_COMB_NONE, 0, 0, "the same with one 20 MHz out of place: not evenly spaced" } };
    for (unsigned k = 0; k < sizeof sp / sizeof sp[0]; k++) {
      memset(&dips, 0, sizeof dips);
      for (int i = 0; i < sp[k].n; i++) {
        gm_dip_t d = { .khz = sp[k].khz[i], .depth = sp[k].depth[i], .cls = sp[k].depth[i] >= 1000 ? GM_DIP_STRONG : sp[k].depth[i] >= 600 ? GM_DIP_MODERATE : GM_DIP_WEAK, .idx = (uint16_t)(10 * i + 10) };
        if (sp[k].edge_last && i == sp[k].n - 1) d.flags = GM_DF_EDGE;
        dips.dip[i] = d;
      }
      dips.n = dips.found = (uint8_t)sp[k].n;
      CHECK(gm_retag(&dips) == GM_OK && dips.comb == sp[k].comb && dips.ripple == sp[k].ripple && dips.main_khz == sp[k].main_khz,
            "%s (comb %d, ripple %d, main dip %u kHz, %d spacings, scatter %d per mille)", sp[k].why, dips.comb, dips.ripple, (unsigned)dips.main_khz, dips.spacings, dips.spread_pm);
      mix(dips.comb); mix(dips.ripple); mix(dips.spacing_khz); mix(dips.spread_pm);
    }
    margin("ripple_depth_cdb: how alike in depth evenly spaced dips are", M_TRACE, (float)(1300 - 480 - GM.ripple_depth_cdb));
    margin("ripple_depth_cdb: how alike in depth evenly spaced dips are", M_TRACE, (float)(520 - 480 - GM.ripple_depth_cdb));
    margin("tune_lo_khz: a main dip that would be in sight is not 'below 100 MHz'", M_FREQ, (150000.0f - (float)GM.tune_lo_khz) / 150000.0f);
    margin("tune_lo_khz: a main dip that would be in sight is not 'below 100 MHz'", M_FREQ, (50000.0f - (float)GM.tune_lo_khz) / 50000.0f);
    CHECK(dips.spread_pm > 230 && dips.spread_pm < 240, "spacings of 60, 80, 40 and 60 MHz scatter by 0.236 of their mean (%d per mille)", dips.spread_pm);
    margin("even_cv: evenly spaced", M_RATIO, ((float)dips.spread_pm * 0.001f - GM.even_cv) / GM.even_cv);
  }
  end();

  begin("dip finder: a close-up confirms, corrects or drops");
  uint32_t ck[61];
  int16_t cd[61];
  gm_dip_t coarse = { .khz = 915000, .depth = 1200, .prom = 900, .cls = GM_DIP_STRONG, .echo_of = 0 }, fine, fine0;
  uint8_t confirmed = 9;
  for (int i = 0; i < 61; i++) { ck[i] = 887550 + (uint32_t)i * 915; float f = (float)ck[i], x = 20 * (f / 916500 - 916500 / f); cd[i] = (int16_t)(-1000 * log10f(x * x / (4 + x * x) + 1e-5f)); }
  CHECK(gm_closeup(cd, ck, 61, &coarse, &fine, &confirmed) == GM_OK && confirmed == 1 && labs((long)fine.khz - 916500) < 100 && fine.depth > 3000 && fine.prom == 900, "a dip 0.16 %% from where the survey had it is confirmed and corrected (%u kHz)", (unsigned)fine.khz);
  margin("closeup_shift: a close-up confirms a dip", M_RATIO, (1500.0f / 915000 - GM.closeup_shift) / GM.closeup_shift);
  for (int i = 0; i < 61; i++) { float f = (float)ck[i], x = 20 * (f / 925000 - 925000 / f); cd[i] = (int16_t)(-1000 * log10f(x * x / (4 + x * x) + 1e-5f)); }
  CHECK(gm_closeup(cd, ck, 61, &coarse, &fine, &confirmed) == GM_OK && confirmed == 0 && fine.khz == 915000 && fine.depth == 1200, "one 1.1 %% away is not the survey's dip: not confirmed, the survey's figures stand");
  margin("closeup_shift: a close-up confirms a dip", M_RATIO, (10000.0f / 915000 - GM.closeup_shift) / GM.closeup_shift);
  for (int i = 0; i < 61; i++) cd[i] = 20;
  CHECK(gm_closeup(cd, ck, 61, &coarse, &fine, &confirmed) == GM_OK && confirmed == 0, "a flat close-up (the survey's dip was a spike): not confirmed");
  for (int i = 0; i < 61; i++) { float f = (float)ck[i], x = 20 * (f / 915000 - 915000 / f); cd[i] = (int16_t)(-1000 * log10f((0.324f + x * x) / (2.047f + x * x))); }
  CHECK(gm_closeup(cd, ck, 61, &coarse, &fine, &confirmed) == GM_OK && confirmed == 0, "a dip there but 4 dB shallower than the survey read (%d): not confirmed", cd[30]);
  margin("closeup_drop_cdb: a close-up confirms a dip", M_TRACE, (float)(coarse.depth - GM.closeup_drop_cdb - cd[30]));
  memset(&fine, 0x5A, sizeof fine);
  fine0 = fine;
  confirmed = 9;
  CHECK(gm_closeup(cd, ck, 4, &coarse, &fine, &confirmed) == GM_E_ARG && confirmed == 9 && !memcmp(&fine, &fine0, sizeof fine), "too few points: refused, nothing changed");
  end();

  begin("dip finder: two readings of one dip agree or do not (plan D7)");
  gm_dip_t a = { .khz = 915000, .lo_khz = 905000, .hi_khz = 925000, .depth = 1500 }, b = a;
  uint8_t steady = 9;
  b.khz = 917500;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 1, "0.27 %% apart: they agree");
  margin("tol_read: two readings agree", M_FREQ, 2500.0f / 916250 - GM.tol_read);
  b.khz = 918000;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 0, "0.33 %% apart with a 2:1 width of 2.2 %%: they do not (5 %% of that width is less than 0.3 %%)");
  margin("tol_read: two readings agree", M_FREQ, 3000.0f / 916500 - GM.tol_read);
  a.lo_khz = 865000; a.hi_khz = 965000;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 1, "the same with a 2:1 width of 11 %%: 5 %% of it is 5 MHz, and they agree");
  b.khz = 920300;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 0, "5.3 MHz apart: they do not");
  b.khz = 915000; b.depth = 1700;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 0, "the same place, a reflection of 0.178 and 0.141: more than %.2f apart", D(GM.steady_rho));
  margin("steady_rho: two readings agree", M_RHO, powf(10, -0.75f) - powf(10, -0.85f) - GM.steady_rho);
  b.depth = 1600;
  CHECK(gm_steady(&a, &b, &steady) == GM_OK && steady == 1, "0.178 and 0.158: they agree");
  margin("steady_rho: two readings agree", M_RHO, powf(10, -0.75f) - powf(10, -0.8f) - GM.steady_rho);
  end();
}

// Every function that can refuse: it says so, and leaves alone what it was to fill
static void t_refusals(void)
{
  begin("refusals: every entry point refuses what it cannot use and leaves its outputs untouched");
  const float nan = nanf(""), inf = INFINITY;
  gm_c_t o = { 0.6f, 0.1f }, s = { -0.5f, -0.2f }, l = { 0.02f, 0.01f }, m = { 0.3f, 0.3f }, bad_c = { nan, 0 }, inf_c = { 0, inf };
  gm_c_t g = { 7, 7 };
  gm_terms_t t, t0;
  memset(&t, 0x5A, sizeof t);
  t0 = t;
#define UNTOUCHED_G (g.re == 7 && g.im == 7)
  CHECK(gm_correct(bad_c, o, s, l, &g) == GM_E_NUMBER && gm_correct(m, o, inf_c, l, &g) == GM_E_NUMBER && UNTOUCHED_G, "gm_correct: a reading that is not a number");
  CHECK(gm_correct(m, o, o, l, &g) == GM_E_SINGULAR && gm_correct(m, o, s, o, &g) == GM_E_SINGULAR && gm_correct(m, o, s, s, &g) == GM_E_SINGULAR && UNTOUCHED_G, "gm_correct: two of the three parts read alike");
  gm_c_t tiny = { 1e-20f, 0 }, tiny2 = { -1e-20f, 0 }, zero = { 0, 0 };
  CHECK(gm_correct(zero, tiny, tiny2, zero, &g) == GM_E_SINGULAR && UNTOUCHED_G, "gm_correct: three parts that read as nothing");
  gm_c_t huge = { 1e30f, 1e30f }, huge2 = { -1e30f, 1e30f };
  CHECK(gm_correct(huge, huge, huge2, zero, &g) != GM_OK && UNTOUCHED_G, "gm_correct: readings too large to work with");
  CHECK(gm_correct(m, o, s, l, NULL) == GM_E_ARG, "gm_correct: nowhere to put the answer");
  // The reading that has no answer: where the correction's bottom line is nothing
  gm_c_t a = { o.re - l.re, o.im - l.im }, b = { s.re - l.re, s.im - l.im };
  cf pole = 2 * (a.re + I * a.im) * (b.re + I * b.im) / ((a.re + I * a.im) + (b.re + I * b.im));
  gm_c_t at_pole = { crealf(pole) + l.re, cimagf(pole) + l.im };
  CHECK(gm_correct(at_pole, o, s, l, &g) == GM_E_SINGULAR && UNTOUCHED_G, "gm_correct: a reading at the one point where the answer is infinite");
  CHECK(gm_cal_terms(o, o, l, &t) == GM_E_SINGULAR && gm_cal_terms(bad_c, s, l, &t) == GM_E_NUMBER && gm_cal_terms(o, s, l, NULL) == GM_E_ARG && !memcmp(&t, &t0, sizeof t), "gm_cal_terms");
  CHECK(gm_cal_terms(o, s, l, &t) == GM_OK && gm_cal_apply(&t, bad_c, &g) == GM_E_NUMBER && gm_cal_apply(NULL, m, &g) == GM_E_ARG && gm_cal_apply(&t, at_pole, &g) == GM_E_SINGULAR && UNTOUCHED_G, "gm_cal_apply");
  uint8_t flag = 9;
  float resid = 7;
  CHECK(gm_agree(bad_c, o, NULL, NULL, &flag) == GM_E_NUMBER && gm_agree(o, o, NULL, NULL, NULL) == GM_E_ARG && gm_agree(o, o, &o, NULL, &flag) == GM_E_ARG && gm_agree(o, o, NULL, &s, &flag) == GM_E_ARG &&
        gm_agree(o, o, &bad_c, &s, &flag) == GM_E_NUMBER && gm_agree(o, o, &o, &inf_c, &flag) == GM_E_NUMBER && flag == 9, "gm_agree");
  CHECK(gm_outlier(o, inf_c, s, NULL, NULL, &flag) == GM_E_NUMBER && gm_outlier(o, m, s, NULL, NULL, NULL) == GM_E_ARG && gm_outlier(o, m, s, &o, NULL, &flag) == GM_E_ARG &&
        gm_outlier(o, m, s, &o, &bad_c, &flag) == GM_E_NUMBER && flag == 9, "gm_outlier");
  CHECK(gm_offgrid(o, o, o, s, s, &resid, &flag) == GM_E_SINGULAR && gm_offgrid(o, bad_c, o, o, s, &resid, &flag) == GM_E_NUMBER && gm_offgrid(o, o, o, o, s, NULL, &flag) == GM_E_ARG && resid == 7 && flag == 9, "gm_offgrid");
  gm_c_t arr[4] = { o, o, o, bad_c };
  uint32_t k4[4] = { 100000, 100500, 101003, 101508 };
  CHECK(gm_cal_wrong_part(3, arr, arr, arr, k4, 3, &flag) == GM_E_ARG && gm_cal_wrong_part(2, arr, arr, NULL, k4, 3, &flag) == GM_E_ARG && gm_cal_wrong_part(1, arr, arr, NULL, k4, 0, &flag) == GM_E_ARG &&
        gm_cal_wrong_part(1, arr, arr, NULL, k4, 4, &flag) == GM_E_NUMBER && flag == 9, "gm_cal_wrong_part");
  gm_q_t q4[4] = { { 8192, 0 }, { 8192, 0 }, { 8192, 0 }, { 8192, 0 } }, q = { 7, 7 };
  CHECK(gm_cal_empty(q4, 3, grid, DEC, &flag) == GM_E_ARG && gm_cal_empty(q4, 4, grid, 0, &flag) == GM_E_ARG && gm_cal_empty(NULL, 4, grid, DEC, &flag) == GM_E_ARG && flag == 9, "gm_cal_empty");
  CHECK(gm_short_like(q4, 3, grid, DEC, &flag) == GM_E_ARG && gm_short_like(q4, 4, grid, 0, &flag) == GM_E_ARG && gm_same_reading(q4, NULL, 4, grid, DEC, &flag) == GM_E_ARG &&
        gm_same_reading(q4, q4, 4, grid + 600, DEC, &flag) == GM_E_ARG && flag == 9, "gm_short_like, gm_same_reading: too few points to judge by");
  gm_reading_t r, r0;
  uint16_t swr = 777;
  memset(&r, 0x5A, sizeof r);
  r0 = r;
  CHECK(gm_reading(bad_c, 50, &r) == GM_E_NUMBER && gm_reading(inf_c, 50, &r) == GM_E_NUMBER && gm_reading(m, 0, &r) == GM_E_ARG && gm_reading(m, 5000, &r) == GM_E_ARG && gm_reading(m, 50, NULL) == GM_E_ARG && !memcmp(&r, &r0, sizeof r), "gm_reading");
  CHECK(gm_reading(huge, 50, &r) == GM_E_NUMBER && gm_reading(huge, 75, &r) == GM_E_NUMBER && gm_reading(bad_c, 75, &r) == GM_E_NUMBER && gm_reading(inf_c, 75, &r) == GM_E_NUMBER && !memcmp(&r, &r0, sizeof r),
        "gm_reading: a reflection too large to square is refused, and the same whatever the reference");
  CHECK(gm_swr100_of_down(GM_DOWN_MAX + 1, &swr) == GM_E_ARG && gm_swr100_of_down(GM_DOWN_MIN - 1, &swr) == GM_E_ARG && gm_swr100_of_down(100, NULL) == GM_E_ARG && swr == 777, "gm_swr100_of_down");
  CHECK(gm_q_of(bad_c, &q) == GM_E_NUMBER && gm_q_of(m, NULL) == GM_E_ARG && q.re == 7 && q.im == 7 && gm_swr_word(99, &flag) == GM_E_ARG && flag == 9, "gm_q_of, gm_swr_word");
  int16_t d8[8] = { 100, 200, 300, 400, 300, 200, 100, 0 };
  CHECK(gm_swr_at(d8, grid, 8, grid[0] - 1, &swr) == GM_E_ARG && gm_swr_at(d8, grid, 8, grid[7] + 1, &swr) == GM_E_ARG && gm_swr_at(d8, grid, 1, grid[0], &swr) == GM_E_ARG && swr == 777, "gm_swr_at: a frequency outside the trace");
  gm_levels_t lv, lv0;
  memset(&lv, 0x5A, sizeof lv);
  lv0 = lv;
  CHECK(gm_levels(d8, grid, 0, &lv) == GM_E_ARG && gm_levels(d8, NULL, 8, &lv) == GM_E_ARG && !memcmp(&lv, &lv0, sizeof lv), "gm_levels");
  gm_dip_t da = { .khz = 915000 }, db = { .khz = 0 };
  CHECK(gm_steady(&da, &db, &flag) == GM_E_ARG && gm_steady(NULL, &da, &flag) == GM_E_ARG && flag == 9, "gm_steady");
  // The decisions: answers out of their range, a list that is no list
  static gm_dips_t dips;
  gm_fit_t fit = { 0, 0, 0 };
  gm_answers_t ans = { .whole = 1, .region = 2 };
  gm_id_t id, id0;
  gm_verdict_t v, v0;
  memset(&dips, 0, sizeof dips);
  memset(&id, 0x5A, sizeof id);
  memset(&v, 0x5A, sizeof v);
  id0 = id; v0 = v;
  memset(&lv, 0, sizeof lv);
  ans.region = 0;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_E_ARG, "gm_identify: no region");
  ans.region = 2; ans.shape = 10;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_E_ARG, "gm_identify: a shape there is not");
  ans.shape = 0; dips.n = GM_DIPS_MAX + 1; dips.found = 30;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_E_ARG && gm_retag(&dips) == GM_E_ARG, "gm_identify, gm_retag: more dips than a list holds");
  dips.n = dips.found = 2; dips.dip[0].khz = 915000; dips.dip[0].cls = GM_DIP_STRONG; dips.dip[1].khz = 900000; dips.dip[1].cls = GM_DIP_STRONG;
  CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_E_ARG && !memcmp(&id, &id0, sizeof id), "gm_identify: dips out of order");
  dips.dip[1].khz = 2745000; dips.dip[1].echo_of = 1;
  CHECK(gm_classify(&dips, 1, &ans, 6000000, &v) == GM_E_ARG && gm_classify(&dips, 2, &ans, 6000000, &v) == GM_E_ARG && gm_classify(&dips, -1, &ans, 6000000, &v) == GM_E_ARG &&
        !memcmp(&v, &v0, sizeof v), "gm_classify: no verdict on an echo, or on a dip that is not in the list");
  dips.dip[0].flags = GM_DF_EDGE;
  CHECK(gm_classify(&dips, 0, &ans, 6000000, &v) == GM_E_ARG && !memcmp(&v, &v0, sizeof v), "gm_classify: no verdict on a dip at the edge of the trace");
  // Tuning
  float mm = 7;
  CHECK(gm_cut_plain(880000, 3000001, &mm) == GM_E_ARG && gm_cut_plain(0, 915000, &mm) == GM_E_ARG && gm_cut_loaded(880000, 915000, 9, &mm) == GM_E_ARG && gm_cut_loaded(880000, 915000, 3001, &mm) == GM_E_ARG && mm == 7, "gm_cut_plain, gm_cut_loaded");
  gm_tune_in_t in = base_in();
  gm_tune_out_t out, out0;
  memset(&out, 0x5A, sizeof out);
  out0 = out;
  static const char *const what[] = { "no kind", "a target above 3 GHz", "an SWR below 1", "more cuts than a run holds", "a cut of nothing", "a confirmed cut of nearly the whole element",
                                      "a length that cannot be entered", "a dip at no frequency", "a touch result there is not" };
  for (int k = 0; k < 9; k++) {
    in = base_in();
    switch (k) {
      case 0: in.kind = 0; break;
      case 1: in.target_khz = 3000001; break;
      case 2: in.swr_t100 = 99; break;
      case 3: in.n_cuts = GM_CUTS_MAX + 1; break;
      case 4: in.n_cuts = 1; in.cut_mm10[0] = 0; in.was_khz[0] = 870000; break;
      case 5: in.n_cuts = 1; in.cut_mm10[0] = 760; in.was_khz[0] = 870000; break;   // (it was 81.9 mm long: 93 % of it)
      case 6: in.coil = 1; in.len_mm = 5; break;
      case 7: in.dip2.khz = 0; break;                                      // (said to have been found)
      default: in.touch = 3; break;
    }
    CHECK(gm_tune_decide(&in, &out) == GM_E_ARG && !memcmp(&out, &out0, sizeof out), "gm_tune_decide: %s", what[k]);
  }
  gm_touch_t t1 = { 1, 0, 150 }, t2 = { 1, 915000, 50 };
  CHECK(gm_touch_test(&t1, &t2, &flag) == GM_E_ARG && gm_touch_test(&t2, &t1, &flag) == GM_E_ARG && gm_touch_test(NULL, &t1, &flag) == GM_E_ARG && flag == 9, "gm_touch_test");
  end();

  begin("hygiene: two captures agree or not; the off-grid self-test");
  gm_c_t c1 = { 0.5f, 0 }, c2 = { 0.5075f, 0 }, c3 = { 0.5125f, 0 }, n1 = { 0.001f, 0 }, n2 = { 0.0018f, 0 }, n3 = { 0.0023f, 0 };
  // A raw reading has a scale only the unit knows: the same readings a tenth and ten times as large must be judged the same
  static const float scales[3] = { 1.0f, 0.1f, 10.0f };
  for (int k = 0; k < 3; k++) {
    float z = scales[k];
    gm_c_t full_o = { z, 0 }, full_s = { -z, 0 }, a1 = { c1.re * z, 0 }, a2 = { c2.re * z, 0 }, a3 = { c3.re * z, 0 }, b1 = { n1.re * z, 0 }, b2 = { n2.re * z, 0 }, b3 = { n3.re * z, 0 };
    CHECK(gm_agree(a1, a2, &full_o, &full_s, &flag) == GM_OK && flag == 1 && gm_agree(a1, a3, &full_o, &full_s, &flag) == GM_OK && flag == 0, "at %g times the scale: 1.5 %% apart agree, 2.4 %% do not", D(z));
    CHECK(gm_agree(b1, b2, &full_o, &full_s, &flag) == GM_OK && flag == 1 && gm_agree(b1, b3, &full_o, &full_s, &flag) == GM_OK && flag == 0,
          "at %g times the scale: small readings 0.0008 of a full reflection apart agree, 0.0013 do not (2 %% of 0.05)", D(z));
    CHECK(gm_agree(a1, a2, NULL, NULL, &flag) == GM_OK && flag == 1 && gm_agree(a1, a3, NULL, NULL, &flag) == GM_OK && flag == 0, "... and large ones the same while OPEN and SHORT are not stored");
  }
  CHECK(gm_agree(n1, n2, NULL, NULL, &flag) == GM_OK && flag == 0, "without OPEN and SHORT there is no floor: small readings are held to 2 %% of themselves");
  margin("agree_floor: two captures of a small reading", M_RATIO, (0.0008f - GM.agree_rel * GM.agree_floor) / (GM.agree_rel * GM.agree_floor));
  margin("agree_floor: two captures of a small reading", M_RATIO, (0.0013f - GM.agree_rel * GM.agree_floor) / (GM.agree_rel * GM.agree_floor));
  margin("agree_rel: two captures of one point", M_RATIO, (0.0075f / 0.5075f - GM.agree_rel) / GM.agree_rel);
  margin("agree_rel: two captures of one point", M_RATIO, (0.0125f / 0.5125f - GM.agree_rel) / GM.agree_rel);
  gm_c_t p0 = { 0.5f, 0.1f }, p1 = { 0.52f, 0.12f }, mid_ok = { 0.51f, 0.125f }, mid_bad = { 0.51f, 0.14f }, op = { 0.6f, 0 }, sh = { -0.6f, 0 };
  CHECK(gm_offgrid(p0, p1, mid_ok, op, sh, &resid, &flag) == GM_OK && flag == 1 && fabsf(resid - 0.0125f) < 1e-4f, "0.015 off the mean of its neighbours, 1.25 %% of |OPEN - SHORT|: passes (%.4f)", D(resid));
  CHECK(gm_offgrid(p0, p1, mid_bad, op, sh, &resid, &flag) == GM_OK && flag == 0 && fabsf(resid - 0.025f) < 1e-4f, "0.03 off, 2.5 %%: does not (%.4f)", D(resid));
  margin("offgrid_max: the self-test between two points", M_RATIO, (0.0125f - GM.offgrid_max) / GM.offgrid_max);
  margin("offgrid_max: the self-test between two points", M_RATIO, (0.025f - GM.offgrid_max) / GM.offgrid_max);
  end();
#undef UNTOUCHED_G
}

//------------------------------------------------------------------------------
// The document and the names
//------------------------------------------------------------------------------
static const char *len_names(unsigned mask, char *buf, size_t size)
{
  static const char *const names[5] = { "", "under 8 cm", "8-20 cm", "20-50 cm", "over 50 cm" };
  buf[0] = 0;
  for (int l = 1; l <= 4; l++) if (mask & GM_LEN(l)) snprintf(buf + strlen(buf), size - strlen(buf), "%s%s", buf[0] ? ", " : "", names[l]);
  return buf[0] ? buf : "-";
}
static const char *shape_names(unsigned mask, char *buf, size_t size)
{
  static const char *const names[10] = { "", "stick", "stub", "whip", "coil", "blade", "dome", "puck", "magnet whip", "other" };
  buf[0] = 0;
  for (int s = 1; s <= 9; s++) if (mask & GM_SH(s)) snprintf(buf + strlen(buf), size - strlen(buf), "%s%s", buf[0] ? ", " : "", names[s]);
  return buf[0] ? buf : "-";
}
// The document's rows, as the table in the source has them: thresholds first, then the families
enum { DOC_ROWS_MAX = 400, DOC_ROW_LEN = 900 };
static char doc_rows[DOC_ROWS_MAX][DOC_ROW_LEN];
static int doc_thresholds, doc_families;
static void make_doc(void)
{
  int n = 0;
#define GM_ROW_F(name, value, unit, decides, source) snprintf(doc_rows[n++], DOC_ROW_LEN, "| `%s` | %g | %s | %s | %s |", #name, D(GM.name), unit, decides, source);
#define GM_ROW_I(name, value, unit, decides, source) snprintf(doc_rows[n++], DOC_ROW_LEN, "| `%s` | %d | %s | %s | %s |", #name, (int)GM.name, unit, decides, source);
  GM_THRESHOLDS(GM_ROW_F, GM_ROW_I)
#undef GM_ROW_F
#undef GM_ROW_I
  doc_thresholds = n;
  int k = 0;
#define GM_ROW(band, use, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10, a11, a12, a13, a14, a15, a16, a17, a18, a19, source) { \
    const gm_family_t *m = &gm_families[k]; \
    char edges[80], r1[40], reg[16], fl[80], b1[60], b2[60], b3[80], b4[80], pair[8]; \
    snprintf(edges, sizeof edges, m->hi2 ? "%u-%u, %u-%u" : "%u-%u", (unsigned)m->lo, (unsigned)m->hi, (unsigned)m->lo2, (unsigned)m->hi2); \
    snprintf(r1, sizeof r1, m->r1_hi ? "%u-%u" : "-", (unsigned)m->r1_lo, (unsigned)m->r1_hi); \
    snprintf(reg, sizeof reg, "%s%s%s", m->regions & GM_R1 ? "1" : "", m->regions & GM_R2 ? "2" : "", m->regions & GM_R3 ? "3" : ""); \
    snprintf(fl, sizeof fl, "%s%s%s%s%s%s", m->flags & GM_FF_OHM75 ? "75 ohm " : "", m->flags & GM_FF_GROUND ? "ground " : "", m->flags & GM_FF_FOREIGN ? "foreign-line " : "", \
             m->flags & GM_FF_UHF ? "uhf-first " : "", m->flags & GM_FF_SERVICE ? "service " : "", m->flags & GM_FF_WIFI24 ? "wifi24 " : ""); \
    if (!fl[0]) snprintf(fl, sizeof fl, "- "); \
    fl[strlen(fl) - 1] = 0; \
    snprintf(pair, sizeof pair, m->partner >= 0 ? "%d" : "-", m->partner); \
    snprintf(doc_rows[n++], DOC_ROW_LEN, "| %d | `%s` | %s | %s | %s | %s | %s | %s | %s / %s | %d, %d, %d, %d, %d | %s / %s | %s |", k, band, use, edges, r1, reg, fl, pair, \
             len_names(m->len_fit, b1, sizeof b1), len_names(m->len_misfit, b2, sizeof b2), m->conn[0], m->conn[1], m->conn[2], m->conn[3], m->conn[4], \
             shape_names(m->shape_hi, b3, sizeof b3), shape_names(m->shape_lo, b4, sizeof b4), source); \
    k++; }
  GM_FAMILIES(GM_ROW)
#undef GM_ROW
  doc_families = k;
}
static void print_doc(void)
{
  make_doc();
  printf("| Name | Value | Unit | What it decides | Where the value comes from |\n|---|---|---|---|---|\n");
  for (int i = 0; i < doc_thresholds; i++) printf("%s\n", doc_rows[i]);
  printf("\n| # | Band | Use | Edges, kHz | In Region 1 | Regions | Marks | Pair with | Length fits / does not | Connector points | Shapes typical / common | Where it comes from |\n|---|---|---|---|---|---|---|---|---|---|---|---|\n");
  for (int i = 0; i < doc_families; i++) printf("%s\n", doc_rows[doc_thresholds + i]);
}

// Thresholds that no model case comes near: readings made for the purpose, one each side of each.
// (The cases built from models are the others; these are the rule alone.)
static gm_c_t at_angle(float size, float deg) { gm_c_t c = { size * cosf(deg * 0.0174532925f), size * sinf(deg * 0.0174532925f) }; return c; }
static gm_q_t q_of(gm_c_t c) { gm_q_t q = { (int16_t)lroundf(c.re * GM_Q_ONE), (int16_t)lroundf(c.im * GM_Q_ONE) }; return q; }
static void t_boundaries(void)
{
  enum { N = 117 };
  static uint32_t khz[N];
  static gm_q_t a[N], b[N];
  uint8_t flag = 9;
  for (int i = 0; i < N; i++) khz[i] = 100000 + (uint32_t)i * 25000;       // 100 MHz to 3 GHz, 25 MHz apart

  begin("boundary: a point far from both its neighbours is an outlier only if they agree with each other (outlier_min, outlier_skip)");
  {
    static const struct { float skip, away; int outlier; const char *why; } o[] = {
      { 0.04f, 0.12f, 1, "0.12 from both neighbours, which are 0.04 apart" }, { 0.01f, 0.05f, 0, "0.05 from both, which are 0.01 apart: too near to be one" },
      { 0.09f, 0.12f, 0, "0.12 from both, which are 0.09 apart: the curve bends there" } };
    for (unsigned k = 0; k < sizeof o / sizeof o[0]; k++) {
      // The distances are parts of what a full reflection reads, whatever the scale of the raw reading is
      static const float scales[3] = { 1.0f, 0.1f, 10.0f };
      for (int z = 0; z < 3; z++) {
        float x = scales[z];
        gm_c_t before = { 0.5f * x, 0 }, after = { (0.5f + o[k].skip) * x, 0 }, mid = { (0.5f + o[k].skip / 2) * x, sqrtf(o[k].away * o[k].away - o[k].skip * o[k].skip / 4) * x };
        gm_c_t full_o = { x, 0 }, full_s = { -x, 0 };
        CHECK(gm_outlier(before, mid, after, &full_o, &full_s, &flag) == GM_OK && flag == o[k].outlier, "%s, at %g times the scale: %s", o[k].why, D(x), o[k].outlier ? "an outlier" : "no outlier");
      }
      margin("outlier_min: a point far from both its neighbours", M_RATIO, (o[k].away - GM.outlier_min) / GM.outlier_min);
      if (o[k].away > GM.outlier_min) margin("outlier_skip: ... whose neighbours agree with each other", M_RATIO, (o[k].skip / o[k].away - GM.outlier_skip) / GM.outlier_skip);
    }
  }
  end();

  begin("boundary: the wrong part at the LOAD step (wp_near, wp_pair)");
  {
    static const struct { float sht, way; int verdict; const char *why; } w[] = {
      { -0.538f, 0.0f, GM_PART_OPEN_AGAIN, "OPEN and SHORT a clear pair (sum 0.30 of difference), the LOAD step reads as the OPEN" },
      { -0.2f, 0.0f, GM_PART_UNCLEAR, "OPEN and SHORT no clear pair (0.67): which part is wrong cannot be said" },
      { -0.538f, 0.35f, GM_PART_OK, "the LOAD step reads 0.35 of the way from OPEN to SHORT: not the OPEN again" } };
    static gm_c_t open[N], sht[N], load[N];
    for (unsigned k = 0; k < sizeof w / sizeof w[0]; k++) {
      for (int i = 0; i < N; i++) {
        gm_c_t o = { 1, 0 }, sh = { w[k].sht, 0 }, l = { 1 + w[k].way * (w[k].sht - 1), 0 };
        open[i] = o; sht[i] = sh; load[i] = l;
      }
      CHECK(gm_cal_wrong_part(2, open, sht, load, khz, N, &flag) == GM_OK && flag == w[k].verdict, "%s (verdict %d)", w[k].why, flag);
      float pair = (1 + w[k].sht) / (1 - w[k].sht);
      if (w[k].way == 0) margin("wp_pair: OPEN and SHORT were a clear pair", M_RATIO, (pair - GM.wp_pair) / GM.wp_pair);
      else margin("wp_near: the LOAD step reads as a part already used", M_RATIO, (w[k].way - GM.wp_near) / GM.wp_near);
    }
  }
  end();

  begin("boundary: which way the empty port points (empty_top_khz, empty_cos_min)");
  {
    // All of it comes back everywhere. 30 degrees off +1 counts as pointing that way, 60 degrees does not.
    static const struct { float lo_deg, mid_deg; int verdict; const char *why; } e[] = {
      { 60, 30, GM_EMPTY_OK, "towards +1 from 700 MHz to 1.5 GHz, 60 degrees off below and above: 27 of the 47 points that vote" },
      { 60, 60, GM_EMPTY_ODD, "60 degrees off everywhere: neither way" },
      { 30, 30, GM_EMPTY_OK, "30 degrees off everywhere below 1.5 GHz" } };
    for (unsigned k = 0; k < sizeof e / sizeof e[0]; k++) {
      int votes = 0, plus = 0;
      for (int i = 0; i < N; i++) {
        float deg = khz[i] < 700000 ? e[k].lo_deg : khz[i] < 1500000 ? e[k].mid_deg : 60;
        a[i] = q_of(at_angle(1, deg));
        if (khz[i] < 1500000) { votes++; plus += deg < 45; }
      }
      CHECK(gm_cal_empty(a, N, khz, 1, &flag) == GM_OK && flag == e[k].verdict, "%s (verdict %d)", e[k].why, flag);
      margin("empty_cos_min: the empty port's direction, more than half of the points", M_SHARE, (float)plus - (float)votes / 2);
    }
    margin("empty_cos_min: 30 degrees off counts, 60 degrees does not", M_RATIO, (0.8660f - GM.empty_cos_min) / GM.empty_cos_min);
    margin("empty_cos_min: 30 degrees off counts, 60 degrees does not", M_RATIO, (0.5f - GM.empty_cos_min) / GM.empty_cos_min);
  }
  end();

  begin("boundary: reads as a short, by the points below 375 MHz (short_top_khz, short_cos)");
  {
    static const struct { float deg; int is_short; const char *why; } h[] = {
      { 140, 1, "40 degrees off -1 below 375 MHz, towards +1 above" }, { 110, 0, "70 degrees off -1 below 375 MHz" } };
    for (unsigned k = 0; k < sizeof h / sizeof h[0]; k++) {
      for (int i = 0; i < N; i++) a[i] = q_of(at_angle(1, khz[i] < 375000 ? h[k].deg : 0));
      CHECK(gm_short_like(a, N, khz, 1, &flag) == GM_OK && flag == h[k].is_short, "%s: %s", h[k].why, h[k].is_short ? "a short" : "no short");
      margin("short_cos: reads as a short", M_RATIO, (-cosf(h[k].deg * 0.0174532925f) - GM.short_cos) / GM.short_cos);
    }
  }
  end();

  begin("boundary: the same reading as before, by the points below 1.5 GHz (same_top_khz, same_diff, same_pct)");
  {
    // What differs: `near` on the points below `split`, `far` on a share of them, and 0.5 everywhere above 1.5 GHz
    static const struct { float near, far; int far_pct; uint32_t alike_below; int same; const char *why; } m[] = {
      { 0.10f, 0.10f, 0, 1500000, 1, "0.10 apart below 1.5 GHz, far apart above" }, { 0.25f, 0.25f, 0, 1500000, 0, "0.25 apart below 1.5 GHz" },
      { 0.10f, 0.50f, 15, 1500000, 1, "0.10 apart at 85 % of the points below 1.5 GHz, 0.5 at the rest" }, { 0.10f, 0.50f, 40, 1500000, 0, "0.10 apart at 60 % of them" },
      { 0.10f, 0.10f, 0, 600000, 0, "0.10 apart below 600 MHz only, 0.5 from there up" } };
    for (unsigned k = 0; k < sizeof m / sizeof m[0]; k++) {
      int count = 0, alike = 0;
      for (int i = 0; i < N; i++) {
        float d = khz[i] >= m[k].alike_below ? 0.5f : (i * 37 % 100) < m[k].far_pct ? m[k].far : m[k].near;
        gm_c_t x = { 0.6f, 0.3f }, y = { 0.6f + d, 0.3f };
        a[i] = q_of(x); b[i] = q_of(y);
        if (khz[i] < 1500000) { count++; alike += d < 0.15f; }
      }
      CHECK(gm_same_reading(a, b, N, khz, 1, &flag) == GM_OK && flag == m[k].same, "%s: %s (%d of %d alike)", m[k].why, m[k].same ? "the same" : "not the same", alike, count);
      margin("same_diff, same_pct: the same as the reading with the antenna off, or as the empty port", M_SHARE, (float)alike - (float)(GM.same_pct * count) / 100);
      margin("same_diff: how far apart two readings of one point may be", M_RATIO, (m[k].near - GM.same_diff) / GM.same_diff);
    }
  }
  end();

  begin("boundary: evenly spaced dips, where the lowest must lie, and how close a cable's must be (comb_ratio_tol, ripple_spacing_khz)");
  {
    static gm_dips_t dips;
    static const struct { uint32_t first, step; int16_t depth; int comb, shape, outcome; const char *why; } c[] = {
      { 162000, 100000, 1200, GM_COMB_BELOW, 0, GM_ID_BELOW_100, "the lowest at 1.62 times the spacing (8 % off one and a half)" },
      { 172000, 100000, 1200, GM_COMB_NONE, 0, GM_ID_CABLE, "the lowest at 1.72 times the spacing (15 % off): no comb, and alike and 100 MHz apart, so the cable" },
      { 350000, 200000, 500, GM_COMB_NONE, 0, GM_ID_WEAK, "five alike 200 MHz apart: too far apart for a cable, unless the antenna is on one" },
      { 350000, 200000, 500, GM_COMB_NONE, GM_SHAPE_MAGNET, GM_ID_CABLE, "the same on a magnet base, which has a cable" },
      { 130000, 60000, 500, GM_COMB_NONE, 0, GM_ID_CABLE, "five alike 60 MHz apart" } };
    for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
      gm_fit_t fit = { 0, 0, 0 };
      gm_levels_t lv = { 0, 0, 0, 682, 85, c[k].depth, c[k].first };
      gm_answers_t ans = { .whole = 1, .region = 2, .shape = (uint8_t)c[k].shape };
      gm_id_t id;
      memset(&dips, 0, sizeof dips);
      for (int i = 0; i < 5; i++) {
        gm_dip_t d = { .khz = c[k].first + (uint32_t)i * c[k].step, .depth = c[k].depth, .cls = c[k].depth >= 1000 ? GM_DIP_STRONG : GM_DIP_WEAK, .idx = (uint16_t)(10 * i + 10) };
        dips.dip[i] = d;
      }
      dips.n = dips.found = 5;
      CHECK(gm_retag(&dips) == GM_OK && dips.comb == c[k].comb && dips.ripple, "%s: comb %d", c[k].why, dips.comb);
      CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK && id.outcome == c[k].outcome, "... %s (expected %s)", id_names[id.outcome], id_names[c[k].outcome]);
      float at = (float)c[k].first / (float)c[k].step;
      if (c[k].step == 100000) margin("comb_at_below with comb_ratio_tol: the main dip is below 100 MHz", M_RATIO, (fabsf(at - GM.comb_at_below) / GM.comb_at_below - GM.comb_ratio_tol) / GM.comb_ratio_tol);
      margin("ripple_spacing_khz: the spacing of a cable's dips", M_FREQ, ((float)c[k].step - (float)GM.ripple_spacing_khz) / (float)c[k].step);
    }
  }
  end();

  begin("boundary: a weak dip scores less (mult_weak_pct)");
  {
    static gm_dips_t dips;
    gm_dip_t d = { .khz = 915000, .depth = 500, .cls = GM_DIP_WEAK, .idx = 10 };
    gm_answers_t ans = { .whole = 1, .region = 2 };
    gm_verdict_t v;
    memset(&dips, 0, sizeof dips);
    dips.dip[0] = d; dips.n = dips.found = 1;
    CHECK(gm_retag(&dips) == GM_OK && gm_classify(&dips, 0, &ans, 6000000, &v) == GM_OK && v.n == 2 && v.family[0] == 10 && v.family[1] == 12 && v.meas[0] == 18 && v.meas[1] == 18 && v.conf == GM_CONF_NONE,
          "a 5 dB dip at 915 MHz: mobile phones and 915 MHz with 18 points each (0.4 of the 45 of a dip that is not weak), and no confidence word (%d listed, %d points)", v.n, v.n ? v.meas[0] : -1);
    dips.dip[0].depth = 1500; dips.dip[0].cls = GM_DIP_STRONG;
    CHECK(gm_classify(&dips, 0, &ans, 6000000, &v) == GM_OK && v.n && v.meas[0] == 45, "the same dip 15 dB deep: %d points", v.n ? v.meas[0] : -1);
  }
  end();

  begin("boundary: a dip at a third of the one followed counts if it is comparable, or a real dip of its own (third_rel_cdb, third_abs_cdb)");
  {
    static const struct { int16_t followed, low; int third; const char *why; } t[] = {
      { 800, 450, 1, "8 dB followed, 4.5 dB at a third: within 6 dB of it" }, { 2000, 500, 0, "20 dB followed, 5 dB at a third: neither comparable nor 6 dB deep" },
      { 3000, 700, 1, "30 dB followed, 7 dB at a third: a dip of its own" } };
    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
      gm_tune_in_t in = { .done = 1, .kind = GM_KIND_CUT, .cal_ok = 1, .first = 1, .have_dip = 1, .have_dip2 = 1, .target_khz = 915000, .swr_t100 = 300, .low_khz = 290000, .low_down = t[k].low };
      gm_tune_out_t out;
      in.dip.khz = in.dip2.khz = 870000; in.dip.depth = in.dip2.depth = t[k].followed; in.dip.lo_khz = in.dip2.lo_khz = 860000; in.dip.hi_khz = in.dip2.hi_khz = 880000;
      CHECK(gm_tune_decide(&in, &out) == GM_OK && (out.outcome == GM_T_THIRD) == t[k].third && (t[k].third || out.outcome == GM_T_CUT), "%s: %s", t[k].why, t_names[out.outcome]);
      if (t[k].low < GM.third_abs_cdb) margin("third_rel_cdb: a lower dip comparable to the one followed", M_TRACE, (float)(t[k].low - (t[k].followed - GM.third_rel_cdb)));
      margin("third_abs_cdb: a lower dip that is a dip of its own", M_TRACE, (float)(t[k].low - GM.third_abs_cdb));
    }
  }
  end();
}

// The dip finder where the grid is uneven, where the trace ends, and on a noisy broad dip
static int16_t model_down(float f, float mhz, float q) { float x = q * (f / mhz - mhz / f); return (int16_t)(-1000 * log10f(x * x / (4 + x * x) + 1e-6f) + 0.5f); }
static void t_finder_more(void)
{
  static int16_t down[GRID_N];
  static gm_dips_t dips;
  // Beside each frequency where the hardware changes something the grid has two or three points
  // packed within a few parts in 10,000. A fit that took them for neighbours would pin the centre there.
  begin("dip finder: a dip swept across each place where the grid's points crowd together is centred to 0.1 %");
  {
    static const float qs[4] = { 5, 10, 20, 40 };
    float worst = 0, worst_at = 0;
    int bad = 0, count = 0, crowded = 0;
    for (int i = 1; i < GRID_N; i++) if ((float)(grid[i] - grid[i - 1]) < 0.0006f * (float)grid[i]) crowded++;
    for (int e = 0; e < 7; e++) for (int step = -100; step <= 100; step++) {
      float mhz = hw_edges[e] * (1 + 0.0001f * (float)step), q = qs[(step + 100) % 4];
      for (int i = 0; i < GRID_N; i++) down[i] = model_down((float)grid[i] * 1e-3f, mhz, q);
      count++;
      if (gm_find_dips(down, grid, GRID_N, &dips) != GM_OK || dips.n != 1) { bad++; continue; }
      float err = fabsf((float)dips.dip[0].khz * 1e-3f - mhz) / mhz;
      if (err > worst) { worst = err; worst_at = mhz; }
      mix(dips.dip[0].khz);
    }
    CHECK(crowded >= 10, "the grid has %d steps of under 0.06 %% (the points packed beside a hardware step)", crowded);
    CHECK(!bad, "%d of %d were not found as one dip", bad, count);
    CHECK(worst < 1e-3f, "the worst centre is %.4f %% off, at %.2f MHz", D(worst * 100), D(worst_at));
  }
  end();
  begin("dip finder: the same through the measurement model, with its noise (to 0.2 % below 3 GHz, 0.5 % from there up)");
  {
    float worst = 0, worst_at = 0, worst_hi = 0, worst_hi_at = 0;
    int bad = 0, count = 0;
    rnd_seed(41);
    for (int e = 0; e < 7; e++) for (int step = -100; step <= 100; step += 4) {
      float mhz = hw_edges[e] * (1 + 0.0001f * (float)step);
      thing_t d = one_res(mhz, step & 4 ? 8 : 25, 60);
      count++;
      if (!read_trace(&kit_default, &d, grid, GRID_N, -1, 0, down, NULL) || gm_find_dips(down, grid, GRID_N, &dips) != GM_OK || dips.n != 1) { bad++; continue; }
      float err = fabsf((float)dips.dip[0].khz * 1e-3f - mhz) / mhz;
      if (e < 5 && err > worst) { worst = err; worst_at = mhz; }
      if (e >= 5 && err > worst_hi) { worst_hi = err; worst_hi_at = mhz; }
      mix(dips.dip[0].khz);
    }
    CHECK(!bad, "%d of %d were not found as one dip", bad, count);
    CHECK(worst < 2e-3f, "below 3 GHz the worst centre is %.4f %% off, at %.2f MHz", D(worst * 100), D(worst_at));
    CHECK(worst_hi < 5e-3f, "from 3 GHz up (points 1 %% apart, four times the noise) the worst is %.4f %% off, at %.2f MHz", D(worst_hi * 100), D(worst_hi_at));
  }
  end();

  begin("dip finder: the centre of a broad dip read with noise, from all the points within 1 dB of its bottom");
  {
    enum { RUNS = 3000 };
    static float err[RUNS];
    int bad = 0, n = 0;
    float worst = 0;
    rnd_seed(42);
    for (int k = 0; k < RUNS; k++) {
      float mhz = powf(10.0f, rnd_f(2.1f, 3.4f)), q = rnd_f(3, 8);
      for (int i = 0; i < GRID_N; i++) {
        float f = (float)grid[i] * 1e-3f, x = q * (f / mhz - mhz / f), y = x * x / (4 + x * x) + 0.02f;       // 17 dB at its bottom
        down[i] = (int16_t)lroundf(-1000 * log10f(y) + 4 * rnd_gauss());                                      // 0.04 dB of noise
      }
      if (gm_find_dips(down, grid, GRID_N, &dips) != GM_OK || dips.n != 1) { bad++; continue; }
      float e = fabsf((float)dips.dip[0].khz * 1e-3f - mhz) / mhz;
      err[n++] = e;
      if (e > worst) worst = e;
      mix(dips.dip[0].khz);
    }
    for (int i = 1; i < n; i++) { float v = err[i]; int j = i; while (j > 0 && err[j - 1] > v) { err[j] = err[j - 1]; j--; } err[j] = v; }
    CHECK(bad * 100 < RUNS, "%d of %d were not found as one dip", bad, RUNS);
    CHECK(n > 100 && err[n * 95 / 100] < 0.9e-3f && worst < 2.5e-3f, "19 of 20 centres are within %.4f %%, the worst is %.4f %% off (the points are 0.5 %% apart)", D(err[n * 95 / 100] * 100), D(worst * 100));
  }
  end();
  // Around 3 GHz the points go from 0.5 % to 1 % apart: those within 1 dB of a bottom there lie
  // unevenly to its two sides, and the fit must not lean towards the side with more of them
  begin("dip finder: a broad dip where the grid's step doubles is centred as well as anywhere");
  {
    float worst = 0, worst_at = 0;
    int bad = 0, count = 0;
    for (int mhz = 2850; mhz <= 3150; mhz += 3) for (int k = 0; k < 3; k++) {
      float q = 3.0f + 1.5f * (float)k;
      for (int i = 0; i < GRID_N; i++) { float f = (float)grid[i] * 1e-3f, x = q * (f / (float)mhz - (float)mhz / f); down[i] = (int16_t)lroundf(-1000 * log10f(x * x / (4 + x * x) + 0.02f)); }
      count++;
      if (gm_find_dips(down, grid, GRID_N, &dips) != GM_OK || dips.n != 1) { bad++; continue; }
      float e = fabsf((float)dips.dip[0].khz * 1e-3f - (float)mhz) / (float)mhz;
      if (e > worst) { worst = e; worst_at = (float)mhz; }
      mix(dips.dip[0].khz);
    }
    CHECK(!bad, "%d of %d were not found as one dip", bad, count);
    CHECK(worst < 8e-4f, "the worst centre is %.4f %% off, at %.0f MHz", D(worst * 100), D(worst_at));
  }
  end();

  begin("dip finder: a dip where the trace ends has its bottom in sight once the curve has come up 1 dB again (at either end)");
  for (int side = 0; side < 2; side++) for (int rise = 60; rise <= 160; rise += 100) {
    // The bottom is 6 points in from the end; at the end the curve is `rise` above it
    for (int i = 0; i < GRID_N; i++) {
      int d = (side ? GRID_N - 1 - i : i) - 6, v = d < 0 ? 1200 + d * rise / 6 : 1200 - d * 40;
      down[i] = (int16_t)(v < 100 ? 100 : v);
    }
    CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && dips.dip[0].idx == (side ? GRID_N - 7 : 6) && !(dips.dip[0].flags & GM_DF_EDGE) == (rise > GM.dip_fit_cdb),
          "at the %s of the trace, up by %d.%02d dB there: %s", side ? "top" : "bottom", rise / 100, rise % 100, dips.n == 1 && (dips.dip[0].flags & GM_DF_EDGE) ? "cut off" : "a dip with its bottom in sight");
    margin("dip_fit_cdb: the bottom of a dip where the trace ends is in sight", M_TRACE, (float)(rise - GM.dip_fit_cdb));
  }
  end();

  begin("dip finder: a flat bottom is one dip; a centre is never put outside the points it was fitted through, nor past where the bottom ends");
  {
    int at = 0, k750 = 0;
    // Three points equally deep
    for (int i = 0; i < GRID_N; i++) { int d = abs(i - 400) - 1; down[i] = (int16_t)(d <= 0 ? 1500 : 1500 - d * 60 < 100 ? 100 : 1500 - d * 60); }
    CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && dips.dip[0].khz > grid[399] && dips.dip[0].khz < grid[401], "a bottom of three equal points: %d dip(s), centred at %u kHz (the middle point is at %u)", dips.n, (unsigned)dips.dip[0].khz, (unsigned)grid[400]);
    mix(dips.dip[0].khz);
    // A cliff on one side and a slope on the other: the parabola through the bottom's five
    // points has its top half a step outside them, on the cliff's side
    for (int i = 0; i < GRID_N; i++) {
      int d = i - 400, v = d < 0 ? 1200 + d * 60 : 1500 - 5 * d - 5 * d * d;
      down[i] = (int16_t)(v < 100 ? 100 : v);
    }
    CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 1 && dips.dip[0].idx == 400 && dips.dip[0].khz == grid[400], "a cliff below the deepest point: centred at %u kHz, the deepest point being at %u", (unsigned)dips.dip[0].khz, (unsigned)grid[400]);
    // Two dips with one shallow point between them, where the grid has two points close together
    // (beside 750 MHz): the upper one's centre stays above that point
    for (int i = 0; i + 1 < GRID_N; i++) if (grid[i] < 750000 && grid[i + 1] >= 750000) k750 = i;
    for (int i = 0; i < GRID_N; i++) {
      int d = i - (k750 + 1), v = d == 0 ? 3000 : d == -1 ? 2000 : d == -2 ? 2990 : d < 0 ? 2990 + (d + 2) * 400 : 3000 - d * 500;
      down[i] = (int16_t)(v < 100 ? 100 : v);
    }
    CHECK(gm_find_dips(down, grid, GRID_N, &dips) == GM_OK && dips.n == 2 && grid[k750 + 1] - grid[k750] < 200, "two dips are found, either side of the two points %u kHz apart", (unsigned)(grid[k750 + 1] - grid[k750]));
    at = dips.n == 2 ? 1 : 0;
    CHECK(dips.dip[at].idx == k750 + 1 && dips.dip[at].khz >= grid[k750] && dips.dip[at].khz <= grid[k750 + 1] && dips.dip[0].khz < dips.dip[at].khz,
          "the upper dip, deepest at %u kHz, is centred at %u kHz: not below the shallow point at %u", (unsigned)grid[k750 + 1], (unsigned)dips.dip[at].khz, (unsigned)grid[k750]);
    mix(dips.dip[at].khz);
  }
  end();

  begin("dip finder: above 9 times the lowest strong dip only the evenly spaced dips of one antenna are its echoes");
  {
    static const struct { int n; float times[8]; int comb, echoes; const char *why; } c[] = {
      { 8, { 1, 3, 5, 7, 9, 11, 13, 15 }, GM_COMB_ANTENNA, 7, "a whip's dips to 15 times its main dip: all its echoes" },
      { 8, { 1, 3, 5, 7, 9, 11, 13, 15.4f }, GM_COMB_ANTENNA, 7, "the same with the last at 15.4 times: still one (no further off than a dip at 9 times may be)" },
      { 8, { 1, 3, 5, 7, 9, 11, 13, 15.7f }, GM_COMB_ANTENNA, 6, "the same with the last at 15.7 times: that one is not (0.7 off, where 0.63 is the most)" },
      { 2, { 1, 13 }, GM_COMB_NONE, 0, "two dips, one at 13 times the other: two antennas" },
      { 4, { 1, 11, 13, 15 }, GM_COMB_NONE, 0, "dips at 1, 11, 13 and 15 times: not evenly spaced, no echoes" },
      { 3, { 1, 9, 13 }, GM_COMB_NONE, 1, "dips at 1, 9 and 13 times: the one at 9 is an echo, the one at 13 is not" } };
    for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
      int echoes = 0;
      memset(&dips, 0, sizeof dips);
      for (int i = 0; i < c[k].n; i++) {
        gm_dip_t d = { .khz = (uint32_t)(180000 * c[k].times[i]), .depth = (int16_t)(1600 - 50 * i), .cls = GM_DIP_STRONG, .idx = (uint16_t)(10 * i + 10) };
        dips.dip[i] = d;
      }
      dips.n = dips.found = (uint8_t)c[k].n;
      CHECK(gm_retag(&dips) == GM_OK, "the list is taken");
      for (int i = 1; i < dips.n; i++) echoes += dips.dip[i].echo_of == 1;
      CHECK(dips.comb == c[k].comb && echoes == c[k].echoes, "%s (comb %d, %d echoes)", c[k].why, dips.comb, echoes);
      mix(dips.comb); mix((uint32_t)echoes);
    }
    margin("echo_tol at echo_last: an echo above 9 times", M_RATIO, (0.4f - GM.echo_tol * (float)GM.echo_last) / (GM.echo_tol * (float)GM.echo_last));
    margin("echo_tol at echo_last: an echo above 9 times", M_RATIO, (0.7f - GM.echo_tol * (float)GM.echo_last) / (GM.echo_tol * (float)GM.echo_last));
  }
  end();

  begin("dip finder: main dip below 100 MHz with the lowest dip in sight at 2.5 or 3.5 spacings, if the echo below it would be out of sight");
  {
    static const struct { uint32_t first, step; int comb; uint32_t main_khz; const char *why; } c[] = {
      { 150000, 60000, GM_COMB_BELOW, 30000, "150, 210, 270, 330 MHz: the lowest at 2.5 spacings, the echo below it at 90 MHz: the main dip is at 30 MHz" },
      { 250000, 100000, GM_COMB_NONE, 0, "250, 350, 450, 550 MHz: the echo below would be at 150 MHz, in sight, and is not there" },
      { 133000, 38000, GM_COMB_BELOW, 19000, "133, 171, 209, 247 MHz: the lowest at 3.5 spacings, the echo below it at 95 MHz: the main dip is at 19 MHz" },
      { 171000, 38000, GM_COMB_NONE, 0, "171, 209, 247, 285 MHz: at 4.5 spacings, which is not looked for" },
      { 160000, 60000, GM_COMB_NONE, 0, "160, 220, 280, 340 MHz: the lowest 10 MHz off 2.5 spacings (more than a tenth of one and a half)" } };
    for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
      memset(&dips, 0, sizeof dips);
      for (int i = 0; i < 4; i++) {
        gm_dip_t d = { .khz = c[k].first + (uint32_t)i * c[k].step, .depth = (int16_t)(1600 - 150 * i), .cls = GM_DIP_STRONG, .idx = (uint16_t)(10 * i + 10) };
        dips.dip[i] = d;
      }
      dips.n = dips.found = 4;
      CHECK(gm_retag(&dips) == GM_OK && dips.comb == c[k].comb && dips.main_khz == c[k].main_khz, "%s (comb %d, main dip %u kHz)", c[k].why, dips.comb, (unsigned)dips.main_khz);
      mix(dips.comb); mix(dips.main_khz);
    }
    margin("tune_lo_khz: the echo below the lowest dip would be in sight", M_FREQ, (90000.0f - (float)GM.tune_lo_khz) / 90000.0f);
    margin("tune_lo_khz: the echo below the lowest dip would be in sight", M_FREQ, (95000.0f - (float)GM.tune_lo_khz) / 95000.0f);
    margin("tune_lo_khz: the echo below the lowest dip would be in sight", M_FREQ, (150000.0f - (float)GM.tune_lo_khz) / 150000.0f);
    margin("comb_at_below with comb_ratio_tol: the main dip is below 100 MHz", M_RATIO, (10000.0f / 60000 - GM.comb_ratio_tol * GM.comb_at_below) / (GM.comb_ratio_tol * GM.comb_at_below));
  }
  end();
}

// Things that are no antenna, traces that end before a dip does, and what an adapter left off does
static void t_cables_and_ends(void)
{
  static idres_t r;
  // An open-ended lead sends everything back, turned by its length: below 375 MHz the mean of its
  // points can point at -1, as a short's does, while the points themselves point every way
  static const struct { float ns; const char *name; } lead[] = {
    { 1.5f, "identify: an open-ended lead of 30 cm (not a short: its points below 375 MHz point every way)" },
    { 2.25f, "identify: an open-ended lead of 45 cm (not a short)" },
    { 6.5f, "identify: an open-ended lead of 1.3 m (not a short)" } };
  for (unsigned k = 0; k < sizeof lead / sizeof lead[0]; k++) {
    idcase_t c = { .name = lead[k].name, .dev = { .kind = DV_CABLE, .cab_ns = lead[k].ns, .cab_z = 50, .cab_db = 0.1f } };
    begin(c.name);
    expect_identify(&c, GM_ID_NO_DIP, &r);
    if (r.ok) CHECK(!r.ans.short_like && r.short_each * 100 < 60 * r.short_count, "%d of its %d points below 375 MHz point at -1, and their mean does to %.2f", r.short_each, r.short_count, D(r.short_cos));
    end();
  }
  idcase_t behind = { .name = "identify: a short behind a 5 cm adapter (still a short)", .dev = { .kind = DV_SHORT, .line_ns = 0.25f }, .ans = { .adapter = GM_ADAPTER_ON } };
  begin(behind.name);
  expect_identify(&behind, GM_ID_SHORT, &r);
  if (r.ok) CHECK(r.short_each * 100 >= 90 * r.short_count, "%d of its %d points below 375 MHz point at -1", r.short_each, r.short_count);
  end();

  // A match with no dip to name: a long thin cable, and an antenna matched over more than an octave
  static const struct { thing_t dev; const char *name; } flat[] = {
    { { .kind = DV_NOTHING, .line_ns = 25, .line_db = 3 }, "identify: 5 m of thin cable, open at its end (a match that only grows with frequency: no verdict)" },
    { { .kind = DV_NOTHING, .line_ns = 20, .line_db = 2 }, "identify: 4 m of thin cable, open at its end (no verdict)" },
    { { .kind = DV_RES, .n_res = 1, .res = { { 1500, 0.6f, 70 } } }, "identify: matched from 700 MHz to 3 GHz (no dip to name, though 15 dB deep at its best)" },
    { { .kind = DV_RES, .n_res = 1, .res = { { 900, 0.5f, 120 } } }, "identify: 7 dB at best, and flat (not NO CLEAR DIP, which says most comes back)" },
    { { .kind = DV_RES, .n_res = 1, .res = { { 5975, 10, 70 } } }, "identify: a dip whose bottom is at the end of the trace (no verdict on it)" } };
  for (unsigned k = 0; k < sizeof flat / sizeof flat[0]; k++) {
    idcase_t c = { .name = flat[k].name, .dev = flat[k].dev };
    begin(c.name);
    expect_identify(&c, GM_ID_DEEP_NO_DIP, &r);
    if (r.ok) {
      CHECK((r.id.gates & GM_G_DEEP) && !(r.id.gates & (GM_G_DIP | GM_G_WEAK)) && r.id.down == r.lv.best && r.id.khz == r.lv.best_khz && r.lv.best >= GM.dip_min_cdb,
            "the best spot is given with it: %d (0.01 dB) down at %u kHz", r.id.down, (unsigned)r.id.khz);
      margin("dip_min_cdb: a match with no dip to name, not NO CLEAR DIP", M_TRACE, (float)(r.lv.best - GM.dip_min_cdb));
    }
    end();
  }
  // The same in figures: a ripple on a slope whose 2:1 width runs from 1.55 to 6 GHz is no dip to name
  begin("identify: a dip more than an octave wide gets no verdict, and no band scores for lying inside it");
  {
    static gm_dips_t dips;
    gm_dip_t d = { .khz = 4598000, .lo_khz = 1554000, .hi_khz = 6000000, .depth = 1200, .cls = GM_DIP_STRONG, .flags = GM_DF_HIGH, .idx = 600 };
    gm_fit_t fit = { 0, 0, 0 };
    gm_levels_t lv = { 0, 0, 0, 682, 85, 1200, 4598000 };
    gm_answers_t ans = { .whole = 1, .region = 2 };
    gm_id_t id;
    gm_verdict_t v;
    memset(&dips, 0, sizeof dips);
    dips.dip[0] = d; dips.n = dips.found = 1;
    CHECK(gm_retag(&dips) == GM_OK && gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK && id.outcome == GM_ID_DEEP_NO_DIP, "1554 to 6000 MHz wide: %s", id_names[id.outcome]);
    CHECK(gm_classify(&dips, 0, &ans, 6000000, &v) == GM_OK && v.n == 0, "asked all the same, the classifier lists %d bands for a dip at 4598 MHz (GPS at 1575 MHz lies inside its width)", v.n);
    dips.dip[0].lo_khz = 3100000;
    CHECK(gm_identify(&fit, &dips, &lv, &ans, &id) == GM_OK && id.outcome == GM_ID_VERDICT, "3100 to 6000 MHz wide: %s", id_names[id.outcome]);
    CHECK(gm_classify(&dips, 0, &ans, 6000000, &v) == GM_OK && v.n == 2 && v.family[0] == 18 && v.meas[0] == GM.score_window && v.family[1] == 19 && v.meas[1] == GM.score_window, "... and the 3.5 GHz and the 5 GHz band, inside it, score for that (%d listed)", v.n);
    margin("dip_wide_ratio: a dip too wide to name", M_RATIO, (6000.0f / 1554 - GM.dip_wide_ratio) / GM.dip_wide_ratio);
    margin("dip_wide_ratio: a dip too wide to name", M_RATIO, (6000.0f / 3100 - GM.dip_wide_ratio) / GM.dip_wide_ratio);
  }
  end();

  // A dip near the top of the trace: its bottom is in sight once the far side has come up 1 dB
  idcase_t top = { .name = "identify: a dip at 5.9 GHz, the far side up by 2 dB where the trace ends (a verdict)", .dev = one_res(5900, 8, 70) };
  begin(top.name);
  expect_identify(&top, GM_ID_VERDICT, &r);
  if (r.ok && r.have_v) {
    const gm_dip_t *d = &r.dips.dip[r.id.best];
    int rise = d->depth - r.down[GRID_N - 1];
    CHECK(!(d->flags & GM_DF_EDGE) && labs((long)d->khz - 5900000) < 12000 && r.v.n && r.v.family[0] == 19, "at %u kHz, not marked as cut off, first family %s", (unsigned)d->khz, r.v.n ? fam_name(r.v.family[0]) : "none");
    CHECK(rise > GM.dip_fit_cdb + 50 && rise < GM.dip_prom_cdb - 50, "the trace ends %d (0.01 dB) above its bottom: more than dip_fit_cdb, less than a dip must stand out by", rise);
    margin("dip_fit_cdb: the bottom of a dip where the trace ends is in sight", M_TRACE, (float)(rise - GM.dip_fit_cdb));
  }
  end();

  // Main dip below 100 MHz, further down than a third of the lowest dip in sight
  static const struct { float mhz; int at2; const char *name; } below[] = {
    { 30, 5, "identify: a whip for 30 MHz (the lowest dip in sight is its fifth: main dip below 100 MHz)" },
    { 18, 7, "identify: a whip for 18 MHz (the lowest dip in sight is its seventh)" } };
  for (unsigned k = 0; k < sizeof below / sizeof below[0]; k++) {
    idcase_t c = { .name = below[k].name, .dev = whip(below[k].mhz, 0.3f), .ans = { .shape = GM_SHAPE_WHIP } };
    begin(c.name);
    expect_identify(&c, GM_ID_BELOW_100, &r);
    if (r.ok) CHECK(r.dips.comb == GM_COMB_BELOW && labs((long)r.dips.main_khz - (long)(below[k].mhz * 1000)) < 400 && labs((long)r.dips.first_khz - (long)(below[k].mhz * 1000 * (float)below[k].at2)) < 1500,
                    "the lowest dip is at %u kHz, the main dip reckoned at %u kHz", (unsigned)r.dips.first_khz, (unsigned)r.dips.main_khz);
    end();
  }

  // Echoes: above 9 times the lowest strong dip only the dips of one antenna's comb are echoes
  idcase_t two = { .name = "identify: 433.9 MHz and 5.64 GHz, 13 times it (two antennas in one: the upper dip is no echo)", .dev = two_res(433.9f, 12, 5640, 8) };
  begin(two.name);
  expect_identify(&two, GM_ID_VERDICT, &r);
  if (r.ok) CHECK(r.dips.n == 2 && !r.dips.dip[1].echo_of && !(r.dips.dip[1].flags & GM_DF_PAIR) && fabsf((float)r.dips.dip[1].khz / (float)r.dips.dip[0].khz - 13) < 0.2f,
                  "%d dips, the upper at %.2f times the lower, echo of %d", r.dips.n, r.dips.n > 1 ? D((float)r.dips.dip[1].khz / (float)r.dips.dip[0].khz) : 0, r.dips.n > 1 ? r.dips.dip[1].echo_of : -1);
  end();
  idcase_t long_comb = { .name = "identify: a low-loss whip at 146 MHz (its dips at 11 times and more are still its echoes)", .dev = whip(146, 0.2f), .ans = { .shape = GM_SHAPE_WHIP } };
  begin(long_comb.name);
  expect_identify(&long_comb, GM_ID_VERDICT, &r);
  if (r.ok) {
    int high = 0, loose = 0;
    for (int i = 1; i < r.dips.n; i++) {
      if (r.dips.dip[i].flags & (GM_DF_EDGE | GM_DF_PAIR)) continue;
      if ((float)r.dips.dip[i].khz > 10.0f * (float)r.dips.dip[0].khz) high++;
      if (!r.dips.dip[i].echo_of) loose++;
    }
    CHECK(r.dips.comb == GM_COMB_ANTENNA && high >= 5 && !loose, "%d dips above 10 times the main dip, %d dips that are no echo of it", high, loose);
  }
  end();

  // A hole-and-nut plug with its adapter left off: the pins do not touch, whatever is read
  idcase_t gap = { .name = "identify: a hole-and-nut plug without its adapter that still shows a dip (a verdict, flagged, with no confidence word)", .dev = one_res(5500, 8, 50),
                   .ans = { .adapter = GM_ADAPTER_LEFT_OFF, .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_DOME, .length = 1 } };
  begin(gap.name);
  expect_identify(&gap, GM_ID_VERDICT, &r);
  if (r.ok && r.have_v) {
    gm_verdict_t v;
    gm_answers_t a = r.ans;
    gm_id_t id;
    CHECK((r.id.gates & GM_G_NO_ADAPTER) && r.v.conf == GM_CONF_NONE && r.v.total[0] >= GM.likely_total, "flagged, total %d, word %d", r.v.total[0], r.v.conf);
    a.adapter = GM_ADAPTER_ON;
    CHECK(gm_classify(&r.dips, r.id.best, &a, grid[GRID_N - 1], &v) == GM_OK && v.conf == GM_CONF_LIKELY && v.total[0] == r.v.total[0], "the same reading with the adapter on: LIKELY (word %d)", v.conf);
    CHECK(gm_identify(&r.fit, &r.dips, &r.lv, &a, &id) == GM_OK && !(id.gates & GM_G_NO_ADAPTER) && id.outcome == GM_ID_VERDICT, "... and no flag");
    a.adapter = GM_ADAPTER_LEFT_OFF; a.connector = GM_CONN_PIN_NUT;
    CHECK(gm_identify(&r.fit, &r.dips, &r.lv, &a, &id) == GM_OK && !(id.gates & GM_G_NO_ADAPTER), "a pin-and-nut plug needs none: no flag");
  }
  end();

  // A pair whose other dip is above 3 GHz is never more than LIKELY
  idcase_t pair = { .name = "identify: 2.44 and 5.5 GHz on a stick with a hole-and-nut plug (LIKELY: half of the pair is read above 3 GHz)", .dev = two_res(2440, 8, 5500, 6),
                    .ans = { .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_STICK, .adapter = GM_ADAPTER_ON } };
  pair.dev.line_ns = 0.09f;
  begin(pair.name);
  expect_identify(&pair, GM_ID_VERDICT, &r);
  if (r.ok && r.have_v) {
    static gm_dips_t alone;
    gm_verdict_t v;
    CHECK(r.v.head == GM_HEAD_AND && r.v.conf == GM_CONF_LIKELY && !(r.dips.dip[r.id.best].flags & GM_DF_HIGH), "the headline is both dips, the verdict is on the lower, the word is %d", r.v.conf);
    alone = r.dips;
    alone.n = alone.found = 1;
    alone.dip[0] = r.dips.dip[r.id.best];
    CHECK(gm_retag(&alone) == GM_OK && gm_classify(&alone, 0, &r.ans, grid[GRID_N - 1], &v) == GM_OK && v.conf == GM_CONF_VERY && v.head == GM_HEAD_ONE, "the lower dip alone, with the same answers: VERY LIKELY (word %d)", v.conf);
  }
  end();
}

// One strong dip, as the classifier is given it
static int classify_one(uint32_t khz, uint32_t half_width, gm_answers_t a, gm_verdict_t *v)
{
  static gm_dips_t dips;
  gm_dip_t d = { .khz = khz, .depth = 1500, .cls = GM_DIP_STRONG, .idx = 10 };
  if (half_width) { d.lo_khz = khz - half_width; d.hi_khz = khz + half_width; }
  a.whole = 1;
  memset(&dips, 0, sizeof dips);
  dips.dip[0] = d; dips.n = dips.found = 1;
  return gm_retag(&dips) == GM_OK && gm_classify(&dips, 0, &a, 6000000, v) == GM_OK;
}
static int listed_at(const gm_verdict_t *v, int k) { for (int j = 0; j < v->n; j++) if (v->family[j] == k) return j; return -1; }

static void t_classifier_more(void)
{
  gm_verdict_t v;
  begin("classifier: no confidence word when another band has as many points, unless the region tells the two apart");
  {
    gm_answers_t a = { .region = 2, .length = 3 };
    CHECK(classify_one(223000, 0, a, &v) && v.n >= 2 && v.family[0] == 3 && v.family[1] == 4 && v.total[0] == v.total[1] && v.total[0] >= GM.likely_total && v.conf == GM_CONF_NONE && v.also == 4,
          "223 MHz in Region 2: DAB and VHF TV, and 1.25 m ham radio, with %d points each: no word (%d)", v.total[0], v.conf);
    a.region = 1;
    CHECK(classify_one(223000, 0, a, &v) && v.n >= 2 && v.family[0] == 3 && v.family[1] == 4 && v.total[0] == v.total[1] && v.conf == GM_CONF_LIKELY,
          "in Region 1, where there is no 1.25 m band: LIKELY (%d), with the same points", v.conf);
    a.region = 2; a.length = 0;
    CHECK(classify_one(915000, 0, a, &v) && v.n >= 2 && v.total[0] == v.total[1] && v.conf == GM_CONF_NONE, "915 MHz in Region 2 with no answers: no word");
    a.connector = GM_CONN_PIN_NUT; a.length = 2;
    CHECK(classify_one(915000, 0, a, &v) && v.n >= 2 && v.total[0] > v.total[1] && v.conf == GM_CONF_LIKELY, "with a pin-and-nut plug, a hand long: 915 MHz leads by %d and is LIKELY", v.total[0] - v.total[1]);
  }
  end();
  begin("classifier: a pair of dips both below 3 GHz can be VERY LIKELY (only a dip from 3 GHz up holds a pair to LIKELY)");
  {
    static gm_dips_t dips;
    gm_dip_t lo = { .khz = 146000, .depth = 1500, .cls = GM_DIP_STRONG, .idx = 10 }, hi = { .khz = 438000, .depth = 1400, .cls = GM_DIP_STRONG, .idx = 200 };
    gm_answers_t a = { .whole = 1, .region = 2, .shape = GM_SHAPE_WHIP, .length = 3 };
    memset(&dips, 0, sizeof dips);
    dips.dip[0] = lo; dips.dip[1] = hi; dips.n = dips.found = 2;
    CHECK(gm_retag(&dips) == GM_OK && gm_classify(&dips, 0, &a, 6000000, &v) == GM_OK && v.head == GM_HEAD_AND && v.n && v.family[0] == 1 && v.conf == GM_CONF_VERY,
          "146 and 438 MHz on a whip of 20 to 60 cm: 2 m and 70 cm, word %d (total %d, the next %d)", v.conf, v.n ? v.total[0] : 0, v.n > 1 ? v.total[1] : 0);
  }
  end();
  begin("classifier: 'Could also be' names the band with the most points after the first, wherever it stands in the list");
  {
    gm_answers_t a = { .region = 1, .connector = GM_CONN_PIN_NUT, .shape = GM_SHAPE_COIL, .length = 1 };
    int at = classify_one(441000, 0, a, &v) ? listed_at(&v, 6) : -1;
    CHECK(at >= 2 && v.family[0] == 5 && v.family[1] == 7 && v.total[at] > v.total[1] && v.total[at] > v.total[0] && v.also == 6 && v.conf == GM_CONF_NONE,
          "a 433 MHz coil that reads 441 MHz in Region 1: 70 cm and PMR446 come first by the plan's order, 433 MHz has the most points (%d against %d) and is the one named (%s)",
          at >= 0 ? v.total[at] : -1, v.total[0], fam_name(v.also));
    a.shape = 0; a.connector = 0; a.length = 0; a.region = 2;
    CHECK(classify_one(146000, 0, a, &v) && v.n == 3 && v.also == v.family[1] && v.total[0] - v.total[1] == 15, "146 MHz: the second is 15 points behind and is named");
    margin("also_within: 'Could also be'", M_SHARE, (float)(GM.also_within - 15));
  }
  end();
  begin("classifier: a length that does not fit takes 15 points off, and that can decide which band is first");
  {
    gm_answers_t a = { .region = 2 };
    CHECK(classify_one(915000, 0, a, &v) && v.n >= 2 && v.family[0] == 10 && v.family[1] == 12 && v.total[0] == 45 && v.total[1] == 45, "915 MHz with no length given: mobile phones first, by the table's order (%d and %d points)", v.total[0], v.total[1]);
    a.length = 4;
    CHECK(classify_one(915000, 0, a, &v) && v.n >= 2 && v.family[0] == 12 && v.family[1] == 10 && v.total[0] == 45 && v.total[1] == 45 - GM.prior_length,
          "longer than 60 cm: 915 MHz first with %d, mobile phones %d", v.total[0], v.total[1]);
  }
  end();
  begin("classifier: in Region 1 the 2 m band ends at 146 MHz (a band at home comes before one that is not, at equal points)");
  {
    gm_answers_t a = { .region = 1 };
    CHECK(classify_one(145000, 20000, a, &v) && v.n >= 2 && v.family[0] == 1 && v.family[1] == 2 && v.total[0] == v.total[1], "a wide dip at 145 MHz: 2 m first (%s)", v.n ? fam_name(v.family[0]) : "none");
    CHECK(classify_one(147000, 20000, a, &v) && v.n >= 2 && v.family[0] == 2 && v.family[1] == 1 && v.total[0] == v.total[1], "at 147 MHz: business and marine radio first (%s)", v.n ? fam_name(v.family[0]) : "none");
    a.region = 2;
    CHECK(classify_one(147000, 20000, a, &v) && v.n >= 2 && v.family[0] == 1 && v.family[1] == 2, "at 147 MHz in Region 2: 2 m first (%s)", v.n ? fam_name(v.family[0]) : "none");
    margin("a band's Region 1 edges: where it is at home", M_FREQ, 1000.0f / 146000);
  }
  end();
  begin("classifier: how far above a band a dip lies is measured against the band's top edge");
  {
    gm_answers_t a = { .region = 2 };
    int at = classify_one(711350, 0, a, &v) ? listed_at(&v, 9) : -1;
    CHECK(at >= 0 && v.meas[at] == GM.score_near, "711.35 MHz is 2.5 %% above the TV band's top (694 MHz): %d points, score_near is %d", at >= 0 ? v.meas[at] : -1, (int)GM.score_near);
    margin("near_rel: just outside a band", M_FREQ, 0.025f - GM.near_rel);
    margin("near_rel: just outside a band", M_FREQ, (711350.0f - 694000) / 470000 - GM.near_rel);
  }
  end();
  begin("classifier: 'No dip seen from 5 to 6 GHz' only of a survey that covered all of it");
  {
    static gm_dips_t dips;
    gm_dip_t d = { .khz = 2440000, .depth = 1500, .cls = GM_DIP_STRONG, .idx = 10 };
    gm_answers_t a = { .whole = 1, .region = 2, .connector = GM_CONN_HOLE_NUT, .shape = GM_SHAPE_STICK };
    memset(&dips, 0, sizeof dips);
    dips.dip[0] = d; dips.n = dips.found = 1;
    CHECK(gm_retag(&dips) == GM_OK && gm_classify(&dips, 0, &a, 6000000, &v) == GM_OK && v.n && v.family[0] == 17 && v.no_dip_5g, "a survey to 6 GHz: said");
    CHECK(gm_classify(&dips, 0, &a, 5500000, &v) == GM_OK && !v.no_dip_5g, "a survey that ended at 5.5 GHz: not said");
    CHECK(gm_classify(&dips, 0, &a, 5999999, &v) == GM_OK && !v.no_dip_5g, "... at 5999.999 MHz: not said");
  }
  end();
}

// The checks of a calibration and of a reading, each at the figure where it tips
static void t_checks_more(void)
{
  static gm_c_t open[100], sht[100], load[100];
  static uint32_t khz[100];
  uint8_t flag = 9;
  begin("wrong part: more than half of the points must say so (40 % do not, 60 % do)");
  for (int share = 40; share <= 60; share += 20) {
    for (int i = 0; i < 100; i++) {
      gm_c_t plus = { 1, 0 }, minus = { -1, 0 }, small = { 0.02f, 0.01f };
      khz[i] = 100000 + (uint32_t)i * 10000;
      open[i] = plus;
      sht[i] = (i * 37) % 100 < share ? small : minus;                     // at that share of the points the SHORT step read next to nothing
      load[i] = small;
    }
    CHECK(gm_cal_wrong_part(1, open, sht, NULL, khz, 100, &flag) == GM_OK && flag == (share > 50 ? GM_PART_LOAD_HERE : GM_PART_OK), "%d %% of the points read like a load at the SHORT step: verdict %d", share, flag);
    for (int i = 0; i < 100; i++) {
      gm_c_t plus = { 1, 0 }, minus = { -1, 0 }, small = { 0.02f, 0.01f };
      sht[i] = minus;
      load[i] = (i * 37) % 100 < share ? plus : small;                     // ... and here the LOAD step read as the OPEN had
    }
    CHECK(gm_cal_wrong_part(2, open, sht, load, khz, 100, &flag) == GM_OK && flag == (share > 50 ? GM_PART_OPEN_AGAIN : GM_PART_OK), "%d %% of the points read like the OPEN at the LOAD step: verdict %d", share, flag);
    margin("wrong part: more than half of the points", M_SHARE, (float)(share - 50));
  }
  end();

  begin("wrong part: two readings of one size are the same part only if they point the same way");
  for (int deg = 87; deg <= 93; deg += 6) {
    for (int i = 0; i < 100; i++) { gm_c_t plus = { 1, 0 }; khz[i] = 100000 + (uint32_t)i * 10000; open[i] = plus; sht[i] = at_angle(1.05f, (float)deg); }
    CHECK(gm_cal_wrong_part(1, open, sht, NULL, khz, 100, &flag) == GM_OK && flag == (deg < 90 ? GM_PART_OPEN_AGAIN : GM_PART_UNCLEAR), "the SHORT step read %d degrees from the OPEN step, as large: verdict %d", deg, flag);
    margin("wrong part: the same part twice points the same way", M_RATIO, cosf((float)deg * 0.0174532925f));
  }
  end();
  begin("outlier: far from both its neighbours, not from one of them");
  {
    gm_c_t plus = { 1, 0 }, minus = { -1, 0 }, before = { 0.50f, 0 }, after = { 0.52f, 0 }, mid = { 0.59f, 0 };
    CHECK(gm_outlier(before, mid, after, &plus, &minus, &flag) == GM_OK && flag == 0, "0.09 from one neighbour and 0.07 from the other, which are 0.02 apart: no outlier");
    mid.re = 0.62f;
    CHECK(gm_outlier(before, mid, after, &plus, &minus, &flag) == GM_OK && flag == 1, "0.12 and 0.10: an outlier");
    margin("outlier_min: a point far from both its neighbours", M_RATIO, (0.07f - GM.outlier_min) / GM.outlier_min);
    margin("outlier_min: a point far from both its neighbours", M_RATIO, (0.10f - GM.outlier_min) / GM.outlier_min);
  }
  end();

  begin("empty port: the direction needs more than half of the points; it must be open-like to the top; and nothing over 1.2");
  {
    static gm_q_t dec[DEC_N];
    int votes = 0, plus = 0, n_lo = 0, over = 0;
    for (int i = 0; i < DEC_N; i++) {
      uint32_t f = grid[i * DEC];
      dec[i] = q_of(at_angle(1, f < 280000 ? 30 : 60));                    // towards +1 below 280 MHz only
      if (f < (uint32_t)GM.empty_top_khz) { votes++; plus += f < 280000; }
    }
    CHECK(gm_cal_empty(dec, DEC_N, grid, DEC, &flag) == GM_OK && flag == GM_EMPTY_ODD && plus * 3 > votes && plus * 2 < votes, "%d of the %d points that vote point at +1: neither way (verdict %d)", plus, votes, flag);
    margin("empty_cos_min: the empty port's direction, more than half of the points", M_SHARE, (float)plus - (float)votes / 2);
    for (int i = 0; i < DEC_N; i++) dec[i] = q_of(at_angle(grid[i * DEC] < (uint32_t)GM.split_khz ? 1.0f : 0.6f, 20));
    CHECK(gm_cal_empty(dec, DEC_N, grid, DEC, &flag) == GM_OK && flag == GM_EMPTY_LOAD, "all comes back below 3 GHz, 0.6 of it (4.4 dB down) above: not an empty port (verdict %d)", flag);
    for (int i = 0; i < DEC_N; i++) dec[i] = q_of(at_angle(1, 20));
    CHECK(gm_cal_empty(dec, DEC_N, grid, DEC, &flag) == GM_OK && flag == GM_EMPTY_OK, "all comes back everywhere: an empty port");
    for (int i = 0; i < DEC_N; i++) {
      uint32_t f = grid[i * DEC];
      int high = f < (uint32_t)GM.split_khz && i % 10 == 3;
      dec[i] = q_of(at_angle(high ? 1.3f : 1.0f, 20));
      if (f < (uint32_t)GM.split_khz) { n_lo++; over += high; }
    }
    CHECK(gm_cal_empty(dec, DEC_N, grid, DEC, &flag) == GM_OK && flag == GM_EMPTY_LOAD && over * 100 >= 2 * GM.over_unity_pct * n_lo,
          "1.3 comes back at %d of the %d points below 3 GHz: the calibration is not one (verdict %d)", over, n_lo, flag);
  }
  end();

  begin("reading: 'SWR 1.2 or better' is said of a better SWR than 1.20, not of 1.20");
  {
    int at_floor = 0, under = 0, bad = 0;
    for (int i = 0; i < 4000; i++) {
      gm_c_t g = { 0.085f + 0.00001f * (float)i, 0 };
      gm_reading_t rd;
      if (gm_reading(g, GM.z0_ohm, &rd) != GM_OK) { bad++; continue; }
      if (rd.swr100 == GM.swr_floor_x100) { at_floor++; bad += rd.swr_floor != 0; }
      if (rd.swr100 == GM.swr_floor_x100 - 1) { under++; bad += rd.swr_floor != 1; }
    }
    CHECK(at_floor > 20 && under > 20 && !bad, "%d readings of exactly 1.20 and %d of 1.19: %d marked wrongly", at_floor, under, bad);
  }
  end();

  begin("reading: two captures agree by the larger of the two, whichever is given first; a reading far too large is held to 10,000");
  {
    gm_c_t a = { 1, 0 }, b = { 1.0202f, 0 }, huge = { 1e15f, 0 };
    uint8_t ab = 9, ba = 9;
    gm_reading_t rd;
    CHECK(gm_agree(a, b, NULL, NULL, &ab) == GM_OK && gm_agree(b, a, NULL, NULL, &ba) == GM_OK && ab == 1 && ba == 1, "1 and 1.0202 differ by 2 %% of the smaller and 1.98 %% of the larger: they agree, either way round (%d, %d)", ab, ba);
    b.re = 1.0208f;
    CHECK(gm_agree(a, b, NULL, NULL, &ab) == GM_OK && gm_agree(b, a, NULL, NULL, &ba) == GM_OK && ab == 0 && ba == 0, "1 and 1.0208 (2.04 %% of the larger) do not (%d, %d)", ab, ba);
    margin("agree_rel: two captures of one point agree", M_RATIO, (0.0202f / 1.0202f - GM.agree_rel) / GM.agree_rel);
    margin("agree_rel: two captures of one point agree", M_RATIO, (0.0208f / 1.0208f - GM.agree_rel) / GM.agree_rel);
    // 75 + 30j ohm against 75 ohm: 30 / |150 + 30j|
    gm_c_t z = { (25 * 125 + 30 * 30) / (125.0f * 125 + 30 * 30), (30 * 125 - 25 * 30) / (125.0f * 125 + 30 * 30) };
    CHECK(gm_reading(z, 75, &rd) == GM_OK && fabsf(rd.rho - 0.19612f) < 2e-5f, "75 + 30j ohm against 75 ohm sends back %.5f of the size (0.19612)", D(rd.rho));
    CHECK(gm_reading(huge, GM.z0_ohm, &rd) == GM_OK && rd.rho == 1e4f && rd.swr100 == 9999 && rd.pct_back == 100, "a reflection of 1e15 reads as %g, SWR %d, %d %% back", D(rd.rho), rd.swr100, rd.pct_back);
  }
  end();

  begin("reading: a reflection is kept in 16 bits rounded to the nearest, not cut off");
  {
    gm_c_t g = { 0.6f / GM_Q_ONE * 8191.0f / 0.6f + 0.6f / GM_Q_ONE, -(100.6f / GM_Q_ONE) };   // 8191.6 and -100.6 counts
    gm_q_t q = { 0, 0 };
    CHECK(gm_q_of(g, &q) == GM_OK && q.re == 8192 && q.im == -101, "8191.6 and -100.6 counts are kept as %d and %d", q.re, q.im);
    g.re = 100.4f / GM_Q_ONE; g.im = -(8191.4f / GM_Q_ONE);
    CHECK(gm_q_of(g, &q) == GM_OK && q.re == 100 && q.im == -8191, "100.4 and -8191.4 counts as %d and %d", q.re, q.im);
  }
  end();

  begin("levels: reads as a load counts the points 10 dB down or more");
  {
    static int16_t down[GRID_N];
    gm_levels_t lv;
    for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)GM.absorb_cdb;
    CHECK(gm_levels(down, grid, GRID_N, &lv) == GM_OK && lv.absorb_pm == 1000, "every point exactly 10.00 dB down: all of them count (%d per mille)", lv.absorb_pm);
    for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(GM.absorb_cdb - 1);
    CHECK(gm_levels(down, grid, GRID_N, &lv) == GM_OK && lv.absorb_pm == 0, "every point 9.99 dB down: none (%d per mille)", lv.absorb_pm);
    for (int i = 0; i < GRID_N; i++) down[i] = (int16_t)(GM.absorb_cdb + 150);
    CHECK(gm_levels(down, grid, GRID_N, &lv) == GM_OK && lv.absorb_pm == 1000, "every point 11.5 dB down: all (%d per mille)", lv.absorb_pm);
  }
  end();

  begin("dip finder: a close-up keeps what the survey knew of a dip (an echo stays an echo)");
  {
    uint32_t ck[61];
    int16_t cd[61];
    gm_dip_t coarse = { .khz = 2745000, .depth = 1200, .prom = 900, .cls = GM_DIP_STRONG, .echo_of = 2 }, fine;
    uint8_t confirmed = 9;
    for (int i = 0; i < 61; i++) { ck[i] = 2662650 + (uint32_t)i * 2745; float f = (float)ck[i], x = 20 * (f / 2747000 - 2747000 / f); cd[i] = (int16_t)(-1000 * log10f(x * x / (4 + x * x) + 1e-3f)); }
    CHECK(gm_closeup(cd, ck, 61, &coarse, &fine, &confirmed) == GM_OK && confirmed == 1 && fine.echo_of == 2 && fine.prom == 900 && labs((long)fine.khz - 2747000) < 300,
          "confirmed at %u kHz, still the echo of dip %d", (unsigned)fine.khz, fine.echo_of);
  }
  end();
}

// With a coil, and modes that are not the one to tune: what a cut costs if the advice is wrong
static void t_tune_coil(void)
{
  gm_tune_in_t in;
  gm_tune_out_t out;
  // Whole runs: cut what is advised until the guide says stop. The dip of such an antenna does not
  // move as a plain wire's does; how it does move the guide can only learn from the cuts.
  static const struct { float target, mm, grow, l0, start; const char *name; } c[] = {
    { 433.92f, 120, 0.5f, 0, 0.78f, "tune: with a coil, cutting what is advised from 78 % of 433.9 MHz (it moves half as much to the mm as a plain wire)" },
    { 433.92f, 120, 0.7f, 0, 0.76f, "tune: with a coil, cutting what is advised from 76 % of 433.9 MHz (0.7 as much)" },
    { 146.0f, 420, 1.0f, 0, 0.82f, "tune: with a coil, cutting what is advised from 82 % of 146 MHz (as much as a plain wire: the length entered is all of it)" },
    { 146.0f, 420, 0, 250, 0.80f, "tune: with a coil worth 250 mm of wire on 420 mm, cutting what is advised from 80 % of 146 MHz" },
    { 915.0f, 64, 0, 48, 0.80f, "tune: with a coil worth 48 mm of wire on 64 mm, cutting what is advised from 80 % of 915 MHz" } };
  for (unsigned k = 0; k < sizeof c / sizeof c[0]; k++) {
    begin(c[k].name);
    wire_t run = { .kind = GM_KIND_CUT, .coil = 1, .len_mm = c[k].mm, .ref_mm = c[k].mm, .ref_mhz = c[k].target * c[k].start, .grow = c[k].grow, .l0_mm = c[k].l0 };
    float right = c[k].l0 > 0 ? (c[k].mm + c[k].l0) * c[k].start - c[k].l0 : c[k].mm * powf(c[k].start, 1 / c[k].grow);   // its length when it is on the target
    uint32_t target = (uint32_t)lroundf(c[k].target * 1000);
    hist_t h = no_cuts;
    int rounds = 0, stopped = 0, learned = 0;
    while (rounds <= GM_CUTS_MAX && !stopped) {
      rnd_seed(hash_of(case_name) + (uint32_t)rounds);
      if (!tune_round(&run, target, &h, rounds == 0, &in, &out)) { CHECK(0, "round %d refused", rounds); break; }
      tune_margins(&in, &out);
      if (out.conds & GM_C_LEARNED) learned = 1;
      if (out.outcome == GM_T_CUT && h.n < GM_CUTS_MAX) {
        float cut = (float)out.cut_mm10 * 0.1f;
        CHECK(cut <= run.len_mm - right + 0.05f, "round %d: CUT %.1f mm with %.2f mm left to go: never more than is left", rounds, D(cut), D(run.len_mm - right));
        h.cut_mm10[h.n] = out.cut_mm10; h.was_khz[h.n] = out.dip_khz; h.n++;
        run.len_mm -= cut;
      } else stopped = 1;
      rounds++;
    }
    float end_mhz = wire_mhz(&run);
    CHECK(stopped && (out.outcome == GM_T_ON_TARGET || out.outcome == GM_T_GOOD), "it ends in %s after %d cuts", t_names[out.outcome], h.n);
    CHECK(end_mhz <= c[k].target * (1 + GM.tol_read), "it ends at %.2f MHz: not above the target by more than the reading tolerance", D(end_mhz));
    CHECK(end_mhz >= c[k].target * 0.98f, "... and within 2 %% below it (%.2f MHz), of %.1f mm that had to come off", D(end_mhz), D(c[k].mm - right));
    CHECK(learned && h.n >= 3 && h.n <= 10, "%d cuts, and its own figure %s into use on the way", h.n, learned ? "came" : "never came");
    mix_f(end_mhz); mix((uint32_t)h.n);
    end();
  }

  // What is learned never reckons more than the length entered does, divided by plaus_lo_loaded.
  // Two cuts of 50 mm that moved the dip a quarter of what was predicted, then one of 10 mm that moved it 0.6 of that.
  begin("tune: with a coil, the learned figure is held to 2.5 times what the length entered reckons");
  {
    static const struct { uint16_t cut10; float moved; } cuts[3] = { { 500, 0.25f }, { 500, 0.25f }, { 100, 0.6f } };
    gm_tune_in_t t = { .done = 1, .kind = GM_KIND_CUT, .coil = 1, .cal_ok = 1, .have_dip = 1, .have_dip2 = 1, .len_mm = 1000, .target_khz = 1000000, .swr_t100 = 300 };
    gm_tune_out_t o;
    float f = 880000, len = 1000;
    for (int i = 0; i < 3; i++) {
      float cut = (float)cuts[i].cut10 * 0.1f;
      t.was_khz[i] = (uint32_t)f; t.cut_mm10[i] = cuts[i].cut10;
      f += cuts[i].moved * f * cut / (len - cut);
      len -= cut;
    }
    t.n_cuts = 3;
    t.dip.khz = t.dip2.khz = (uint32_t)f; t.dip.depth = t.dip2.depth = 1500; t.dip.cls = t.dip2.cls = GM_DIP_STRONG;
    float entered = len * (1000000 - (float)t.dip.khz) / 1000000, own = (880000.0f / (float)t.dip.khz) * (1000000 - (float)t.dip.khz) / 1000000 * 110 / (1 - 880000.0f / (float)t.dip.khz);
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_CUT && (o.conds & GM_C_LEARNED), "after 110 mm in three cuts its own figure is in use (%s)", t_names[o.outcome]);
    CHECK(fabsf(o.est_mm - entered / GM.plaus_lo_loaded) < 0.01f && o.est_mm < own * 0.8f, "reckoned %.1f mm: the %.1f mm by the length entered, over %.1f; its own figure alone would say about %.0f mm",
          D(o.est_mm), D(entered), D(GM.plaus_lo_loaded), D(own));
    CHECK(o.cut_mm10 == (int)(GM.cut_first * o.est_mm * 10) / GM.cut_round_mm10 * GM.cut_round_mm10, "CUT %d.%d mm: 60 %% of that, not 80 %%", o.cut_mm10 / 10, o.cut_mm10 % 10);
    tune_margins(&t, &o);
  }
  end();

  // The same on 60,000 made-up antennas, with the dip read exactly: the arithmetic alone
  begin("tune, property: cutting what is advised never takes an antenna past its target (60,000 plain wires and antennas with a coil)");
  {
    int over[3] = { 0 }, short_of[3] = { 0 }, runs[3] = { 0 }, refused = 0, cuts[3] = { 0 }, other[3] = { 0 }, by_least[3] = { 0 };
    float worst[3] = { 0 }, worst_least[3] = { 0 };
    rnd_seed(31);
    for (int run = 0; run < 60000; run++) {
      int law = run % 3;                                                   // 0 a plain wire, 1 a coil by a power, 2 a coil worth l0 of wire
      float target = powf(10.0f, rnd_f(5.0f, 6.477f)), start = rnd_f(0.755f, 0.99f);
      float len0 = law ? rnd_f(20, 600) : 0, grow = rnd_f(0.5f, 1.0f), l0 = len0 * rnd_f(0.05f, 0.8f), mm_khz = 71250e3f * rnd_f(0.85f, 1.3f), f0 = target * start, len, f = f0;
      gm_tune_in_t t = { .done = 1, .kind = GM_KIND_CUT, .coil = law != 0, .cal_ok = 1, .have_dip = 1, .have_dip2 = 1, .target_khz = (uint32_t)target, .swr_t100 = 300, .len_mm = (uint16_t)len0 };
      gm_tune_out_t o;
      if (!law) len0 = mm_khz / f0;
      len = len0;
      for (;;) {
        f = law == 0 ? mm_khz / len : law == 1 ? f0 * powf(len0 / len, grow) : f0 * (len0 + l0) / (len + l0);
        t.first = !t.n_cuts;
        t.dip.khz = t.dip2.khz = (uint32_t)f; t.dip.depth = t.dip2.depth = 1500; t.dip.cls = t.dip2.cls = GM_DIP_STRONG;
        if (gm_tune_decide(&t, &o) != GM_OK) { refused++; break; }
        if (o.outcome != GM_T_CUT || t.n_cuts == GM_CUTS_MAX) break;
        t.cut_mm10[t.n_cuts] = o.cut_mm10; t.was_khz[t.n_cuts] = o.dip_khz; t.n_cuts++;
        len -= (float)o.cut_mm10 * 0.1f;
      }
      float past = f / (float)t.target_khz - 1;
      float right = law == 0 ? mm_khz / target : law == 1 ? len0 * powf(start, 1 / grow) : (len0 + l0) * start - l0;
      int step = t.target_khz < (uint32_t)GM.min_step_khz ? GM.min_step_lo_mm10 : GM.min_step_hi_mm10;
      runs[law]++; cuts[law] += t.n_cuts;
      // The plan's smallest cut is all of the estimate when the estimate is just that (D7): the
      // one way past the target, and then by a small part of that cut, which nobody cuts to
      if (past > GM.tol_read && t.n_cuts && t.cut_mm10[t.n_cuts - 1] == step) {
        float part = (right - len) * 10 / (float)step;
        by_least[law]++;
        if (part > worst_least[law]) worst_least[law] = part;
      } else {
        if (past > worst[law]) worst[law] = past;
        if (past > GM.tol_read) over[law]++;
      }
      // It stopped because it is done (not: this reading cannot be right), and is yet far from the target
      int done = o.outcome == GM_T_RIGHT_LEN || o.outcome == GM_T_CLOSE || o.outcome == GM_T_GOOD;
      if (!done) other[law]++;
      else if (past < -0.03f && (len - right) * 10 > (float)(3 * step)) short_of[law]++;
      mix((uint32_t)f); mix(t.n_cuts);
    }
    static const char *const what[3] = { "plain wires (0.85 to 1.3 times the plan's 71250 mm MHz)", "with a coil, the dip moving with the length to a power of 0.5 to 1", "with a coil worth 0.05 to 0.8 times its length in wire" };
    CHECK(!refused, "%d readings were refused on the way", refused);
    for (int law = 0; law < 3; law++) {
      CHECK(!over[law], "%s: %d of %d end more than the reading tolerance above the target (the worst by %.3f %%)", what[law], over[law], runs[law], D(worst[law] * 100));
      CHECK(by_least[law] * 1000 < runs[law] && worst_least[law] < 0.25f, "%s: %d of %d end above it by the smallest cut there is, the worst by %.2f of that cut", what[law], by_least[law], runs[law], D(worst_least[law]));
      CHECK(!short_of[law], "%s: %d of %d are called done more than 3 %% short of it with more than 3 of the smallest steps still to come off", what[law], short_of[law], runs[law]);
      CHECK(other[law] * 100 < runs[law], "%s: %d of %d end in something else than done (the SWR at the target is 3 throughout)", what[law], other[law], runs[law]);
      CHECK(cuts[law] < 7 * runs[law], "%s: %.1f cuts each on average", what[law], D((float)cuts[law] / (float)runs[law]));
    }
  }
  end();

  // A wire 3 or 5 times too long whose main dip is below the trace, for a target that is not "low"
  begin("tune: 300 MHz with a 735 mm element (TOO LONG TO SEE: a third of the dip followed is below 100 MHz, whatever the target)");
  wire_t w = plain_wire(97);
  if (expect_tune(&w, 300000, &no_cuts, 1, GM_T_TOO_LONG, &in, &out))
    CHECK(labs((long)out.dip_khz - 291000) < 2500 && labs((long)in.next_khz - 485000) < 4000, "the dip followed is its 3/4-wave mode at %u kHz, the next up at %u kHz: 5/3 of it", (unsigned)out.dip_khz, (unsigned)in.next_khz);
  end();
  begin("tune: 310 MHz with a 727 mm element (TOO LONG TO SEE)");
  w = plain_wire(98);
  if (expect_tune(&w, 310000, &no_cuts, 1, GM_T_TOO_LONG, &in, &out)) CHECK(labs((long)out.dip_khz - 294000) < 2500, "the dip followed is at %u kHz", (unsigned)out.dip_khz);
  end();
  begin("tune: 300 MHz with an element a little too long (a cut: nothing near 5/3 of its dip)");
  w = plain_wire(288);
  if (expect_tune(&w, 300000, &no_cuts, 1, GM_T_CUT, &in, &out)) CHECK(!in.next_khz || in.next_khz > 2 * out.dip_khz, "no dip near 5/3 of the one followed (the next up: %u kHz)", (unsigned)in.next_khz);
  end();
  begin("tune: 520 MHz with a 735 mm element (TOO LONG TO SEE: five times too long, and the dip further down is its 3/4-wave mode)");
  w = plain_wire(97);
  if (expect_tune(&w, 520000, &no_cuts, 1, GM_T_TOO_LONG, &in, &out))
    CHECK(labs((long)out.dip_khz - 485000) < 4000 && labs((long)in.low_khz - 291000) < 2500, "the dip followed is at %u kHz, the one further down at %u kHz: 3/5 of it", (unsigned)out.dip_khz, (unsigned)in.low_khz);
  end();
  begin("tune: how many times too long (3 or 5) is said with the main dip, and with nothing else");
  {
    gm_tune_in_t t = base_in();
    gm_tune_out_t o;
    t.low_down = 1200;
    t.low_khz = 293000;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_THIRD && o.mult == 3 && o.main_khz == 293000, "880 MHz over a dip at 293 MHz: %s, %d times, main dip %u kHz", t_names[o.outcome], o.mult, (unsigned)o.main_khz);
    t.low_khz = 176000;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_THIRD && o.mult == 5 && o.main_khz == 176000, "880 MHz over a dip at 176 MHz: %s, %d times, main dip %u kHz", t_names[o.outcome], o.mult, (unsigned)o.main_khz);
    t.low_khz = 293000; t.cal_ok = 0;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_ROUGH && o.mult == 0 && o.main_khz == 0, "the same with the calibration gone: %s, and neither figure is given", t_names[o.outcome]);
    t.cal_ok = 1;
    t.low_khz = 528000;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_CUT && o.mult == 0 && o.main_khz == 0, "880 MHz over a dip at 528 MHz (3/5 of it): a cut, for a fifth of 880 MHz would be in sight (%s)", t_names[o.outcome]);
    t.target_khz = 460000; t.dip.khz = t.dip2.khz = 450000; t.dip.lo_khz = 440000; t.dip.hi_khz = 460000; t.low_khz = 270000;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_TOO_LONG && o.mult == 0, "450 MHz over a dip at 270 MHz (3/5 of it): %s", t_names[o.outcome]);
    t.low_down = 200;
    CHECK(gm_tune_decide(&t, &o) == GM_OK && o.outcome == GM_T_CUT, "the same with the lower dip only 2 dB deep under one of 15 dB: a cut (%s)", t_names[o.outcome]);
    margin("fifth_mult times tune_lo_khz: the main dip of a 5/4-wave mode would be out of sight", M_FREQ, (880000.0f - (float)(GM.fifth_mult * GM.tune_lo_khz)) / 880000.0f);
    margin("fifth_mult times tune_lo_khz: the main dip of a 5/4-wave mode would be out of sight", M_FREQ, (450000.0f - (float)(GM.fifth_mult * GM.tune_lo_khz)) / 450000.0f);
  }
  end();
}

// The file's own figure (gm_self_figure): what a unit can be held to
// The calibration between grid points (plan D2, D3), and a poorer kit on a unit that has warmed
static void t_between_and_harsh(void)
{
  static idres_t r;
  static kit_t harsh;
  static uint32_t khz[61];
  static int16_t down[61];
  thing_t sht = { .kind = DV_SHORT };

  begin("calibration: the off-grid self-test fails the segments that span a hardware step of the model, and no other");
  {
    int failed = 0, at_step = 0;
    float worst_pass = 0, least_fail = 9;
    kit_self_test(&kit_default);
    for (int i = 0; i + 1 < GRID_N; i++) {
      float resid = 0;
      uint8_t pass = 0;
      int step = 0;
      for (int e = 0; e < 7; e++) step |= (float)grid[i] * 1e-3f < hw_edges[e] && (float)grid[i + 1] * 1e-3f >= hw_edges[e];
      CHECK(gm_offgrid(kit_raw(&kit_default, 1, grid[i]), kit_raw(&kit_default, 1, grid[i + 1]), kit_raw(&kit_default, 1, grid[i] / 2 + grid[i + 1] / 2),
                       kit_raw(&kit_default, 0, grid[i]), kit_raw(&kit_default, 1, grid[i]), &resid, &pass) == GM_OK && pass == kit_default.seg_ok[i], "segment %d is judged", i);
      if (!pass) { failed++; at_step += step; if (resid < least_fail) least_fail = resid; }
      else { if (resid > worst_pass) worst_pass = resid; CHECK(!step, "the segment from %u kHz spans a step and passes", (unsigned)grid[i]); }
    }
    CHECK(failed == 7 && at_step == 7, "%d segments fail, %d of them at one of the seven steps; the worst that passes is %.4f of |OPEN - SHORT|, the least that fails %.4f", failed, at_step, D(worst_pass), D(least_fail));
    margin("offgrid_max: the self-test between two points", M_RATIO, (worst_pass - GM.offgrid_max) / GM.offgrid_max);
    margin("offgrid_max: the self-test between two points", M_RATIO, (least_fail - GM.offgrid_max) / GM.offgrid_max);
    mix((uint32_t)failed); mix((uint32_t)(worst_pass * 1e4f));
  }
  end();

  begin("calibration: between two grid points it is taken on a straight line only where the segment passed (what that is worth)");
  {
    // A short, read half-way between two points with the calibration taken on a straight line: in
    // a segment that passed, and in the one across the step at 750 MHz
    float err[2] = { 0, 0 };
    int seg[2] = { 0, 0 };
    for (int i = 0; i + 1 < GRID_N; i++) if ((float)grid[i] * 1e-3f < 750 && (float)grid[i + 1] * 1e-3f >= 750) { seg[0] = i - 3; seg[1] = i; }
    for (int w = 0; w < 2; w++) {
      uint32_t at = grid[seg[w]] / 2 + grid[seg[w] + 1] / 2;
      gm_c_t cal[3], g = { 0, 0 };
      for (int step = 0; step < 3; step++) {
        gm_c_t a = kit_raw(&kit_default, step, grid[seg[w]]), b = kit_raw(&kit_default, step, grid[seg[w] + 1]);
        cal[step].re = (a.re + b.re) * 0.5f; cal[step].im = (a.im + b.im) * 0.5f;
      }
      gm_c_t raw = c_of(raw_of((float)at * 1e-3f, dev_gamma(&sht, (float)at * 1e-3f))), exact = { 0, 0 };
      CHECK(gm_correct(raw, cal[0], cal[1], cal[2], &g) == GM_OK && gm_correct(raw, kit_raw(&kit_default, 0, at), kit_raw(&kit_default, 1, at), kit_raw(&kit_default, 2, at), &exact) == GM_OK, "the correction takes it");
      err[w] = cabsf((g.re + I * g.im) - (exact.re + I * exact.im));
      CHECK(read_between(&kit_default, &sht, at, &g) == !w, "the harness's close-up %s a point there", w ? "does not take" : "takes");
    }
    CHECK(err[0] < 0.004f && err[1] > 0.04f, "against the calibration read at that very frequency, a short reads %.4f off in a segment that passed and %.4f off across the step", D(err[0]), D(err[1]));
    mix((uint32_t)(err[0] * 1e4f)); mix((uint32_t)(err[1] * 1e3f));
  }
  end();

  begin("close-up: a point that falls in a segment that failed the self-test is taken at the nearest grid point");
  {
    thing_t dev = one_res(750, 25, 50);
    gm_dip_t survey = { .khz = 750000, .depth = 3000, .cls = GM_DIP_STRONG }, fine;
    uint8_t confirmed = 0;
    int points = closeup_trace(&kit_default, &dev, &survey, 0, khz, down), between = 0, moved = 0;
    for (int i = 0; i < points; i++) {
      int seg = 0, on = 0;
      while (seg + 2 < GRID_N && grid[seg + 1] <= khz[i]) seg++;
      for (int j = 0; j < GRID_N; j++) on |= grid[j] == khz[i];
      between += !on && !kit_default.seg_ok[seg];
      moved += on;
    }
    CHECK(points == 61 && between == 0 && moved == 1 && khz[30] == 750030, "of %d points, %d lie between the two points of a segment that failed and %d on a grid point (the middle one at %u kHz)", points, between, moved, (unsigned)khz[30]);
    CHECK(gm_closeup(down, khz, points, &survey, &fine, &confirmed) == GM_OK && confirmed && fabsf((float)fine.khz - 750000) < 0.0015f * 750000, "the dip is centred at %u kHz", (unsigned)fine.khz);
    mix(fine.khz);
  }
  end();

  // Twice the turn with frequency: what the model has for the unit's own line is a guess
  {
    static kit_t far;
    idcase_t c = { .name = "identify: no segment from 4.5 GHz up passes the self-test (twice the line in the model): a 5.5 GHz antenna is named from grid points alone", .dev = one_res(5500, 8, 50), .kit = &far };
    int failed = 0, first = 0;
    far = kit_good;
    far.seed = 79;
    hw_line_ns = 2.26f;
    begin(c.name);
    kit_self_test(&far);
    for (int i = 0; i + 1 < GRID_N; i++) if (!far.seg_ok[i]) { failed++; if (grid[i] > 3100000 && !first) first = (int)grid[i]; }
    CHECK(failed > 30 && first > 3100000 && first < 4500000, "%d segments fail; from 3 GHz up the first at %d kHz", failed, first);
    for (int i = 0; i + 1 < GRID_N; i++) if (grid[i] >= 4500000 && grid[i + 1] < 5290000) CHECK(!far.seg_ok[i], "the segment from %u kHz passes", (unsigned)grid[i]);
    expect_identify(&c, GM_ID_VERDICT, &r);
    if (r.ok && r.have_v) {
      const gm_dip_t *d = &r.dips.dip[r.id.best];
      gm_dip_t survey = *d;
      int points = closeup_trace(&far, &c.dev, &survey, 0, khz, down), on = 0, between = 0;
      for (int i = 0; i < points; i++) {
        int seg = 0, is = 0;
        while (seg + 2 < GRID_N && grid[seg + 1] <= khz[i]) seg++;
        for (int j = 0; j < GRID_N; j++) is |= grid[j] == khz[i];
        on += is; between += !is && !far.seg_ok[seg];
      }
      CHECK(points >= 5 && points < 30 && on * 10 >= points * 9 && between == 0, "its close-up has %d points, %d of them grid points, %d between the points of a segment that failed", points, on, between);
      CHECK(r.closeups == 1 && r.v.n && r.v.family[0] == 19 && fabsf((float)d->khz - 5500000) < 0.008f * 5500000, "first %s; the dip is centred at %u kHz", r.v.n ? fam_name(r.v.family[0]) : "none", (unsigned)d->khz);
    }
    end();
    hw_line_ns = 1.13f;
  }

  // The poorer kit, the unit warmed since it was calibrated
  harsh = kit_harsh;
  {
    idcase_t c = { .name = "identify, a poorer kit and a warmed unit: a dead short reads over 1.25 from 3 GHz up only (rough there, never CALIBRATE AGAIN)", .dev = sht, .kit = &harsh };
    int lo = 0, hi = 0;
    begin(c.name);
    expect_identify(&c, GM_ID_SHORT, &r);
    for (int i = 0; i < GRID_N; i++) { if (grid[i] < (uint32_t)GM.split_khz) { if (r.down[i] < lo) lo = r.down[i]; } else if (r.down[i] < hi) hi = r.down[i]; }
    if (r.ok) CHECK(!r.fit.bad && r.fit.top_rough && powf(10, (float)-hi / 2000) > GM.over_unity_hi && powf(10, (float)-lo / 2000) < GM.over_unity_lo,
                    "the most it reads is %.3f below 3 GHz and %.3f above; rough at the top: %d", D(powf(10, (float)-lo / 2000)), D(powf(10, (float)-hi / 2000)), r.fit.top_rough);
    end();
  }
  {
    // Every other stretch a quarter up since the calibration: more comes back than went out there
    static kit_t moved;
    idcase_t c = { .name = "identify: a unit whose reading has moved by a quarter since it was calibrated (CALIBRATE AGAIN, from the lowest stretch on)", .dev = { .kind = DV_NOTHING }, .kit = &moved };
    moved = kit_good;
    moved.seed = 80;
    moved.drift = 0.25f;
    begin(c.name);
    expect_identify(&c, GM_ID_CAL_AGAIN, &r);
    if (r.ok) CHECK(r.fit.bad && r.fit.zone == 0, "the calibration no longer fits, first in zone %d", r.fit.zone);
    end();
  }
  {
    static const struct { thing_t dev; int outcome; const char *name; } plain[] = {
      { { .kind = DV_NOTHING }, GM_ID_NO_CONTACT, "identify, a poorer kit and a warmed unit: nothing fitted (NO CONTACT)" },
      { { .kind = DV_LOAD }, GM_ID_ABSORBS, "identify, a poorer kit and a warmed unit: the LOAD (READS AS A LOAD)" } };
    for (unsigned k = 0; k < sizeof plain / sizeof plain[0]; k++) {
      idcase_t c = { .name = plain[k].name, .dev = plain[k].dev, .kit = &harsh };
      begin(c.name);
      expect_identify(&c, plain[k].outcome, &r);
      if (r.ok) CHECK(!r.fit.bad, "the calibration is taken to fit");
      end();
    }
  }
  {
    static const struct { float mhz, q; int family; const char *name; } ant[] = {
      { 146, 10, 1, "identify, a poorer kit and a warmed unit: an antenna for 146 MHz" },
      { 915, 10, 12, "identify, a poorer kit and a warmed unit: an antenna for 915 MHz" },
      { 2440, 10, 17, "identify, a poorer kit and a warmed unit: an antenna for 2.44 GHz" },
      { 5500, 8, 19, "identify, a poorer kit and a warmed unit: an antenna for 5.5 GHz" } };
    for (unsigned k = 0; k < sizeof ant / sizeof ant[0]; k++) {
      idcase_t c = { .name = ant[k].name, .dev = one_res(ant[k].mhz, ant[k].q, 50), .kit = &harsh };
      begin(c.name);
      expect_identify(&c, GM_ID_VERDICT, &r);
      if (r.ok && r.have_v) {
        const gm_dip_t *d = &r.dips.dip[r.id.best];
        float off = ((float)d->khz - ant[k].mhz * 1000) / (ant[k].mhz * 1000);
        CHECK(!r.fit.bad && r.v.n && r.v.family[0] == ant[k].family && fabsf(off) < 0.008f, "the calibration is taken to fit; first %s; the dip is read %+.2f %% off", r.v.n ? fam_name(r.v.family[0]) : "none", D(off * 100));
      }
      end();
    }
  }
}

static void t_self(void)
{
  begin("the maths' own figure is the recorded one (GM_SELF_FIGURE)");
  uint32_t figure = gm_self_figure();
  CHECK(figure == GM_SELF_FIGURE, "gm_self_figure() gives 0x%08X, dt_guide_math.h records 0x%08X", (unsigned)figure, (unsigned)GM_SELF_FIGURE);
  CHECK(figure == gm_self_figure(), "and the same when asked again");
  mix(figure);
  end();
}

static void t_doc(const char *doc_file, const char *names_file)
{
  begin("the table and LITEVNA64/doc/guide-thresholds.md say the same, row for row");
  make_doc();
  FILE *f = fopen(doc_file, "r");
  CHECK(f != NULL, "%s is there", doc_file);
  if (f) {
    static char line[2000];
    static uint8_t seen[DOC_ROWS_MAX];
    int rows = 0, fam_rows = 0, unknown = 0;
    memset(seen, 0, sizeof seen);
    while (fgets(line, sizeof line, f)) {
      size_t len = strlen(line);
      while (len && (line[len - 1] == '\n' || line[len - 1] == '\r')) line[--len] = 0;
      int is_thr = !strncmp(line, "| `", 3), is_fam = line[0] == '|' && line[1] == ' ' && line[2] >= '0' && line[2] <= '9';
      if (!is_thr && !is_fam) continue;
      if (is_thr) rows++; else fam_rows++;
      int found = -1;
      for (int i = 0; i < doc_thresholds + doc_families; i++) if (!strcmp(line, doc_rows[i])) found = i;
      if (found < 0) { if (unknown++ < 4) CHECK(0, "the document's row is not the table's: %.110s", line); }
      else seen[found]++;
    }
    fclose(f);
    CHECK(rows == doc_thresholds, "the document has %d threshold rows, the table %d", rows, doc_thresholds);
    CHECK(fam_rows == doc_families, "the document has %d band rows, the table %d", fam_rows, doc_families);
    for (int i = 0; i < doc_thresholds + doc_families; i++) CHECK(seen[i] == 1, "the table's row is %s the document: %.110s", seen[i] ? "more than once in" : "not in", doc_rows[i]);
  }
  CHECK(doc_families == GM_FAMILY_COUNT && doc_thresholds > 100, "%d thresholds and %d bands", doc_thresholds, doc_families);
  end();

  begin("the bands' names in vna_modules/dt_guide.c are the table's, in its order");
  f = fopen(names_file, "r");
  CHECK(f != NULL, "%s is there", names_file);
  if (f) {
    static char line[4000];
    int in_list = 0, n = 0, differ = 0;
#define GM_ROW(band, use, ...) "{\"" band "\", \"" use "\"},",
    static const char *const want[GM_FAMILY_COUNT] = { GM_FAMILIES(GM_ROW) };
#undef GM_ROW
    while (fgets(line, sizeof line, f)) {
      if (strstr(line, "gd_families[] GD_RO = {")) { in_list = 1; continue; }
      if (!in_list) continue;
      if (strstr(line, "};")) break;
      const char *p = line;
      while (*p == ' ') p++;
      if (n >= GM_FAMILY_COUNT || strncmp(p, want[n], strlen(want[n]))) differ++;
      n++;
    }
    fclose(f);
    CHECK(n >= 20 && !differ, "%d names there, %d of them not the table's row of the same number", n, differ);
    CHECK(n == GM_FAMILY_COUNT, "the table has %d bands, the guide's list of names %d", GM_FAMILY_COUNT, n);
  }
  end();

  begin("the table holds together");
  for (int k = 0; k < GM_FAMILY_COUNT; k++) {
    const gm_family_t *m = &gm_families[k];
    CHECK(m->lo < m->hi && (!m->hi2 || m->lo2 < m->hi2) && (!m->r1_hi || (m->r1_lo >= m->lo && m->r1_hi <= m->hi && m->r1_lo < m->r1_hi)), "band %d: its edges", k);
    CHECK(m->regions && m->regions <= GM_RALL && !(m->len_fit & m->len_misfit) && !(m->shape_hi & m->shape_lo), "band %d: regions, lengths, shapes", k);
    CHECK(m->partner < GM_FAMILY_COUNT && (m->partner < 0 || gm_families[m->partner].partner == k), "band %d: its pair names it back", k);
    for (int c = 0; c < 5; c++) CHECK(m->conn[c] >= -10 && m->conn[c] <= 15, "band %d: connector points from -10 to 15 (plan D4)", k);
    CHECK(fam_at((m->lo + m->hi) / 2) >= 0, "band %d holds its own middle", k);
  }
  CHECK(GM.dip_min_cdb < GM.dip_moderate_cdb && GM.dip_moderate_cdb < GM.dip_strong_cdb && GM.dip_strong_cdb < GM.dip_cap_cdb && GM.dip_cap_cdb <= GM_DOWN_MAX, "the depths of a dip rise in their order");
  CHECK(GM.score_far < GM.score_ground && GM.score_ground < GM.score_near && GM.score_near < GM.score_centre && GM.score_centre < GM.score_window && GM.score_window <= GM.score_meas_max, "the measurement scores rise in their order");
  CHECK(GM.score_meas_max + GM.prior_length + 15 + GM.prior_shape_hi == 100, "measurement, length, connector and shape add up to 100 (plan D4)");
  CHECK(GM.over_unity_lo > 1.16f && GM.over_unity_hi >= GM.over_unity_lo, "the over-unity limits lie above what a kit alone does to a total reflection (1.16)");
  CHECK(GM.plaus_lo_loaded < GM.plaus_lo_plain && GM.plaus_lo_plain < 1 && GM.plaus_hi > 1 && GM.cut_first < GM.cut_learned && GM.cut_learned < 1, "the tuning ratios");
  CHECK(GM.zone_1_khz < GM.zone_2_khz && GM.zone_2_khz < GM.zone_3_khz && GM.zone_3_khz < GM.zone_4_khz && GM.zone_4_khz < GM.split_khz, "the zones rise");
  CHECK(GM.swr_floor_x100 < GM.swr_good_x100 && GM.swr_good_x100 < GM.swr_ok_x100 && GM.min_step_hi_mm10 <= GM.min_step_lo_mm10 && GM.min_step_hi_mm10 % GM.cut_round_mm10 == 0 && GM.min_step_lo_mm10 % GM.cut_round_mm10 == 0, "SWR words and steps");
  end();
}

int main(int argc, char **argv)
{
  const char *doc_file = "../../LITEVNA64/doc/guide-thresholds.md", *names_file = "../../vna_modules/dt_guide.c";
  for (int i = 1; i < argc; i++) {
    if (!strcmp(argv[i], "--print-doc")) { print_doc(); return 0; }
    else if (!strcmp(argv[i], "--doc") && i + 1 < argc) doc_file = argv[++i];
    else if (!strcmp(argv[i], "--names") && i + 1 < argc) names_file = argv[++i];
    else if (!strcmp(argv[i], "--seed") && i + 1 < argc) seed0 = (uint32_t)strtoul(argv[++i], NULL, 0);
    else if (!strcmp(argv[i], "--show")) show = 1;
    else { printf("usage: gm_test [--print-doc] [--doc FILE] [--names FILE] [--seed N] [--show]\n"); return 2; }
  }
  kit_default = kit_good;
  setvbuf(stdout, NULL, _IOLBF, 0);

  t_self();
  t_doc(doc_file, names_file);
  t_boundaries();
  t_refusals();
  t_prop_correction();
  t_prop_swr();
  t_cal_fits();
  t_wrong_part();
  t_wrong_part_top();
  t_empty_port();
  t_finder();
  t_finder_more();
  t_single();
  t_narrow();
  t_two_bands();
  t_whips();
  t_no_dip();
  t_spike();
  t_cancelled();
  t_classifier();
  t_classifier_more();
  t_cables_and_ends();
  t_checks_more();
  t_between_and_harsh();
  t_identify_pairs();
  t_tune_cuts();
  t_tune_stops();
  t_tune_pairs();
  t_tune_misc();
  t_tune_coil();
  t_prop_identify();
  t_prop_tune();
  t_prop_monotonic();

  printf("\nHow near the named cases come to each boundary. A case nearer than the least asked fails.\n");
  printf("  %-12s %-10s %-6s %s\n", "least kept", "asked", "cases", "boundary (table rows), and the unit");
  for (int i = 0; i < m_count; i++) printf("  %-12.5g %-10g %-6d %s [%s]\n", D(m_rows[i].least), D(m_kinds[m_rows[i].kind].need), m_rows[i].hits, m_rows[i].what, m_kinds[m_rows[i].kind].unit);
  printf("\n%d cases, %d failed. Digest of every figure worked out: %08X\n", cases, failed, (unsigned)digest);
  printf("\n%s: %d failure(s)\n", failed ? "FAILED" : "ALL PASSED", failed);
  return failed ? 1 : 0;
}
