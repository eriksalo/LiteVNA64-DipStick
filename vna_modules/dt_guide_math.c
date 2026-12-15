/*
 * Antenna Guide: its maths. See dt_guide_math.h for what is here and
 * LITEVNA64/doc/antenna-guide-plan.md (D2 to D7) for why.
 *
 * A compilation unit of its own: the firmware (LITEVNA64/compile.sh, with the
 * guide) and the PC harness (tools/sim/gm_test.c) compile this same file, both
 * with -ffp-contract=off, so that no multiply and add are fused on one side
 * and not on the other, and with -fno-math-errno, so that sqrtf() is the
 * processor's instruction and not a call into a library. Floating point is
 * single precision only, and its operations are +, -, *, / and that square
 * root: the IEEE standard fixes the result of each to the last bit, so the
 * unit and a PC get the same numbers. A float is turned into a whole number
 * only after it has been brought into that number's range.
 *
 * No number that decides an outcome is written here: they are the rows of
 * dt_guide_tab.h, read as GM.name. What is written here is arithmetic (the
 * series of a logarithm, 100 for a per cent) and what a figure can hold.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#include <math.h>
#include "dt_guide_math.h"

#define GM_ROW(band, use, name, lo, hi, lo2, hi2, r1_lo, r1_hi, regions, flags, partner, fit, misfit, c1, c2, c3, c4, c5, s_hi, s_lo, source) \
  { lo, hi, lo2, hi2, r1_lo, r1_hi, name, regions, flags, partner, fit, misfit, { c1, c2, c3, c4, c5 }, s_hi, s_lo },
const gm_family_t gm_families[GM_FAMILY_COUNT] GM_RO = { GM_FAMILIES(GM_ROW) };
#undef GM_ROW

//------------------------------------------------------------------------------
// Numbers
//------------------------------------------------------------------------------
typedef union { float f; uint32_t u; } gm_bits_t;

static GM_FN int gm_num(float x) { return x - x == 0.0f; }                 // not for a NaN or an infinity
static GM_FN int gm_cnum(gm_c_t c) { return gm_num(c.re) && gm_num(c.im); }

// log2 of a number from 1e-30 to 1e30
static GM_FN float gm_log2(float x) {
  gm_bits_t b;
  b.f = x;
  int e = (int)((b.u >> 23) & 0xFFu) - 127;
  b.u = (b.u & 0x007FFFFFu) | 0x3F800000u;                                 // what is left is from 1 to 2
  float m = b.f;
  if (m > 1.41421356f) { m *= 0.5f; e++; }
  float s = (m - 1.0f) / (m + 1.0f), s2 = s * s;
  float ln = s * (2.0f + s2 * (0.666666667f + s2 * (0.4f + s2 * (0.285714286f + s2 * 0.222222222f))));
  return (float)e + ln * 1.44269504f;
}
// 2 to the power x, for x from -40 to 40
static GM_FN float gm_exp2(float x) {
  int k = (int)(x < 0.0f ? x - 0.5f : x + 0.5f);
  float f = (x - (float)k) * 0.693147181f;
  float p = 1.0f + f * (1.0f + f * (0.5f + f * (0.166666667f + f * (0.0416666667f + f * (0.00833333333f + f * (0.00138888889f + f * 0.000198412698f))))));
  gm_bits_t b;
  b.u = (uint32_t)(k + 127) << 23;
  return p * b.f;
}
// How far down, in 0.01 dB, a reflection of this power (its size squared) is
static GM_FN int gm_down_of_power(float p) {
  if (!(p > 1e-12f)) return GM_DOWN_MAX;
  if (p > 1e4f) return GM_DOWN_MIN;
  float d = -301.029996f * gm_log2(p);
  int v = (int)(d < 0.0f ? d - 0.5f : d + 0.5f);
  return v < GM_DOWN_MIN ? GM_DOWN_MIN : v > GM_DOWN_MAX ? GM_DOWN_MAX : v;
}
// The size of a reflection that far down
static GM_FN float gm_rho_of_down(int down) {
  if (down < GM_DOWN_MIN) down = GM_DOWN_MIN;
  if (down > GM_DOWN_MAX) down = GM_DOWN_MAX;
  return gm_exp2((float)down * -0.00166096405f);
}
static GM_FN int gm_swr100_of_rho(float rho) {
  if (!(rho < 0.98f)) return 9999;
  if (rho < 0.0f) rho = 0.0f;
  int v = (int)((1.0f + rho) / (1.0f - rho) * 100.0f + 0.5f);
  return v < 100 ? 100 : v > 9999 ? 9999 : v;
}
// How far down the SWR is exactly swr100 / 100
static GM_FN int gm_down_of_swr100(int swr100) {
  float rho = (float)(swr100 - 100) / (float)(swr100 + 100);
  return gm_down_of_power(rho * rho);
}

static GM_FN gm_c_t gm_sub(gm_c_t a, gm_c_t b) { gm_c_t r = { a.re - b.re, a.im - b.im }; return r; }
static GM_FN gm_c_t gm_add(gm_c_t a, gm_c_t b) { gm_c_t r = { a.re + b.re, a.im + b.im }; return r; }
static GM_FN gm_c_t gm_mul(gm_c_t a, gm_c_t b) { gm_c_t r = { a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re }; return r; }
static GM_FN float gm_abs2(gm_c_t a) { return a.re * a.re + a.im * a.im; }
// a / b: *q, or 0 if b is nothing against `floor`
static GM_FN int gm_div(gm_c_t a, gm_c_t b, float floor, gm_c_t *q) {
  float d = gm_abs2(b);
  if (!(d > floor)) return 0;
  q->re = (a.re * b.re + a.im * b.im) / d;
  q->im = (a.im * b.re - a.re * b.im) / d;
  return gm_cnum(*q);
}

// A trace the functions below can walk: points enough, rising frequencies, values a trace can hold
static GM_FN int gm_trace_ok(const int16_t *down, const uint32_t *khz, int n, int n_min) {
  if (!down || !khz || n < n_min || n > GM_POINTS_MAX) return 0;
  for (int i = 0; i < n; i++) {
    if (down[i] < GM_DOWN_MIN || down[i] > GM_DOWN_MAX) return 0;
    if (!khz[i] || khz[i] > 0x00FFFFFFu || (i && khz[i] <= khz[i - 1])) return 0;   // (to 16 GHz: a float holds it exactly)
  }
  return 1;
}

//------------------------------------------------------------------------------
// (a) The correction
//------------------------------------------------------------------------------
// a = OPEN - LOAD and b = SHORT - LOAD: far enough from each other and from nothing
static GM_FN int gm_distinct(gm_c_t a, gm_c_t b) {
  float da = gm_abs2(a), db = gm_abs2(b), dab = gm_abs2(gm_sub(a, b));
  float big = da > db ? da : db, small = da < db ? da : db;
  if (dab < small) small = dab;
  return big > 1e-16f && small >= GM.cal_distinct_min * GM.cal_distinct_min * big;
}

GM_FN int gm_cal_terms(gm_c_t open, gm_c_t sht, gm_c_t load, gm_terms_t *t) {
  if (!t) return GM_E_ARG;
  if (!gm_cnum(open) || !gm_cnum(sht) || !gm_cnum(load)) return GM_E_NUMBER;
  gm_c_t a = gm_sub(open, load), b = gm_sub(sht, load), d = gm_sub(a, b), ab = gm_mul(a, b);
  if (!gm_distinct(a, b)) return GM_E_SINGULAR;
  gm_terms_t r;
  gm_c_t m2ab = { -2.0f * ab.re, -2.0f * ab.im };
  r.ed = load;
  if (!gm_div(gm_add(a, b), d, 0.0f, &r.es) || !gm_div(m2ab, d, 0.0f, &r.er)) return GM_E_SINGULAR;
  *t = r;
  return GM_OK;
}

GM_FN int gm_cal_apply(const gm_terms_t *t, gm_c_t raw, gm_c_t *gamma) {
  if (!t || !gamma) return GM_E_ARG;
  if (!gm_cnum(raw) || !gm_cnum(t->ed) || !gm_cnum(t->es) || !gm_cnum(t->er)) return GM_E_NUMBER;
  gm_c_t m = gm_sub(raw, t->ed), den = gm_add(t->er, gm_mul(t->es, m)), g;
  if (!gm_div(m, den, 1e-9f * gm_abs2(t->er), &g)) return GM_E_SINGULAR;
  *gamma = g;
  return GM_OK;
}

// With m, a, b the reading, OPEN and SHORT, each less LOAD:
//   gamma = (a (m - b) - b (m - a)) / (a (m - b) + b (m - a))
// which is the correction by the three terms, written so that m = a, m = b and m = 0 give exactly
// +1, -1 and 0: in each a term is exactly nothing, or the two are exactly alike.
GM_FN int gm_correct(gm_c_t raw, gm_c_t open, gm_c_t sht, gm_c_t load, gm_c_t *gamma) {
  if (!gamma) return GM_E_ARG;
  if (!gm_cnum(raw) || !gm_cnum(open) || !gm_cnum(sht) || !gm_cnum(load)) return GM_E_NUMBER;
  gm_c_t a = gm_sub(open, load), b = gm_sub(sht, load), m = gm_sub(raw, load);
  if (!gm_distinct(a, b)) return GM_E_SINGULAR;
  gm_c_t p = gm_mul(a, gm_sub(m, b)), q = gm_mul(b, gm_sub(m, a)), g;
  if (!gm_cnum(p) || !gm_cnum(q)) return GM_E_NUMBER;
  if (!gm_div(gm_sub(p, q), gm_add(p, q), 1e-9f * (gm_abs2(p) + gm_abs2(q)), &g)) return GM_E_SINGULAR;
  *gamma = g;
  return GM_OK;
}

// What a reflection of 1 reads at a point, squared: a raw reading has a scale of its own, which
// only the unit knows. Half of |OPEN - SHORT| where those two are stored and apart; else `own`
// (while they are not there, what is being read is itself a full reflection).
static GM_FN int gm_full2(const gm_c_t *open, const gm_c_t *sht, float own, float *full2) {
  if (!open != !sht) return GM_E_ARG;
  *full2 = own;
  if (open) {
    if (!gm_cnum(*open) || !gm_cnum(*sht)) return GM_E_NUMBER;
    float half2 = gm_abs2(gm_sub(*open, *sht)) * 0.25f;
    if (!gm_num(half2)) return GM_E_NUMBER;
    if (half2 > 1e-16f) *full2 = half2;
  }
  return GM_OK;
}

GM_FN int gm_agree(gm_c_t a, gm_c_t b, const gm_c_t *open, const gm_c_t *sht, uint8_t *agree) {
  if (!agree) return GM_E_ARG;
  if (!gm_cnum(a) || !gm_cnum(b)) return GM_E_NUMBER;
  float size = gm_abs2(a), sb = gm_abs2(b), full2;
  if (sb > size) size = sb;
  int e = gm_full2(open, sht, size, &full2);
  if (e != GM_OK) return e;
  float floor = GM.agree_floor * GM.agree_floor * full2;
  if (floor > size) size = floor;
  *agree = gm_abs2(gm_sub(a, b)) <= GM.agree_rel * GM.agree_rel * size;
  return GM_OK;
}

GM_FN int gm_outlier(gm_c_t before, gm_c_t mid, gm_c_t after, const gm_c_t *open, const gm_c_t *sht, uint8_t *outlier) {
  if (!outlier) return GM_E_ARG;
  if (!gm_cnum(before) || !gm_cnum(mid) || !gm_cnum(after)) return GM_E_NUMBER;
  float d0 = gm_abs2(gm_sub(mid, before)), d1 = gm_abs2(gm_sub(mid, after)), skip = gm_abs2(gm_sub(after, before));
  float sa = gm_abs2(before), sb = gm_abs2(after), full2;
  int e = gm_full2(open, sht, sa > sb ? sa : sb, &full2);
  if (e != GM_OK) return e;
  float least = d0 < d1 ? d0 : d1, far = GM.outlier_min * GM.outlier_min * full2;
  *outlier = d0 > far && d1 > far && skip < GM.outlier_skip * GM.outlier_skip * least;
  return GM_OK;
}

GM_FN int gm_offgrid(gm_c_t at, gm_c_t next, gm_c_t mid, gm_c_t open, gm_c_t sht, float *resid, uint8_t *pass) {
  if (!resid || !pass) return GM_E_ARG;
  if (!gm_cnum(at) || !gm_cnum(next) || !gm_cnum(mid) || !gm_cnum(open) || !gm_cnum(sht)) return GM_E_NUMBER;
  float span = gm_abs2(gm_sub(open, sht));
  gm_c_t mean = { (at.re + next.re) * 0.5f, (at.im + next.im) * 0.5f };
  if (!(span > 1e-16f)) return GM_E_SINGULAR;
  float r2 = gm_abs2(gm_sub(mid, mean)) / span;
  if (!gm_num(r2)) return GM_E_NUMBER;
  *resid = sqrtf(r2);
  *pass = r2 <= GM.offgrid_max * GM.offgrid_max;
  return GM_OK;
}

// The rules of dt_cal_check() (dt_ui.c), on the guide's stored raw readings
GM_FN int gm_cal_wrong_part(int step, const gm_c_t *open, const gm_c_t *sht, const gm_c_t *load, const uint32_t *khz, int n, uint8_t *verdict) {
  int votes_load = 0, votes_open = 0, votes_short = 0, votes_unclear = 0, judged = 0;
  if (!open || !sht || !khz || !verdict || n < 1 || n > GM_POINTS_MAX || (step != 1 && step != 2) || (step == 2 && !load)) return GM_E_ARG;
  for (int i = 0; i < n; i++) {
    if (khz[i] >= (uint32_t)GM.wp_top_khz) continue;
    gm_c_t o = open[i], s = sht[i];
    if (!gm_cnum(o) || !gm_cnum(s) || (step == 2 && !gm_cnum(load[i]))) return GM_E_NUMBER;
    float sum2 = gm_abs2(gm_add(o, s)), dif2 = gm_abs2(gm_sub(o, s));
    judged++;
    if (step == 1) {
      if (sum2 <= GM.wp_sum_ratio * GM.wp_sum_ratio * dif2) continue;      // a pair, as far as can be told
      float mo2 = gm_abs2(o), ms2 = gm_abs2(s), same = GM.wp_same_ratio * GM.wp_same_ratio;
      if (s.re * o.re + s.im * o.im > 0.0f && mo2 < same * ms2 && ms2 < same * mo2) votes_open++;   // the same part twice
      else if (ms2 < mo2) votes_load++;                                    // this step read far smaller: a load
      else votes_unclear++;                                                // the OPEN step read far smaller
    } else {
      float d_open = gm_abs2(gm_sub(load[i], o)), d_short = gm_abs2(gm_sub(load[i], s)), near = GM.wp_near * GM.wp_near * dif2;
      if (d_open < d_short) {
        if (d_open < near) {
          if (sum2 <= GM.wp_pair * GM.wp_pair * dif2) votes_open++;        // OPEN and SHORT were a clear pair: this is the OPEN again
          else votes_unclear++;
        }
      } else if (d_short < near) votes_short++;
    }
  }
  int half = judged / 2;
  uint8_t v = GM_PART_OK;
  if (!judged) v = GM_PART_OK;
  else if (step == 2 && votes_open + votes_unclear > half) v = votes_unclear > votes_open ? GM_PART_UNCLEAR : GM_PART_OPEN_AGAIN;
  else if (votes_unclear > half) v = GM_PART_UNCLEAR;
  else if (votes_load > half) v = GM_PART_LOAD_HERE;
  else if (votes_open > half) v = GM_PART_OPEN_AGAIN;
  else if (votes_short > half) v = GM_PART_SHORT_AGAIN;
  *verdict = v;
  return GM_OK;
}

// How many points of `total` are `pct` per cent of them, rounded up
static GM_FN int gm_share(int total, int pct) { return (total * pct + 99) / 100; }

GM_FN int gm_cal_empty(const gm_q_t *dec, int n_dec, const uint32_t *khz, int stride, uint8_t *verdict) {
  int n_lo = 0, n_hi = 0, open_lo = 0, open_hi = 0, over_lo = 0, votes = 0, plus = 0, minus = 0;
  if (!dec || !khz || !verdict || n_dec < 4 || stride < 1 || n_dec > GM_POINTS_MAX || (n_dec - 1) * stride >= GM_POINTS_MAX) return GM_E_ARG;
  int over_down = gm_down_of_power(GM.over_unity_lo * GM.over_unity_lo);
  for (int i = 0; i < n_dec; i++) {
    uint32_t f = khz[i * stride];
    float re = (float)dec[i].re, im = (float)dec[i].im, p = re * re + im * im;
    int down = gm_down_of_power(p / ((float)GM_Q_ONE * (float)GM_Q_ONE));
    if (f < (uint32_t)GM.split_khz) { n_lo++; if (down < GM.open_cdb_lo) open_lo++; if (down < over_down) over_lo++; }
    else { n_hi++; if (down < GM.open_cdb_hi) open_hi++; }
    if (f < (uint32_t)GM.empty_top_khz) {
      votes++;
      if (re > 0.0f && re * re >= GM.empty_cos_min * GM.empty_cos_min * p) plus++;
      else if (re < 0.0f && re * re >= GM.empty_cos_min * GM.empty_cos_min * p) minus++;
    }
  }
  int need_over = gm_share(n_lo, GM.over_unity_pct);
  if (need_over < GM.over_unity_min_points) need_over = GM.over_unity_min_points;
  uint8_t v;
  if (open_lo * 100 < GM.open_pct_lo * n_lo || open_hi * 100 < GM.open_pct_hi * n_hi || over_lo >= need_over) v = GM_EMPTY_LOAD;
  else if (votes && plus * 2 > votes) v = GM_EMPTY_OK;
  else if (votes && minus * 2 > votes) v = GM_EMPTY_SWAPPED;
  else v = GM_EMPTY_ODD;
  *verdict = v;
  return GM_OK;
}

static GM_FN int gm_zone(uint32_t f) {
  return (f >= (uint32_t)GM.zone_1_khz) + (f >= (uint32_t)GM.zone_2_khz) + (f >= (uint32_t)GM.zone_3_khz) + (f >= (uint32_t)GM.zone_4_khz) + (f >= (uint32_t)GM.split_khz);
}
enum { GM_ZONES = 6 };                                                     // the last is everything from split_khz up

GM_FN int gm_cal_fits(const int16_t *down, const uint32_t *khz, int n, int whole, gm_fit_t *fit) {
  uint16_t count[GM_ZONES] = { 0 }, over[GM_ZONES] = { 0 };
  if (!fit || !gm_trace_ok(down, khz, n, 1)) return GM_E_ARG;
  int lim_lo = gm_down_of_power(GM.over_unity_lo * GM.over_unity_lo), lim_hi = gm_down_of_power(GM.over_unity_hi * GM.over_unity_hi);
  for (int i = 0; i < n; i++) {
    int z = gm_zone(khz[i]);
    count[z]++;
    if (down[i] < (z == GM_ZONES - 1 ? lim_hi : lim_lo)) over[z]++;
  }
  gm_fit_t r = { 0, 0, 0 };
  int last = gm_zone(khz[n - 1]);                                          // zones below this one were measured to their end
  for (int z = GM_ZONES - 1; z >= 0; z--) {
    int need = gm_share(count[z], GM.over_unity_pct);
    if (need < GM.over_unity_min_points) need = GM.over_unity_min_points;
    if (!count[z] || over[z] < need || (!whole && z >= last)) continue;
    if (z == GM_ZONES - 1) r.top_rough = 1;
    else { r.bad = 1; r.zone = (uint8_t)z; }
  }
  *fit = r;
  return GM_OK;
}

//------------------------------------------------------------------------------
// (b) A reading, a trace, its dips
//------------------------------------------------------------------------------
GM_FN int gm_reading(gm_c_t gamma, int ref_ohm, gm_reading_t *r) {
  if (!r || ref_ohm < 10 || ref_ohm > 1000) return GM_E_ARG;
  if (!gm_cnum(gamma)) return GM_E_NUMBER;
  float p = gm_abs2(gamma);
  if (!gm_num(p)) return GM_E_NUMBER;                                      // (too large to square: refused whatever the reference)
  if (ref_ohm != GM.z0_ohm) {                                              // the same impedance against another reference
    float k = (float)(ref_ohm - GM.z0_ohm) / (float)(ref_ohm + GM.z0_ohm);
    gm_c_t num = { gamma.re - k, gamma.im }, den = { 1.0f - k * gamma.re, -k * gamma.im }, g;
    p = gm_div(num, den, 1e-12f, &g) ? gm_abs2(g) : 1e8f;
  }
  if (!(p <= 1e8f)) p = 1e8f;
  gm_reading_t out;
  out.rho = sqrtf(p);
  out.down = (int16_t)gm_down_of_power(p);
  out.swr100 = (uint16_t)gm_swr100_of_rho(out.rho);
  out.pct_back = (uint8_t)(p >= 1.0f ? 100 : (int)(p * 100.0f + 0.5f));
  out.swr_floor = out.swr100 < GM.swr_floor_x100;
  out.pct_floor = p * 100.0f < (float)GM.pct_floor;
  *r = out;
  return GM_OK;
}

GM_FN int gm_swr100_of_down(int down, uint16_t *swr100) {
  if (!swr100 || down < GM_DOWN_MIN || down > GM_DOWN_MAX) return GM_E_ARG;
  *swr100 = (uint16_t)(down <= 0 ? 9999 : gm_swr100_of_rho(gm_rho_of_down(down)));
  return GM_OK;
}

GM_FN int gm_q_of(gm_c_t gamma, gm_q_t *q) {
  if (!q) return GM_E_ARG;
  if (!gm_cnum(gamma)) return GM_E_NUMBER;
  float re = gamma.re * (float)GM_Q_ONE, im = gamma.im * (float)GM_Q_ONE;
  re = re > 32767.0f ? 32767.0f : re < -32767.0f ? -32767.0f : re;
  im = im > 32767.0f ? 32767.0f : im < -32767.0f ? -32767.0f : im;
  q->re = (int16_t)(re < 0.0f ? re - 0.5f : re + 0.5f);
  q->im = (int16_t)(im < 0.0f ? im - 0.5f : im + 0.5f);
  return GM_OK;
}

GM_FN int gm_swr_word(int swr100, uint8_t *word) {
  if (!word || swr100 < 100) return GM_E_ARG;
  *word = swr100 <= GM.swr_good_x100 ? GM_WORD_GOOD : swr100 <= GM.swr_ok_x100 ? GM_WORD_OK : GM_WORD_HIGH;
  return GM_OK;
}

GM_FN int gm_swr_at(const int16_t *down, const uint32_t *khz, int n, uint32_t at_khz, uint16_t *swr100) {
  if (!swr100 || !gm_trace_ok(down, khz, n, 2) || at_khz < khz[0] || at_khz > khz[n - 1]) return GM_E_ARG;
  int i = 1;
  while (i < n - 1 && khz[i] < at_khz) i++;
  float part = (float)(at_khz - khz[i - 1]) / (float)(khz[i] - khz[i - 1]);
  float d = (float)down[i - 1] + (float)(down[i] - down[i - 1]) * part;
  return gm_swr100_of_down((int)(d < 0.0f ? d - 0.5f : d + 0.5f), swr100);
}

// A point as the dip finder sees it: nothing is deeper than dip_cap_cdb
static GM_FN int gm_y(int down) { return down > GM.dip_cap_cdb ? GM.dip_cap_cdb : down; }

// How far point i stands out of the curve: its depth less the higher of the two lowest points
// passed on the way out to each side, as far as dip_window reaches or until the curve gets as
// deep again. 0 if i is no bottom at all. A side on which the trace ends before the curve has come
// up by dip_prom_cdb does not count. *edge: on such a side it has not even come up by dip_fit_cdb,
// so the bottom may lie outside the trace.
static GM_FN int gm_prominence(const int16_t *down, const uint32_t *khz, int n, int i, int *edge) {
  int y = gm_y(down[i]), left = y, right = y, j;
  float f = (float)khz[i];
  *edge = 0;
  if (i > 0 && gm_y(down[i - 1]) >= y) return 0;
  if (i < n - 1 && gm_y(down[i + 1]) > y) return 0;
  for (j = i - 1; j >= 0 && (float)khz[j] * GM.dip_window >= f; j--) {
    int v = gm_y(down[j]);
    if (v >= y) break;
    if (v < left) left = v;
  }
  if (j < 0 && y - left < GM.dip_prom_cdb) { if (y - left < GM.dip_fit_cdb) *edge = 1; left = GM_DOWN_MIN; }
  for (j = i + 1; j < n && f * GM.dip_window >= (float)khz[j]; j++) {
    int v = gm_y(down[j]);
    if (v > y) break;
    if (v < right) right = v;
  }
  if (j >= n && y - right < GM.dip_prom_cdb) { if (y - right < GM.dip_fit_cdb) *edge = 1; right = GM_DOWN_MIN; }
  return y - (left > right ? left : right);
}

// Where between two points, one at or under a level of reflection size and the next over it, the level is crossed (0 to 1)
static GM_FN float gm_cross(int down_in, int down_out, float level) {
  float in = gm_rho_of_down(down_in), out = gm_rho_of_down(down_out), part = out > in ? (level - in) / (out - in) : 0.0f;
  return part < 0.0f ? 0.0f : part > 1.0f ? 1.0f : part;
}

// The next point out from j (dir -1 or +1) that the fit of a centre takes: one closer to j than
// `gap` is passed over. -1: the trace ends first, or a point that is not within dip_fit_cdb of the
// depth y comes first (the bottom ends there).
static GM_FN int gm_fit_next(const int16_t *down, const uint32_t *khz, int n, int j, int dir, float gap, int y) {
  for (int k = j + dir; k >= 0 && k < n; k += dir) {
    if (gm_y(down[k]) < y - GM.dip_fit_cdb) return -1;
    if ((dir < 0 ? (float)(khz[j] - khz[k]) : (float)(khz[k] - khz[j])) >= gap) return k;
  }
  return -1;
}

// Centre, depth, class and 2:1 width of the dip whose deepest point is i
static GM_FN void gm_dip_shape(const int16_t *down, const uint32_t *khz, int n, int i, int edge, gm_dip_t *d) {
  int y = gm_y(down[i]), a = i, b = i;
  float f0 = (float)khz[i];
  d->idx = (uint16_t)i;
  d->depth = down[i];
  d->cls = (uint8_t)(y >= GM.dip_strong_cdb ? GM_DIP_STRONG : y >= GM.dip_moderate_cdb ? GM_DIP_MODERATE : GM_DIP_WEAK);
  d->flags = (uint8_t)((edge ? GM_DF_EDGE : 0) | (khz[i] >= (uint32_t)GM.split_khz ? GM_DF_HIGH : 0));
  d->echo_of = 0;
  d->spare = 0;
  // The centre: all neighbouring points within dip_fit_cdb of the deepest, a parabola through
  // them by least squares, its top. x is the distance from the deepest point in per cent. Where
  // the grid has points close together (beside a frequency where the hardware changes something)
  // only one of them is taken: the fit must not hang on the two or three that lie in one place.
  float gap = 0.0f, mean = 0.0f;
  for (int j = i - GM.fit_gap_reach < 0 ? 0 : i - GM.fit_gap_reach; j < i + GM.fit_gap_reach && j < n - 1; j++)
    if ((float)(khz[j + 1] - khz[j]) > gap) gap = (float)(khz[j + 1] - khz[j]);
  gap *= GM.fit_gap_min;
  int taken = 1, left = gm_fit_next(down, khz, n, i, -1, gap, GM_DOWN_MIN), right = gm_fit_next(down, khz, n, i, 1, gap, GM_DOWN_MIN);
  for (int j = i; (j = gm_fit_next(down, khz, n, j, -1, gap, y)) >= 0; a = j) { mean += ((float)khz[j] - f0) / f0 * 100.0f; taken++; }
  for (int j = i; (j = gm_fit_next(down, khz, n, j, 1, gap, y)) >= 0; b = j) { mean += ((float)khz[j] - f0) / f0 * 100.0f; taken++; }
  float lo = ((float)khz[a] - f0) / f0 * 100.0f, hi = ((float)khz[b] - f0) / f0 * 100.0f, at = (lo + hi) * 0.5f;
  if (taken >= 3) {
    float count = (float)taken, s2 = 0.0f, s3 = 0.0f, s4 = 0.0f, sy = 0.0f, sxy = 0.0f, sx2y = 0.0f;
    mean /= count;
    for (int dir = -1; dir <= 1; dir++) {                                  // the points below, the deepest itself, the points above
      int j = i;
      while (!dir || (j = gm_fit_next(down, khz, n, j, dir, gap, y)) >= 0) {
        float x = ((float)khz[j] - f0) / f0 * 100.0f - mean, v = (float)gm_y(down[j]) * 0.01f, x2 = x * x;
        s2 += x2; s3 += x2 * x; s4 += x2 * x2; sy += v; sxy += x * v; sx2y += x2 * v;
        if (!dir) break;
      }
    }
    if (s2 > 1e-12f) {
      float den = s4 - s2 * s2 / count - s3 * s3 / s2, num = sx2y - s2 * sy / count - s3 * sxy / s2;
      if (den > 1e-12f && num < -1e-6f * den) {                            // it bends the way a dip does
        float c = num / den, slope = (sxy - c * s3) / s2, top = mean - slope / (2.0f * c);
        at = top < lo ? lo : top > hi ? hi : top;
      }
    }
  } else if (left >= 0 && right >= 0) {
    // A dip sharper than the points are close: fewer than three lie that near its bottom. The
    // power that comes back is a parabola around the bottom of a resonance, so one is put
    // through the deepest point and the two beside it.
    float xl = ((float)khz[left] - f0) / f0 * 100.0f, xr = ((float)khz[right] - f0) / f0 * 100.0f;
    float pm = gm_rho_of_down(down[i]), pl = gm_rho_of_down(down[left]), pr = gm_rho_of_down(down[right]);
    pm *= pm; pl = pl * pl - pm; pr = pr * pr - pm;
    float den = pl * xr - pr * xl;                                         // (xl is below 0, xr above: no less than 0 for a bottom)
    at = 0.0f;
    if (den > 1e-12f) {
      float top = 0.5f * (pl * xr * xr - pr * xl * xl) / den;
      at = top < xl * 0.5f ? xl * 0.5f : top > xr * 0.5f ? xr * 0.5f : top;   // (the deepest point is the nearest to it)
    }
  } else at = 0.0f;
  d->khz = (uint32_t)(f0 * (1.0f + at * 0.01f) + 0.5f);
  // Never beyond the points where the bottom ends, nor outside the trace (whatever a point that
  // was passed over, or rounding, would do): the centres of two dips cannot change places
  for (a = i; a > 0 && gm_y(down[a]) >= y - GM.dip_fit_cdb; a--) ;
  for (b = i; b < n - 1 && gm_y(down[b]) >= y - GM.dip_fit_cdb; b++) ;
  if (d->khz < khz[a]) d->khz = khz[a];
  if (d->khz > khz[b]) d->khz = khz[b];
  // Where the SWR is swr_ok or less: between the two points either side of that level, a straight
  // line in reflection size (near its bottom a resonance is one)
  int level = gm_down_of_swr100(GM.swr_ok_x100);
  d->lo_khz = d->hi_khz = 0;
  if (down[i] >= level) {
    float size = gm_rho_of_down(level);
    a = b = i;
    while (a > 0 && down[a - 1] >= level) a--;
    while (b < n - 1 && down[b + 1] >= level) b++;
    d->lo_khz = khz[a];
    d->hi_khz = khz[b];
    if (a > 0) d->lo_khz = khz[a] - (uint32_t)((float)(khz[a] - khz[a - 1]) * gm_cross(down[a], down[a - 1], size));
    if (b < n - 1) d->hi_khz = khz[b] + (uint32_t)((float)(khz[b + 1] - khz[b]) * gm_cross(down[b], down[b + 1], size));
  }
}

static GM_FN int gm_in(uint32_t f, uint32_t lo, uint32_t hi) { return f >= lo && f <= hi; }
// f in the band of family k (either stretch of it)
static GM_FN int gm_in_family(uint32_t f, int k) {
  const gm_family_t *m = &gm_families[k];
  return gm_in(f, m->lo, m->hi) || (m->hi2 && gm_in(f, m->lo2, m->hi2));
}
// Never an echo: the pair of a handheld radio's antenna, and a wide dip in the band that makes a
// pair with the lower dip's band in the table
static GM_FN int gm_is_pair(const gm_dip_t *low, const gm_dip_t *high) {
  if (gm_in(low->khz, (uint32_t)GM.pair_lo_a_khz, (uint32_t)GM.pair_lo_b_khz) && gm_in(high->khz, (uint32_t)GM.pair_hi_a_khz, (uint32_t)GM.pair_hi_b_khz)) return 1;
  if (high->hi_khz - high->lo_khz < (uint32_t)GM.pair_window_khz) return 0;
  for (int k = 0; k < GM_FAMILY_COUNT; k++) {
    int p = gm_families[k].partner;
    if (p > k && gm_in_family(low->khz, k) && gm_in_family(high->khz, p)) return 1;
  }
  return 0;
}
static GM_FN int gm_near(float x, float of, float tol) { float d = x - of; return (d < 0.0f ? -d : d) <= tol * of; }

// What the spacings of the lowest dips not at an edge say: count of them, their sum and sum of
// squares in MHz, the shallowest and the deepest of those dips, the lowest of them
static GM_FN void gm_judge_spacing(gm_dips_t *dips, int count, float sum, float sum2, int least, int most, uint32_t first) {
  dips->spacings = (uint16_t)(count > 65535 ? 65535 : count);
  dips->first_khz = first;
  dips->spacing_khz = 0;
  dips->spread_pm = 0;
  dips->depth_span = (int16_t)(first ? most - least : 0);
  dips->even = dips->ripple = 0;
  if (count > 0) {
    float mean = sum / (float)count, var = sum2 / (float)count - mean * mean, spread;
    if (!(var > 0.0f)) var = 0.0f;
    spread = sqrtf(var) / mean * 1000.0f;
    dips->spacing_khz = (uint32_t)(mean * 1000.0f + 0.5f);
    dips->spread_pm = (uint16_t)(spread < 9999.0f ? spread + 0.5f : 9999.0f);
    dips->even = count >= 2 && var <= GM.even_cv * GM.even_cv * mean * mean;
    dips->ripple = dips->even && count + 1 >= GM.ripple_min_dips && most - least <= GM.ripple_depth_cdb;
  }
}

// The spacing of the lowest even_span dips that are not at an edge, from the list itself
static GM_FN void gm_spacing(gm_dips_t *dips) {
  float sum = 0.0f, sum2 = 0.0f;
  int count = 0, least = GM_DOWN_MAX, most = GM_DOWN_MIN;
  uint32_t before = 0, first = 0;
  for (int i = 0; i < dips->n && count + 1 < GM.even_span; i++) {
    const gm_dip_t *d = &dips->dip[i];
    int y = gm_y(d->depth);
    if (d->flags & GM_DF_EDGE) continue;
    if (y < least) least = y;
    if (y > most) most = y;
    if (before) { float s = (float)(d->khz - before) * 0.001f; sum += s; sum2 += s * s; count++; }
    else first = d->khz;
    before = d->khz;
  }
  gm_judge_spacing(dips, count, sum, sum2, least, most, first);
}

// Echoes, and what an even spacing means
static GM_FN void gm_tag(gm_dips_t *dips) {
  int base = -1;
  for (int i = 0; i < dips->n; i++) {
    dips->dip[i].echo_of = 0;
    dips->dip[i].flags &= (uint8_t)~GM_DF_PAIR;
    if (base < 0 && dips->dip[i].cls == GM_DIP_STRONG && !(dips->dip[i].flags & GM_DF_EDGE)) base = i;
  }
  dips->base = (uint8_t)(base + 1);
  dips->comb = GM_COMB_NONE;
  dips->main_khz = 0;
  if (dips->even && dips->spacings + 1 >= GM.comb_min_dips && dips->spacing_khz) {
    float first = (float)dips->first_khz, s = (float)dips->spacing_khz, floor = (float)GM.tune_lo_khz;
    if (gm_near(first, GM.comb_at_antenna * s, GM.comb_ratio_tol)) dips->comb = GM_COMB_ANTENNA;
    else if (dips->spacing_khz / 2 < (uint32_t)GM.tune_lo_khz) {
      // The lowest dip in sight is the echo at 3 times, or, if that one would itself lie below the
      // trace, the one at 5 or at 7 times: one spacing further up each
      for (int m = 0; m < GM.comb_below_most; m++) {
        float at = (GM.comb_at_below + (float)m) * s, off = first > at ? first - at : at - first;
        if (m && !(at - s < floor)) break;
        if (off <= GM.comb_ratio_tol * GM.comb_at_below * s) { dips->comb = GM_COMB_BELOW; dips->main_khz = dips->spacing_khz / 2; }
      }
    }
  }
  if (base < 0) return;
  for (int i = base + 1; i < dips->n; i++) {
    float ratio = (float)dips->dip[i].khz / (float)dips->dip[base].khz;
    if (ratio > 1000.0f) continue;
    int k = (int)((ratio - 1.0f) * 0.5f + 0.5f) * 2 + 1;                   // the odd number nearest the ratio
    if (k < GM.echo_first) continue;
    if (k <= GM.echo_last) { if (!gm_near(ratio, (float)k, GM.echo_tol)) continue; }
    else {
      // Higher up, "within echo_tol of the multiple" would be every dip there is: only one antenna's
      // evenly spaced dips are its echoes there, and no further off than at echo_last
      float off = ratio > (float)k ? ratio - (float)k : (float)k - ratio;
      if (dips->comb != GM_COMB_ANTENNA || off > GM.echo_tol * (float)GM.echo_last) continue;
    }
    if (gm_is_pair(&dips->dip[base], &dips->dip[i])) dips->dip[i].flags |= GM_DF_PAIR;
    else dips->dip[i].echo_of = (uint8_t)(base + 1);
  }
}

GM_FN int gm_find_dips(const int16_t *down, const uint32_t *khz, int n, gm_dips_t *dips) {
  if (!dips || !gm_trace_ok(down, khz, n, 5)) return GM_E_ARG;
  float sum = 0.0f, sum2 = 0.0f;
  int count = 0, found = 0, kept = 0, least = GM_DOWN_MAX, most = GM_DOWN_MIN;
  uint32_t before = 0, first = 0;
  for (int i = 0; i < n; i++) {
    int edge, prom;
    if (gm_y(down[i]) < GM.dip_min_cdb) continue;
    prom = gm_prominence(down, khz, n, i, &edge);
    if (prom < GM.dip_prom_cdb) continue;
    found++;
    // (the list is written only once nothing can refuse any more: the trace was looked at above)
    int at = kept;
    if (kept == GM_DIPS_MAX) {                                             // full: the shallowest goes, if this one is deeper
      int low = 0;
      for (int j = 1; j < kept; j++) if (gm_y(dips->dip[j].depth) < gm_y(dips->dip[low].depth)) low = j;
      if (gm_y(down[i]) <= gm_y(dips->dip[low].depth)) at = -1;
      else { for (int j = low; j < kept - 1; j++) dips->dip[j] = dips->dip[j + 1]; at = kept - 1; }
    } else kept++;
    if (at >= 0) {
      gm_dip_shape(down, khz, n, i, edge, &dips->dip[at]);
      dips->dip[at].prom = (int16_t)(prom > 32767 ? 32767 : prom);
      if (at > 0 && dips->dip[at].khz <= dips->dip[at - 1].khz) dips->dip[at].khz = dips->dip[at - 1].khz + 1;   // (the list rises, whatever rounding does)
    }
    if (!edge && count + 1 < GM.even_span) {                               // the spacing, of the lowest that were found
      int y = gm_y(down[i]);
      uint32_t f = khz[i];
      if (y < least) least = y;
      if (y > most) most = y;
      if (before) { float s = (float)(f - before) * 0.001f; sum += s; sum2 += s * s; count++; } else first = f;
      before = f;
    }
  }
  dips->n = (uint8_t)kept;
  dips->found = (uint8_t)(found > 255 ? 255 : found);
  if (found <= GM_DIPS_MAX) gm_spacing(dips);                              // (from the centres, which are finer than the points)
  else gm_judge_spacing(dips, count, sum, sum2, least, most, first);
  gm_tag(dips);
  return GM_OK;
}

static GM_FN int gm_dips_ok(const gm_dips_t *dips) {
  if (!dips || dips->n > GM_DIPS_MAX || dips->n > dips->found) return 0;
  for (int i = 0; i < dips->n; i++) {
    const gm_dip_t *d = &dips->dip[i];
    if (!d->khz || d->khz > 0x00FFFFFFu || (i && d->khz <= dips->dip[i - 1].khz) || d->cls < GM_DIP_WEAK || d->cls > GM_DIP_STRONG) return 0;
    if (d->depth < GM_DOWN_MIN || d->depth > GM_DOWN_MAX || d->echo_of > dips->n || d->lo_khz > d->hi_khz) return 0;
  }
  return 1;
}

GM_FN int gm_retag(gm_dips_t *dips) {
  if (!gm_dips_ok(dips)) return GM_E_ARG;
  if (dips->found <= GM_DIPS_MAX) { dips->found = dips->n; gm_spacing(dips); }   // (else the survey's own count of the spacing stands)
  gm_tag(dips);
  return GM_OK;
}

// The dip around the deepest point of a close-up; 0 if that point is at an end or is no dip
static GM_FN int gm_deepest(const int16_t *down, const uint32_t *khz, int n, gm_dip_t *d) {
  int deepest = 0;
  for (int i = 1; i < n; i++) if (gm_y(down[i]) > gm_y(down[deepest])) deepest = i;
  gm_dip_shape(down, khz, n, deepest, deepest == 0 || deepest == n - 1, d);
  d->prom = 0;
  return !(d->flags & GM_DF_EDGE) && gm_y(d->depth) >= GM.dip_min_cdb;
}

GM_FN int gm_trace_dip(const int16_t *down, const uint32_t *khz, int n, gm_dip_t *dip, uint8_t *found) {
  gm_dip_t d;
  if (!dip || !found || !gm_trace_ok(down, khz, n, 5)) return GM_E_ARG;
  *found = (uint8_t)gm_deepest(down, khz, n, &d);
  if (*found) *dip = d;
  return GM_OK;
}

GM_FN int gm_closeup(const int16_t *down, const uint32_t *khz, int n, const gm_dip_t *coarse, gm_dip_t *fine, uint8_t *confirmed) {
  if (!coarse || !fine || !confirmed || !coarse->khz || !gm_trace_ok(down, khz, n, 5)) return GM_E_ARG;
  gm_dip_t d;
  int is_dip = gm_deepest(down, khz, n, &d);
  float shift = (float)d.khz - (float)coarse->khz;
  if (shift < 0.0f) shift = -shift;
  // Confirmed: a bottom inside the close-up, deep enough to be a dip, where and about as deep as the survey had it
  if (is_dip && shift <= GM.closeup_shift * (float)coarse->khz && gm_y(d.depth) >= gm_y(coarse->depth) - GM.closeup_drop_cdb) {
    d.prom = coarse->prom;
    d.echo_of = coarse->echo_of;
    *fine = d;
    *confirmed = 1;
  } else {
    d = *coarse;
    *fine = d;
    *confirmed = 0;
  }
  return GM_OK;
}

GM_FN int gm_steady(const gm_dip_t *a, const gm_dip_t *b, uint8_t *steady) {
  if (!a || !b || !steady || !a->khz || !b->khz || a->khz > 0x00FFFFFFu || b->khz > 0x00FFFFFFu || a->lo_khz > a->hi_khz) return GM_E_ARG;
  float fa = (float)a->khz, fb = (float)b->khz, apart = fa > fb ? fa - fb : fb - fa;
  float tol = GM.tol_read * (fa + fb) * 0.5f, width = GM.steady_width * (float)(a->hi_khz - a->lo_khz);
  float rho = gm_rho_of_down(a->depth) - gm_rho_of_down(b->depth);
  if (width > tol) tol = width;
  if (rho < 0.0f) rho = -rho;
  *steady = apart <= tol && rho <= GM.steady_rho;
  return GM_OK;
}

GM_FN int gm_levels(const int16_t *down, const uint32_t *khz, int n, gm_levels_t *lv) {
  int n_lo = 0, open_lo = 0, open_hi = 0, absorb = 0, best = 0;
  if (!lv || !gm_trace_ok(down, khz, n, 1)) return GM_E_ARG;
  for (int i = 0; i < n; i++) {
    if (khz[i] < (uint32_t)GM.split_khz) { n_lo++; if (down[i] < GM.open_cdb_lo) open_lo++; }
    else if (down[i] < GM.open_cdb_hi) open_hi++;
    if (down[i] >= GM.absorb_cdb) absorb++;
    if (down[i] > down[best]) best = i;
  }
  int n_hi = n - n_lo;
  lv->n_lo = (uint16_t)n_lo;
  lv->n_hi = (uint16_t)n_hi;
  lv->open_lo_pm = (uint16_t)(n_lo ? open_lo * 1000 / n_lo : 0);
  lv->open_hi_pm = (uint16_t)(n_hi ? open_hi * 1000 / n_hi : 0);
  lv->absorb_pm = (uint16_t)(absorb * 1000 / n);
  lv->best = down[best];
  lv->best_khz = khz[best];
  return GM_OK;
}

static GM_FN int gm_dec_ok(const gm_q_t *dec, int n_dec, const uint32_t *khz, int stride) {
  return dec && khz && n_dec >= 1 && stride >= 1 && n_dec <= GM_POINTS_MAX && (n_dec - 1) * stride < GM_POINTS_MAX;
}

GM_FN int gm_short_like(const gm_q_t *dec, int n_dec, const uint32_t *khz, int stride, uint8_t *is_short) {
  float re = 0.0f, im = 0.0f, cos2 = GM.short_cos * GM.short_cos;
  int count = 0, each = 0;
  if (!is_short || !gm_dec_ok(dec, n_dec, khz, stride)) return GM_E_ARG;
  for (int i = 0; i < n_dec; i++) {
    if (khz[i * stride] >= (uint32_t)GM.short_top_khz) continue;
    float r = (float)dec[i].re, m = (float)dec[i].im;
    re += r; im += m; count++;
    if (r < 0.0f && r * r >= cos2 * (r * r + m * m)) each++;
  }
  if (count < 4) return GM_E_ARG;
  // The mean points at -1, and so do most of the points one by one: a length of cable that is
  // open at its far end turns round and round, and its mean can point anywhere
  *is_short = re < 0.0f && re * re >= cos2 * (re * re + im * im) && each * 100 >= GM.short_pct * count;
  return GM_OK;
}

GM_FN int gm_same_reading(const gm_q_t *a, const gm_q_t *b, int n_dec, const uint32_t *khz, int stride, uint8_t *same) {
  int count = 0, alike = 0;
  if (!same || !b || !gm_dec_ok(a, n_dec, khz, stride)) return GM_E_ARG;
  float limit = GM.same_diff * (float)GM_Q_ONE;
  for (int i = 0; i < n_dec; i++) {
    if (khz[i * stride] >= (uint32_t)GM.same_top_khz) continue;
    float dr = (float)a[i].re - (float)b[i].re, di = (float)a[i].im - (float)b[i].im;
    count++;
    if (dr * dr + di * di <= limit * limit) alike++;
  }
  if (count < 4) return GM_E_ARG;
  *same = alike * 100 >= GM.same_pct * count;
  return GM_OK;
}

//------------------------------------------------------------------------------
// (c) What is this antenna
//------------------------------------------------------------------------------
static GM_FN int gm_answers_ok(const gm_answers_t *a) {
  return a && a->adapter <= GM_ADAPTER_LEFT_OFF && a->connector <= GM_CONN_OTHER && a->shape <= GM_SHAPE_OTHER && a->length <= 4 &&
         a->region >= 1 && a->region <= 3 && a->cmp_off <= GM_CMP_DIFFERENT && a->cmp_empty <= GM_CMP_DIFFERENT;
}
// A dip a verdict can be about: no echo, and its bottom inside the trace
static GM_FN int gm_real(const gm_dip_t *d) { return !d->echo_of && !(d->flags & GM_DF_EDGE); }
// Its 2:1 width reaches so far that it is a slope or a match over a wide range, not a dip to name
static GM_FN int gm_wide(const gm_dip_t *d) { return d->hi_khz && (float)d->hi_khz >= GM.dip_wide_ratio * (float)d->lo_khz; }

GM_FN int gm_identify(const gm_fit_t *fit, const gm_dips_t *dips, const gm_levels_t *lv, const gm_answers_t *ans, gm_id_t *id) {
  if (!fit || !lv || !id || !gm_dips_ok(dips) || !gm_answers_ok(ans)) return GM_E_ARG;
  if (!ans->whole) return GM_E_NOT_DONE;
  gm_id_t r = { GM_ID_NO_CLEAR_DIP, GM_DIPS_MAX, 0, 0, 0 };
  // The dip a verdict is about: the lowest of class moderate or better that is no echo, unless the
  // deepest is deeper by more than main_rel_cdb (an antenna often matches better by chance at some
  // dip far above the one it is made for); with none of that class, the deepest. A dip at 3, 5, 7 ... times the lowest
  // strong dip that only a pair keeps from being an echo is named with that dip, never before it.
  int best = -1;
  for (int i = 0; i < dips->n; i++)
    if (gm_real(&dips->dip[i]) && !gm_wide(&dips->dip[i]) && !(dips->dip[i].flags & GM_DF_PAIR) &&
        (best < 0 || gm_y(dips->dip[i].depth) > gm_y(dips->dip[best].depth))) best = i;
  for (int i = 0; i < best; i++)
    if (gm_real(&dips->dip[i]) && !gm_wide(&dips->dip[i]) && !(dips->dip[i].flags & GM_DF_PAIR) && dips->dip[i].cls >= GM_DIP_MODERATE &&
        gm_y(dips->dip[best].depth) - gm_y(dips->dip[i].depth) <= GM.main_rel_cdb) { best = i; break; }
  if (fit->bad) r.gates |= GM_G_CAL;
  if (fit->top_rough) r.gates |= GM_G_ROUGH_TOP;
  if (dips->comb == GM_COMB_BELOW) r.gates |= GM_G_BELOW;
  if (!dips->found && lv->n_lo && lv->open_lo_pm >= GM.open_pct_lo * 10 && (!lv->n_hi || lv->open_hi_pm >= GM.open_pct_hi * 10)) r.gates |= GM_G_REFLECTS;
  if (ans->short_like) r.gates |= GM_G_SHORT;
  if (lv->absorb_pm >= GM.absorb_pct * 10) r.gates |= GM_G_ABSORBS;
  if (dips->ripple && dips->comb != GM_COMB_ANTENNA && (dips->spacing_khz < (uint32_t)GM.ripple_spacing_khz || ans->shape == GM_SHAPE_MAGNET)) r.gates |= GM_G_RIPPLE;
  if (best >= 0) r.gates |= dips->dip[best].cls >= GM_DIP_MODERATE ? GM_G_DIP : GM_G_WEAK;
  if (lv->best >= GM.dip_min_cdb) r.gates |= GM_G_DEEP;
  if (ans->adapter == GM_ADAPTER_LEFT_OFF && ans->connector == GM_CONN_HOLE_NUT) r.gates |= GM_G_NO_ADAPTER;

  if (r.gates & GM_G_CAL) r.outcome = ans->recal ? GM_ID_CHECK_PARTS : GM_ID_CAL_AGAIN;
  else if (r.gates & GM_G_BELOW) { r.outcome = GM_ID_BELOW_100; r.khz = dips->first_khz; }
  else if (r.gates & GM_G_REFLECTS) {
    // The comparison that says why: with an adapter on, the reading with only the antenna off;
    // without one, the empty port as the calibration stored it
    int cmp = ans->adapter == GM_ADAPTER_ON || ans->cmp_empty == GM_CMP_NONE ? ans->cmp_off : ans->cmp_empty;
    if (r.gates & GM_G_SHORT) r.outcome = GM_ID_SHORT;
    else r.outcome = cmp == GM_CMP_SAME ? GM_ID_NO_CONTACT : cmp == GM_CMP_DIFFERENT ? GM_ID_NO_DIP : GM_ID_OPEN_ASK;
  }
  else if (r.gates & GM_G_ABSORBS) r.outcome = GM_ID_ABSORBS;
  else if (r.gates & GM_G_RIPPLE) r.outcome = GM_ID_CABLE;
  else if (r.gates & (GM_G_DIP | GM_G_WEAK)) { r.outcome = r.gates & GM_G_DIP ? GM_ID_VERDICT : GM_ID_WEAK; r.best = (uint8_t)best; }
  else { r.outcome = r.gates & GM_G_DEEP ? GM_ID_DEEP_NO_DIP : GM_ID_NO_CLEAR_DIP; r.khz = lv->best_khz; r.down = lv->best; }
  *id = r;
  return GM_OK;
}

// What the measurement alone gives family k for a dip: nothing here depends on the region
static GM_FN int gm_measure(const gm_dips_t *dips, int sel, int k) {
  const gm_family_t *m = &gm_families[k];
  const gm_dip_t *d = &dips->dip[sel];
  int score = 0;
  for (int part = 0; part < 2; part++) {
    uint32_t lo = part ? m->lo2 : m->lo, hi = part ? m->hi2 : m->hi;
    int s = 0;
    if (!hi) continue;
    if (d->hi_khz && !gm_wide(d) && d->lo_khz <= lo && hi <= d->hi_khz) s = GM.score_window;
    else if (gm_in(d->khz, lo, hi)) s = GM.score_centre;
    else {
      float f = (float)d->khz, off = d->khz < lo ? ((float)lo - f) / (float)lo : (f - (float)hi) / (float)hi;
      if (off <= GM.near_rel) s = GM.score_near;
      else if (off <= GM.far_rel) s = GM.score_far;
      if (d->khz > hi && (m->flags & GM_FF_GROUND) && off <= GM.ground_rel && s < GM.score_ground) s = GM.score_ground;
    }
    if (s > score) score = s;
  }
  if (d->cls == GM_DIP_WEAK) score = score * GM.mult_weak_pct / 100;
  else if (d->cls == GM_DIP_MODERATE && !(d->flags & GM_DF_HIGH)) score = score * GM.mult_moderate_pct / 100;
  if (score && m->partner >= 0) {                                          // the other band of a pair has a dip too
    for (int i = 0; i < dips->n; i++)
      if (i != sel && gm_real(&dips->dip[i]) && gm_in_family(dips->dip[i].khz, m->partner)) { score += GM.score_composite; break; }
  }
  return score > GM.score_meas_max ? GM.score_meas_max : score;
}
// What the answers add for family k; *clue: one of them speaks for it
static GM_FN int gm_priors(const gm_answers_t *ans, int length, int k, int *clue) {
  const gm_family_t *m = &gm_families[k];
  int add = 0, c = ans->connector ? m->conn[ans->connector - 1] : 0, s = 0, l = 0;
  if (ans->shape) s = m->shape_hi & GM_SH(ans->shape) ? GM.prior_shape_hi : m->shape_lo & GM_SH(ans->shape) ? GM.prior_shape_lo : 0;
  if (length) l = m->len_fit & GM_LEN(length) ? GM.prior_length : m->len_misfit & GM_LEN(length) ? -GM.prior_length : 0;
  add = c + s + l;
  *clue = c > 0 || s > 0 || l > 0;
  return add;
}
// Is the band at home in the region, at this frequency?
static GM_FN int gm_home(int k, int region, uint32_t f) {
  const gm_family_t *m = &gm_families[k];
  if (!(m->regions & (1u << (region - 1)))) return 0;
  return !(region == 1 && m->r1_hi && gm_in_family(f, k) && !gm_in(f, m->r1_lo, m->r1_hi));
}

// The families for dip sel, the best first, and the confidence word, with `length` as the answer to "How long is it?"
static GM_FN void gm_rank(const gm_dips_t *dips, int sel, const gm_answers_t *ans, int length, gm_verdict_t *v) {
  const gm_dip_t *d = &dips->dip[sel];
  int uhf = gm_in(d->khz, (uint32_t)GM.uhf_lo_khz, (uint32_t)GM.uhf_hi_khz), first_clue = 0;
  uint8_t rank[GM_LISTED_MAX];
  v->n = 0;
  v->all = 0;
  for (int k = 0; k < GM_FAMILY_COUNT; k++) {
    int clue, meas = gm_measure(dips, sel, k);
    if (meas < GM.list_min) continue;
    int total = meas + gm_priors(ans, length, k, &clue);
    total = total < 0 ? 0 : total > 100 ? 100 : total;
    // Its place: 70 cm, then the region's own service, for a dip where those meet; then by the
    // total; then a band at home in the region before one that is not; then the table's order
    int home = gm_home(k, ans->region, d->khz), flags = gm_families[k].flags;
    int place = uhf && (flags & GM_FF_UHF) ? 3 : uhf && (flags & GM_FF_SERVICE) && home ? 2 : 1;
    int key = place * 512 + total * 2 + home, at = v->n;
    v->all |= 1u << k;
    while (at > 0 && rank[at - 1] * 512 + v->total[at - 1] * 2 + gm_home(v->family[at - 1], ans->region, d->khz) < key) at--;
    if (at >= GM_LISTED_MAX) continue;
    for (int j = v->n < GM_LISTED_MAX ? v->n : GM_LISTED_MAX - 1; j > at; j--) {
      v->family[j] = v->family[j - 1]; v->total[j] = v->total[j - 1]; v->meas[j] = v->meas[j - 1]; rank[j] = rank[j - 1];
    }
    v->family[at] = (uint8_t)k; v->total[at] = (uint8_t)total; v->meas[at] = (uint8_t)meas; rank[at] = (uint8_t)place;
    if (v->n < GM_LISTED_MAX) v->n++;
  }
  v->conf = GM_CONF_NONE;
  v->also = GM_FAMILY_NONE;
  if (!v->n) return;
  // The best of the others by its points (the first of them in the list, if several have as many),
  // and whether one of them is level with the first or ahead of it with nothing but the list's
  // order between them: the region does not tell the two apart
  int next = 0, level = 0, home0 = gm_home(v->family[0], ans->region, d->khz);
  for (int j = 1; j < v->n; j++) {
    if (v->total[j] > v->total[next] || !next) next = j;
    if (v->total[j] > v->total[0] || (v->total[j] == v->total[0] && gm_home(v->family[j], ans->region, d->khz) >= home0)) level = 1;
  }
  int lead = v->total[0] - (next ? v->total[next] : 0);
  gm_priors(ans, length, v->family[0], &first_clue);
  // Never more than LIKELY: a band made for 75 ohm, a dip from split_khz up, and a pair whose
  // other dip is up there
  int capped = (gm_families[v->family[0]].flags & GM_FF_OHM75) || (d->flags & GM_DF_HIGH), partner = gm_families[v->family[0]].partner;
  for (int i = 0; partner >= 0 && i < dips->n; i++)
    if (i != sel && gm_real(&dips->dip[i]) && (dips->dip[i].flags & GM_DF_HIGH) && gm_in_family(dips->dip[i].khz, partner)) capped = 1;
  // No word at all: a weak dip; another family level with the first; a hole-and-nut plug with its
  // adapter left off, whose pins do not touch
  if (d->cls == GM_DIP_WEAK || level || (ans->adapter == GM_ADAPTER_LEFT_OFF && ans->connector == GM_CONN_HOLE_NUT)) v->conf = GM_CONF_NONE;
  else if (!capped && v->total[0] >= GM.very_total && lead >= GM.very_lead && v->meas[0] >= GM.very_meas) v->conf = GM_CONF_VERY;
  else if (v->total[0] >= GM.likely_total && first_clue) v->conf = GM_CONF_LIKELY;
  if (next && lead <= GM.also_within) v->also = v->family[next];
}

GM_FN int gm_classify(const gm_dips_t *dips, int sel, const gm_answers_t *ans, uint32_t top_khz, gm_verdict_t *v) {
  if (!v || !gm_dips_ok(dips) || !gm_answers_ok(ans) || sel < 0 || sel >= dips->n || !gm_real(&dips->dip[sel])) return GM_E_ARG;
  const gm_dip_t *d = &dips->dip[sel];
  gm_verdict_t r, other;
  gm_rank(dips, sel, ans, ans->length, &r);
  r.head = GM_HEAD_ONE;
  r.head_khz[0] = d->khz;
  r.head_khz[1] = 0;
  r.partner = GM_DIPS_MAX;
  r.foreign = r.no_dip_5g = r.len_matters = 0;
  if (r.n) {
    const gm_family_t *m = &gm_families[r.family[0]];
    // Two dips, one verdict: the deepest dip in the band that makes a pair with the first family's
    if (m->partner >= 0) {
      for (int i = 0; i < dips->n; i++)
        if (i != sel && gm_real(&dips->dip[i]) && gm_in_family(dips->dip[i].khz, m->partner) &&
            (r.partner == GM_DIPS_MAX || gm_y(dips->dip[i].depth) > gm_y(dips->dip[r.partner].depth))) r.partner = (uint8_t)i;
    }
    if (r.partner != GM_DIPS_MAX) {
      uint32_t f = dips->dip[r.partner].khz;
      r.head = GM_HEAD_AND;
      r.head_khz[0] = f < d->khz ? f : d->khz;
      r.head_khz[1] = f < d->khz ? d->khz : f;
    } else if (r.n > 1 && m->name_khz && gm_families[r.family[1]].name_khz && r.meas[0] == GM.score_window && r.meas[1] == GM.score_window) {
      uint32_t f = gm_families[r.family[1]].name_khz;                      // one dip that covers two bands, each called by one frequency
      r.head = GM_HEAD_RANGE;
      r.head_khz[0] = f < m->name_khz ? f : m->name_khz;
      r.head_khz[1] = f < m->name_khz ? m->name_khz : f;
    }
    r.foreign = (m->flags & GM_FF_FOREIGN) && !(m->regions & (1u << (ans->region - 1)));
    if ((m->flags & GM_FF_WIFI24) && top_khz >= (uint32_t)GM.wifi5_hi_khz) {
      r.no_dip_5g = 1;
      for (int i = 0; i < dips->n; i++) if (gm_in(dips->dip[i].khz, (uint32_t)GM.wifi5_lo_khz, (uint32_t)GM.wifi5_hi_khz)) r.no_dip_5g = 0;
    }
  }
  // Would knowing the length change the first family or the confidence word?
  gm_rank(dips, sel, ans, 0, &other);
  uint8_t fam0 = other.n ? other.family[0] : GM_FAMILY_NONE, conf0 = other.conf;
  for (int length = 1; length <= 4; length++) {
    gm_rank(dips, sel, ans, length, &other);
    if ((other.n ? other.family[0] : GM_FAMILY_NONE) != fam0 || other.conf != conf0) r.len_matters = 1;
  }
  for (int j = r.n; j < GM_LISTED_MAX; j++) { r.family[j] = GM_FAMILY_NONE; r.total[j] = r.meas[j] = 0; }
  *v = r;
  return GM_OK;
}

//------------------------------------------------------------------------------
// (d) Tune an antenna
//------------------------------------------------------------------------------
static GM_FN int gm_target_ok(uint32_t khz) { return khz >= (uint32_t)GM.tune_lo_khz && khz <= (uint32_t)GM.tune_hi_khz; }

GM_FN int gm_tune_window(uint32_t target_khz, gm_window_t *w) {
  if (!w || !gm_target_ok(target_khz)) return GM_E_ARG;
  float t = (float)target_khz;
  uint32_t lo = (uint32_t)(GM.find_lo * t), hi = (uint32_t)(GM.find_hi * t), down = (uint32_t)(t / GM.third_reach);
  gm_window_t r;
  r.clipped = lo < (uint32_t)GM.tune_lo_khz;
  r.lo_khz = r.clipped ? (uint32_t)GM.tune_lo_khz : lo;
  r.hi_khz = hi > (uint32_t)GM.tune_hi_khz ? (uint32_t)GM.tune_hi_khz : hi;
  if (down < (uint32_t)GM.tune_lo_khz) down = (uint32_t)GM.tune_lo_khz;
  r.down_khz = down < r.lo_khz ? down : r.lo_khz;
  r.third = target_khz >= (uint32_t)GM.third_min_khz;
  r.fifth = target_khz >= (uint32_t)GM.fifth_min_khz;
  r.low_target = !r.third;
  // A dip in the window whose third would be below the trace: only the next dip up can tell a 3/4-wave mode
  r.up_khz = r.hi_khz;
  if (r.low_target || r.lo_khz < (uint32_t)(GM.third_mult * GM.tune_lo_khz)) r.up_khz = (uint32_t)((float)r.hi_khz * GM.mode_ratio * (1.0f + 2.0f * GM.echo_tol));
  *w = r;
  return GM_OK;
}

static GM_FN int gm_dip_khz_ok(uint32_t khz) { return khz >= 1000u && khz <= 0x00FFFFFFu; }   // (1 MHz to 16 GHz: far more than the guide measures)

GM_FN int gm_cut_plain(uint32_t dip_khz, uint32_t target_khz, float *mm) {
  if (!mm || !gm_dip_khz_ok(dip_khz) || !gm_target_ok(target_khz)) return GM_E_ARG;
  *mm = GM.wire_mm_mhz * 1000.0f / (float)dip_khz - GM.wire_mm_mhz * 1000.0f / (float)target_khz;
  return GM_OK;
}

GM_FN int gm_cut_loaded(uint32_t dip_khz, uint32_t target_khz, uint32_t len_mm, float *mm) {
  if (!mm || !gm_dip_khz_ok(dip_khz) || !gm_target_ok(target_khz) || len_mm < (uint32_t)GM.len_min_mm || len_mm > (uint32_t)GM.len_max_mm) return GM_E_ARG;
  *mm = (float)len_mm * ((float)target_khz - (float)dip_khz) / (float)target_khz;
  return GM_OK;
}

// A float that is 0 or more, as a whole number of at most `most`, rounded down
static GM_FN int gm_whole(float x, int most) { return !(x > 0.0f) ? 0 : x >= (float)most ? most : (int)x; }

GM_FN int gm_tune_decide(const gm_tune_in_t *in, gm_tune_out_t *out) {
  if (!in || !out) return GM_E_ARG;
  if (!in->done) return GM_E_NOT_DONE;
  if (in->kind < GM_KIND_CUT || in->kind > GM_KIND_LEGS || in->coil > 1 || in->touch > GM_TOUCH_NOT_QUIET || !gm_target_ok(in->target_khz) ||
      in->swr_t100 < 100 || in->n_cuts > GM_CUTS_MAX) return GM_E_ARG;
  int loaded = in->coil && in->kind != GM_KIND_SLIDE, slide = in->kind == GM_KIND_SLIDE;
  if (loaded && (in->len_mm < GM.len_min_mm || in->len_mm > GM.len_max_mm)) return GM_E_ARG;
  gm_tune_out_t r = { GM_T_ROUGH, 0, 0, 0, 0, 0, 0, 0, 0.0f };
  gm_window_t win;
  float target = (float)in->target_khz, wire = GM.wire_mm_mhz * 1000.0f;   // (mm kHz)
  gm_tune_window(in->target_khz, &win);

  if (!in->cal_ok) r.conds |= GM_C_ROUGH;
  if (slide && win.clipped && in->first) r.conds |= GM_C_PUSH_IN;
  if (in->touch == GM_TOUCH_NOT_QUIET) r.conds |= GM_C_TOUCH;
  if (in->swr_t100 <= GM.swr_good_x100) r.conds |= GM_C_SWR_GOOD;
  if (in->swr_t100 > GM.swr_ok_x100) r.conds |= GM_C_SWR_HIGH;
  if (!in->have_dip) r.conds |= GM_C_NO_DIP;
  else {
    uint8_t steady = 0;
    const gm_dip_t *second = in->have_dip2 ? &in->dip2 : &in->dip;         // (a second reading without the dip: not steady, judged on the first)
    if (!gm_dip_khz_ok(in->dip.khz) || !gm_dip_khz_ok(second->khz) || gm_steady(&in->dip, second, &steady) != GM_OK) return GM_E_ARG;
    if (in->dip.depth < GM_DOWN_MIN || in->dip.depth > GM_DOWN_MAX || second->depth < GM_DOWN_MIN || second->depth > GM_DOWN_MAX) return GM_E_ARG;
    if (!in->have_dip2) steady = 0;
    if (in->low_khz && (!gm_dip_khz_ok(in->low_khz) || in->low_down < GM_DOWN_MIN || in->low_down > GM_DOWN_MAX)) return GM_E_ARG;
    if (in->next_khz && !gm_dip_khz_ok(in->next_khz)) return GM_E_ARG;
    r.dip_khz = in->dip.khz / 2 + second->khz / 2 + (in->dip.khz & second->khz & 1u);
    float dip = (float)r.dip_khz, tol = GM.tol_read * target;
    if (!steady) r.conds |= GM_C_UNSTEADY;

    // A mode that is not the one to tune
    if (in->low_khz && (gm_y(in->low_down) >= GM.third_abs_cdb || gm_y(in->low_down) >= gm_y(in->dip.depth) - GM.third_rel_cdb)) {
      float ratio = dip / (float)in->low_khz;
      if (win.third && gm_near(ratio, (float)GM.third_mult, GM.echo_tol)) r.mult = (uint8_t)GM.third_mult;
      else if (win.fifth && gm_near(ratio, (float)GM.fifth_mult, GM.echo_tol)) r.mult = (uint8_t)GM.fifth_mult;
      if (r.mult) { r.conds |= GM_C_THIRD; r.main_khz = in->low_khz; }
      // A dip at 3/5 of the one followed is the 3/4-wave mode under a 5/4-wave one, if a fifth of it would be below the trace
      else if (dip < (float)(GM.fifth_mult * GM.tune_lo_khz) && gm_near(ratio, GM.mode_ratio, GM.echo_tol)) r.conds |= GM_C_TOO_LONG;
    }
    // The main dip of a 3/4-wave mode cannot be seen if it is below the trace: for every target
    // that low, and whenever a third of the dip followed is, whatever the target
    if ((win.low_target || dip < (float)(GM.third_mult * GM.tune_lo_khz)) && in->next_khz && gm_near((float)in->next_khz / dip, GM.mode_ratio, GM.echo_tol))
      r.conds |= GM_C_TOO_LONG;

    // The cuts so far: how long it was before each, what the last one should have done, and the
    // antenna's own figure as a line through all of them. The figure is how much of its period
    // (one over the frequency: what the length of a wire is in proportion to) a mm takes off, as
    // a part of the period it had before the first cut. A line in kHz to the mm would reckon too
    // long a cut, the more so the further there is to go: the kHz a mm is worth grow as it shortens.
    float cut_sum = 0.0f, fit_cs = 0.0f, fit_cc = 0.0f, length = loaded ? (float)in->len_mm : 0.0f, k_own = 0.0f;
    for (int i = 0; i < in->n_cuts; i++) {
      float was = (float)in->was_khz[i], cut = (float)in->cut_mm10[i] * 0.1f, now = i + 1 < in->n_cuts ? (float)in->was_khz[i + 1] : dip;
      if (!gm_dip_khz_ok(in->was_khz[i]) || !in->cut_mm10[i]) return GM_E_ARG;
      float before = loaded ? length - cut_sum : wire / was;               // its length before this cut
      if (!(cut < GM.cut_max_part * before)) return GM_E_ARG;              // (nobody confirms cutting nearly all of it off)
      cut_sum += cut;
      fit_cs += cut_sum * ((now - (float)in->was_khz[0]) / now);
      fit_cc += cut_sum * cut_sum;
      if (i + 1 == in->n_cuts) {
        float moved = dip - was, predicted = was * cut / (before - cut), read = GM.tol_read * was;
        float least = (loaded ? GM.plaus_lo_loaded : GM.plaus_lo_plain) * predicted;
        if (moved < -read) r.conds |= GM_C_AWAY;
        else if (least >= read && moved < least) r.conds |= GM_C_STUCK;    // (judged only where a cut that small can be read at all)
        else if (moved - GM.plaus_hi * predicted > read) r.conds |= GM_C_JUMPED;
      }
    }
    if (in->n_cuts) {
      k_own = fit_cs / fit_cc;
      if (k_own > 0.0f && dip - (float)in->was_khz[0] >= (float)GM.learn_shift_x * GM.tol_read * dip &&
          cut_sum * 10.0f >= (float)(GM.learn_cut_x * GM.tol_cut_mm10)) r.conds |= GM_C_LEARNED;
    }

    // Where the dip is against the target, and what is reckoned to be left to take off
    if (dip < target * (1.0f - GM.far_off)) r.conds |= GM_C_FAR;
    if (dip - target > tol) r.conds |= GM_C_ABOVE;
    else if (target - dip <= tol) r.conds |= GM_C_ON_FREQ;
    // Plain wire: learning can only make what is reckoned smaller than the formula's, and the
    // part of it advised goes from cut_first to cut_learned (plan D7). With a coil the length
    // entered reckons too little (the coil is part of its length), so what is learned may reckon
    // more, up to that estimate over plaus_lo_loaded; the part advised stays cut_first.
    float est = 0.0f, part = (r.conds & GM_C_LEARNED) && !loaded ? GM.cut_learned : GM.cut_first;
    if (dip < target) {
      float own = r.conds & GM_C_LEARNED ? (float)in->was_khz[0] * (target - dip) / (dip * target) / k_own : 0.0f;
      if (loaded) {
        est = (length - cut_sum) * (target - dip) / target;
        if (r.conds & GM_C_LEARNED) est = own < est / GM.plaus_lo_loaded ? own : est / GM.plaus_lo_loaded;
      } else {
        est = wire / dip - wire / target;
        if ((r.conds & GM_C_LEARNED) && own < est) est = own;
      }
      if (!(est > 0.0f)) est = 0.0f;
    }
    int step = in->target_khz < (uint32_t)GM.min_step_khz ? GM.min_step_lo_mm10 : GM.min_step_hi_mm10;
    int est10 = gm_whole(est * 10.0f, 60000), pct10 = gm_whole((target - dip) / target * 1000.0f, 1000);
    if (!(r.conds & (GM_C_ABOVE | GM_C_ON_FREQ)) && (slide ? pct10 < GM.slide_min_pct10 : est10 < step)) r.conds |= GM_C_SMALL;
    if (!slide && !(r.conds & (GM_C_ABOVE | GM_C_ON_FREQ))) r.est_mm = est;

    // The advice, should the order below come to it
    if (slide) {
      if (r.conds & GM_C_ABOVE) pct10 = gm_whole((dip - target) / target * 1000.0f, 1000);
      pct10 -= pct10 % GM.slide_round_pct10;
      r.pct10 = (uint16_t)(pct10 < GM.slide_min_pct10 ? GM.slide_min_pct10 : pct10);
    } else {
      int cut10 = gm_whole(part * est * 10.0f, 60000);
      cut10 -= cut10 % GM.cut_round_mm10;
      if (cut10 < step) cut10 = step;                                      // (only shown when est10 is the step or more: never above what is reckoned)
      r.cut_mm10 = (uint16_t)cut10;
    }
  }

  // The order (plan D7): the first that holds
  uint32_t c = r.conds;
  if (c & GM_C_ROUGH) r.outcome = GM_T_ROUGH;
  else if (c & GM_C_PUSH_IN) r.outcome = GM_T_PUSH_IN;
  else if (c & GM_C_NO_DIP) r.outcome = GM_T_NO_DIP;
  else if (c & GM_C_UNSTEADY) r.outcome = GM_T_NOT_STEADY;
  else if (c & GM_C_THIRD) r.outcome = GM_T_THIRD;
  else if (c & GM_C_TOO_LONG) r.outcome = GM_T_TOO_LONG;
  else if (c & GM_C_AWAY) r.outcome = GM_T_WRONG_WAY;
  else if (c & GM_C_STUCK) r.outcome = GM_T_NO_MOVE;
  else if (c & GM_C_JUMPED) { r.outcome = GM_T_NOT_STEADY; r.drop = 1; }
  else if (c & GM_C_FAR) r.outcome = GM_T_FAR_OFF;
  else if (in->cable && (c & (GM_C_ON_FREQ | GM_C_SMALL))) r.outcome = GM_T_ON_FREQ;
  else if (!in->cable && (c & GM_C_SWR_GOOD)) r.outcome = GM_T_ON_TARGET;
  else if (!in->cable && (c & GM_C_ON_FREQ) && (c & GM_C_SWR_HIGH)) r.outcome = GM_T_RIGHT_LEN;
  else if (c & GM_C_ABOVE) r.outcome = slide ? GM_T_LENGTHEN : GM_T_TOO_SHORT;
  else if (c & GM_C_ON_FREQ) r.outcome = GM_T_GOOD;                        // (no cable, SWR between good and stuck: nothing to cut inside the reading tolerance)
  else if (c & GM_C_SMALL) r.outcome = c & GM_C_SWR_HIGH ? GM_T_CLOSE : GM_T_GOOD;
  else if (!slide && (c & GM_C_TOUCH)) r.outcome = GM_T_NOT_QUIET;
  else r.outcome = slide ? GM_T_SHORTEN : in->kind == GM_KIND_LEGS ? GM_T_LEGS : GM_T_CUT;
  // Only an advice carries a figure
  if (r.outcome != GM_T_CUT && r.outcome != GM_T_LEGS) r.cut_mm10 = 0;
  if (r.outcome != GM_T_SHORTEN && r.outcome != GM_T_LENGTHEN) r.pct10 = 0;
  if (r.outcome != GM_T_THIRD) { r.main_khz = 0; r.mult = 0; }
  if (r.outcome <= GM_T_FAR_OFF) r.est_mm = 0.0f;
  *out = r;
  return GM_OK;
}

GM_FN int gm_touch_test(const gm_touch_t *off, const gm_touch_t *held, uint8_t *result) {
  if (!off || !held || !result) return GM_E_ARG;
  if ((off->have_dip && (!gm_dip_khz_ok(off->dip_khz) || off->swr_t100 < 100)) || (held->have_dip && (!gm_dip_khz_ok(held->dip_khz) || held->swr_t100 < 100))) return GM_E_ARG;
  uint8_t r = GM_TT_CANNOT_TELL;                                           // nothing to compare is never QUIET
  if (off->have_dip && !held->have_dip) r = GM_TT_NOT_QUIET;               // holding it made the dip go away
  else if (off->have_dip && held->have_dip) {
    float a = (float)off->dip_khz, b = (float)held->dip_khz, moved = a > b ? a - b : b - a;
    int swr = (int)off->swr_t100 - (int)held->swr_t100;
    if (swr < 0) swr = -swr;
    r = moved > GM.touch_shift * a || swr > GM.touch_swr_x100 ? GM_TT_NOT_QUIET : GM_TT_QUIET;
  }
  *result = r;
  return GM_OK;
}

//------------------------------------------------------------------------------
// The same numbers on every machine
//------------------------------------------------------------------------------
static GM_FN uint32_t gm_mix(uint32_t h, float x) {
  gm_bits_t b;
  b.f = x;
  return (h ^ b.u) * 16777619u;
}
GM_FN uint32_t gm_self_figure(void) {
  uint32_t h = 2166136261u, seed = 1;
  for (int i = 0; i < 512; i++) {
    seed = seed * 1664525u + 1013904223u;
    float u = (float)((seed >> 8) & 0xFFFFu) / 65536.0f;                   // each from 0 to just under 1
    seed = seed * 1664525u + 1013904223u;
    float v = (float)((seed >> 8) & 0xFFFFu) / 65536.0f;
    float p = gm_exp2((u - 0.5f) * 60.0f);
    h = gm_mix(h, p);
    h = gm_mix(h, gm_log2(p * (1.0f + v)));
    h = gm_mix(h, sqrtf(u + v * v));
    h = gm_mix(h, u / (v + 0.25f));
    int down = gm_down_of_power(u * u + v * 1e-4f);
    h = gm_mix(h, gm_rho_of_down(down));
    h = (h ^ (uint32_t)down) * 16777619u;
    h = (h ^ (uint32_t)gm_swr100_of_rho(u)) * 16777619u;
    gm_c_t open = { 1.0f - 0.2f * u, 0.3f * v }, sht = { 0.1f * v - 1.0f, 0.2f * u }, load = { 0.05f * u, -0.05f * v };
    gm_c_t raw = { u - 0.5f, v - 0.5f }, gamma = { 0.0f, 0.0f };
    float mm = 0.0f;
    if (gm_correct(raw, open, sht, load, &gamma) == GM_OK) { h = gm_mix(h, gamma.re); h = gm_mix(h, gamma.im); }
    if (gm_cut_plain(800000u + (uint32_t)(u * 100000.0f), 915000u, &mm) == GM_OK) h = gm_mix(h, mm);
  }
  return h;
}
