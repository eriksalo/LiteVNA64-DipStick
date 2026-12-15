/*
 * Antenna Guide: its maths (dt_guide_math.c). The one-port correction on the
 * guide's own grid and the checks of a calibration; from a corrected trace the
 * reflection size, the dips and what the survey shows; the classifier; the
 * arithmetic of tuning (LITEVNA64/doc/antenna-guide-plan.md, D2 to D7).
 *
 * Pure C: no I/O, nothing global written, nothing of the port, the display or
 * the measurement job. The firmware and the PC harness (tools/sim/gm_test.c)
 * compile the same file and get the same numbers: single precision
 * throughout, and nothing from the maths library. A square root is the
 * processor's own instruction on both sides (-fno-math-errno), whose result
 * the IEEE standard fixes; logarithms and powers are worked out here, with
 * +, -, * and / alone.
 *
 * Every function that can refuse returns GM_OK or a GM_E_... and, when it
 * refuses, leaves everything its pointers lead to as it was.
 *
 * LITEVNA64/guide_port.c calls (a) to (c); (d) waits for tuning. Every threshold and every
 * band is a row of dt_guide_tab.h, and LITEVNA64/doc/guide-thresholds.md says
 * of each where its value comes from: most are still starting values.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#pragma once
#include <stdint.h>
#include "dt_guide_tab.h"

// In the firmware the guide's code and tables lie after the code that was there before it
// (GD_FN and GD_RO of dt_guide.h; link.ld)
#ifdef __arm__
#define GM_FN __attribute__((section(".guide_text")))
#define GM_RO __attribute__((section(".guide_rodata")))
#else
#define GM_FN
#define GM_RO
#endif

// The table as the code reads it: GM.name
#define GM_ROW_F(name, value, unit, decides, source) float name;
#define GM_ROW_I(name, value, unit, decides, source) int32_t name;
typedef struct { GM_THRESHOLDS(GM_ROW_F, GM_ROW_I) } gm_thresholds_t;
#undef GM_ROW_F
#undef GM_ROW_I
#define GM_ROW_F(name, value, unit, decides, source) value,
#define GM_ROW_I(name, value, unit, decides, source) value,
static const gm_thresholds_t GM = { GM_THRESHOLDS(GM_ROW_F, GM_ROW_I) };
#undef GM_ROW_F
#undef GM_ROW_I

typedef struct {
  uint32_t lo, hi, lo2, hi2, r1_lo, r1_hi;     // kHz
  uint32_t name_khz;
  uint8_t regions, flags;
  int8_t partner;
  uint8_t len_fit, len_misfit;                 // GM_LEN() of each
  int8_t conn[5];                              // points by connector, GM_CONN_... - 1
  uint16_t shape_hi, shape_lo;                 // GM_SH() of each
} gm_family_t;
#define GM_ROW_COUNT(...) + 1
enum { GM_FAMILY_COUNT = 0 GM_FAMILIES(GM_ROW_COUNT) };
#undef GM_ROW_COUNT
extern const gm_family_t gm_families[GM_FAMILY_COUNT];
#define GM_FAMILY_NONE 255

// How things are kept (not thresholds: what a figure can hold)
#define GM_POINTS_MAX 1280        // the most points a trace has (plan D2)
#define GM_DOWN_MIN  (-2000)      // a trace point: how far the reflection is down, in 0.01 dB; below 0 more comes back than went out
#define GM_DOWN_MAX  6000
#define GM_Q_ONE     8192         // a reflection kept in 16 bits: this is 1
#define GM_DIPS_MAX  24           // dips kept from one trace
#define GM_CUTS_MAX  12           // confirmed cuts one tuning run can hold

enum { GM_OK = 0,
       GM_E_ARG,                  // an argument is missing or out of its range
       GM_E_NUMBER,               // a reading is not a number
       GM_E_SINGULAR,             // OPEN, SHORT and LOAD are too close to one another to solve this point
       GM_E_NOT_DONE };           // the measurement was stopped: nothing is concluded from part of one

typedef struct { float re, im; } gm_c_t;          // a reading or a reflection
typedef struct { int16_t re, im; } gm_q_t;        // a reflection in 16 bits (GM_Q_ONE)

//------------------------------------------------------------------------------
// (a) The correction and the checks of a calibration
//------------------------------------------------------------------------------
typedef struct { gm_c_t ed, es, er; } gm_terms_t; // directivity, source match, tracking
// The three error terms at one point from the raw readings of OPEN, SHORT and LOAD
int gm_cal_terms(gm_c_t open, gm_c_t sht, gm_c_t load, gm_terms_t *t);
// ... and a raw reading corrected with them
int gm_cal_apply(const gm_terms_t *t, gm_c_t raw, gm_c_t *gamma);
// The same in one step, straight from the three stored readings: what the unit does. Written so
// that the three parts themselves come out as exactly +1, -1 and 0.
int gm_correct(gm_c_t raw, gm_c_t open, gm_c_t sht, gm_c_t load, gm_c_t *gamma);
// Two captures of one point: *agree 0 if one is to be taken again. open, sht: the stored raw
// readings of OPEN and SHORT at this point, which say what a full reflection reads there, or both
// NULL while they are not stored (the OPEN and the SHORT step themselves).
int gm_agree(gm_c_t a, gm_c_t b, const gm_c_t *open, const gm_c_t *sht, uint8_t *agree);
// Three neighbouring points: *outlier 1 if the middle one stands alone (it is then measured
// again). open, sht: as for gm_agree(), at the middle point.
int gm_outlier(gm_c_t before, gm_c_t mid, gm_c_t after, const gm_c_t *open, const gm_c_t *sht, uint8_t *outlier);
// Off-grid self-test: a raw reading half-way between two grid points against their mean, as a part of |OPEN - SHORT|
int gm_offgrid(gm_c_t at, gm_c_t next, gm_c_t mid, gm_c_t open, gm_c_t sht, float *resid, uint8_t *pass);
// The wrong-part check on the raw readings stored so far. step 1: SHORT has just been measured;
// 2: LOAD has. Only points below wp_top_khz vote, and more than half of them must agree.
enum { GM_PART_OK, GM_PART_OPEN_AGAIN,   // this reading is the OPEN's once more
       GM_PART_SHORT_AGAIN,              // (step 2) the LOAD's reading is the SHORT's once more
       GM_PART_LOAD_HERE,                // (step 1) this reading is far smaller than the OPEN's: a LOAD
       GM_PART_UNCLEAR };                // OPEN and this one do not make a pair: one of them is wrong
int gm_cal_wrong_part(int step, const gm_c_t *open, const gm_c_t *sht, const gm_c_t *load, const uint32_t *khz, int n, uint8_t *verdict);
// The empty-port reading, corrected: every stride-th point of the grid. It must read as an open.
enum { GM_EMPTY_OK, GM_EMPTY_SWAPPED,    // close to -1: OPEN and SHORT were swapped
       GM_EMPTY_LOAD,                    // far from a size of 1: the LOAD was misplaced
       GM_EMPTY_ODD };                   // the right size, pointing neither way
int gm_cal_empty(const gm_q_t *dec, int n_dec, const uint32_t *khz, int stride, uint8_t *verdict);
// Does the calibration still fit? More coming back than went out, at enough points of one zone,
// says it does not. whole 0: the survey is still running, and only zones measured to their end count.
typedef struct { uint8_t bad, zone, top_rough; } gm_fit_t;   // zone: the first that failed (0 the lowest)
int gm_cal_fits(const int16_t *down, const uint32_t *khz, int n, int whole, gm_fit_t *fit);

//------------------------------------------------------------------------------
// (b) A reading, a trace, its dips
//------------------------------------------------------------------------------
typedef struct { float rho; int16_t down; uint16_t swr100; uint8_t pct_back, swr_floor, pct_floor; } gm_reading_t;
// A corrected reflection as the guide shows it: its size, how far down in 0.01 dB, SWR x 100
// (9999 at most) and the per cent that bounce back. swr_floor 1: the SWR is better than the guide
// says in figures ("SWR 1.2 or better"); pct_floor 1: so is the per cent ("under 1% bounces back"). ref_ohm is the reference the figures are for:
// 50, the calibration's own, changes nothing; another (75) re-reads the reflection against it.
int gm_reading(gm_c_t gamma, int ref_ohm, gm_reading_t *r);
int gm_swr100_of_down(int down, uint16_t *swr100);
int gm_q_of(gm_c_t gamma, gm_q_t *q);
enum { GM_WORD_GOOD, GM_WORD_OK, GM_WORD_HIGH };
int gm_swr_word(int swr100, uint8_t *word);
// SWR x 100 at a frequency inside a trace, between its two nearest points
int gm_swr_at(const int16_t *down, const uint32_t *khz, int n, uint32_t at_khz, uint16_t *swr100);

enum { GM_DIP_WEAK = 1, GM_DIP_MODERATE, GM_DIP_STRONG };
#define GM_DF_EDGE   0x01    // the trace ends before the curve has come up by dip_fit_cdb: its bottom may lie outside
#define GM_DF_HIGH   0x02    // at or above split_khz
#define GM_DF_PAIR   0x04    // at 3, 5, 7 ... times the lowest strong dip, and no echo only because the two make a pair
typedef struct {
  uint32_t khz;              // its centre: a parabola through the points within dip_fit_cdb of the deepest (fit_gap_min)
  uint32_t lo_khz, hi_khz;   // where the SWR is swr_ok or less (0, 0: nowhere)
  int16_t depth, prom;       // how far down at the deepest point, and how far it stands out, in 0.01 dB
  uint16_t idx;              // the deepest point
  uint8_t cls;               // GM_DIP_...
  uint8_t echo_of;           // 1 + the dip it is an echo of, 0 none
  uint8_t flags, spare;
} gm_dip_t;
enum { GM_COMB_NONE, GM_COMB_ANTENNA,    // evenly spaced, the lowest at half the spacing: one antenna and its echoes
       GM_COMB_BELOW };                  // ... the lowest at 1.5 times the spacing (or 2.5, 3.5): the main dip is below the trace
typedef struct {
  gm_dip_t dip[GM_DIPS_MAX]; // lowest frequency first; when there are more, the shallowest are left out
  uint8_t n, found;          // kept, and found in all (255 at most)
  uint8_t even;              // the lowest even_span of those not at an edge: evenly spaced (even_cv)
  uint8_t ripple;            // ... and enough of them, alike enough in depth, to be a cable's
  uint8_t comb;              // GM_COMB_...
  uint8_t base;              // 1 + the lowest strong dip, 0 none
  uint16_t spacings;         // spacings between those dips, each and the next
  uint16_t spread_pm;        // how much they scatter: standard deviation over mean, per mille (9999 at most)
  int16_t depth_span;        // the deepest of those dips less the shallowest, in 0.01 dB (nothing deeper than dip_cap_cdb)
  uint32_t spacing_khz;      // their mean
  uint32_t first_khz;        // the lowest of them
  uint32_t main_khz;         // GM_COMB_BELOW: where the main dip must be
} gm_dips_t;
// The dips of a trace, with their echoes marked and the spacing judged
int gm_find_dips(const int16_t *down, const uint32_t *khz, int n, gm_dips_t *dips);
// The dip a close-up shows: *found 1 and the dip around its deepest point, or 0, with *dip left
// alone, if that point is the first or the last or is not dip_min_cdb down
int gm_trace_dip(const int16_t *down, const uint32_t *khz, int n, gm_dip_t *dip, uint8_t *found);
// A close-up of one dip of a list: *confirmed 1 and the dip as the close-up has it (echo_of kept), or 0 and *fine as *coarse
int gm_closeup(const int16_t *down, const uint32_t *khz, int n, const gm_dip_t *coarse, gm_dip_t *fine, uint8_t *confirmed);
// After close-ups have changed or removed dips of a list: the echoes and the spacing once more
int gm_retag(gm_dips_t *dips);
// Two readings of one dip, one after the other: *steady 0 if they differ (plan D7)
int gm_steady(const gm_dip_t *a, const gm_dip_t *b, uint8_t *steady);

// What a whole trace shows besides its dips
typedef struct {
  uint16_t open_lo_pm, open_hi_pm;   // per mille of the points below, and from, split_khz that are open-like
  uint16_t absorb_pm;                // per mille of all points that are absorb_cdb down or more
  uint16_t n_lo, n_hi;               // points below and from split_khz
  int16_t best;                      // the deepest point
  uint32_t best_khz;
} gm_levels_t;
int gm_levels(const int16_t *down, const uint32_t *khz, int n, gm_levels_t *lv);
// The points below short_top_khz of every stride-th corrected reading: *is_short 1 if their mean and short_pct of them point at -1
int gm_short_like(const gm_q_t *dec, int n_dec, const uint32_t *khz, int stride, uint8_t *is_short);
// Two such readings of the same points: *same 1 if they are the same reading (no contact)
int gm_same_reading(const gm_q_t *a, const gm_q_t *b, int n_dec, const uint32_t *khz, int stride, uint8_t *same);

//------------------------------------------------------------------------------
// (c) What is this antenna
//------------------------------------------------------------------------------
enum { GM_CONN_UNKNOWN, GM_CONN_PIN_NUT, GM_CONN_HOLE_NUT, GM_CONN_HOLE_THREAD, GM_CONN_PIN_THREAD, GM_CONN_OTHER };
enum { GM_ADAPTER_NONE, GM_ADAPTER_ON, GM_ADAPTER_LEFT_OFF };
enum { GM_CMP_NONE, GM_CMP_SAME, GM_CMP_DIFFERENT };
typedef struct {
  uint8_t whole;             // the survey ran to its end
  uint8_t adapter;           // GM_ADAPTER_...
  uint8_t connector, shape, length;   // GM_CONN_..., GM_SHAPE_... (0 unknown), 1 to 4 (0 not asked)
  uint8_t region;            // 1 to 3
  uint8_t recal;             // "Calibrate again" has been shown since the calibration was made
  uint8_t short_like;        // gm_short_like()
  uint8_t cmp_off;           // GM_CMP_...: against the reading with the antenna off, if one was taken
  uint8_t cmp_empty;         // ... against the stored empty-port reading
} gm_answers_t;
enum { GM_ID_CAL_AGAIN, GM_ID_CHECK_PARTS, GM_ID_BELOW_100, GM_ID_SHORT, GM_ID_OPEN_ASK, GM_ID_NO_CONTACT, GM_ID_NO_DIP,
       GM_ID_ABSORBS, GM_ID_CABLE, GM_ID_VERDICT, GM_ID_WEAK,
       GM_ID_NO_CLEAR_DIP,               // none of the above, and nowhere dip_min_cdb down: most comes back everywhere
       GM_ID_DEEP_NO_DIP,                // none of the above, yet somewhere dip_min_cdb down or more: there is a match, but no dip
                                         // to name (too wide, at the end of the trace, or it stands out of nothing)
       GM_ID_OUTCOMES };
// What the measurement says, each on its own; the outcome is the first that holds, in the plan's order
#define GM_G_CAL       0x0001
#define GM_G_BELOW     0x0002
#define GM_G_REFLECTS  0x0004   // open-like, and no dip candidate
#define GM_G_SHORT     0x0008
#define GM_G_ABSORBS   0x0010
#define GM_G_RIPPLE    0x0020
#define GM_G_DIP       0x0040   // a dip that is no echo and not at an edge, moderate or better
#define GM_G_WEAK      0x0080   // ... weak at best
#define GM_G_ROUGH_TOP 0x0100   // over-unity from split_khz up: decides nothing
#define GM_G_DEEP      0x0200   // the deepest point is dip_min_cdb down or more
#define GM_G_NO_ADAPTER 0x0400  // a hole-and-nut plug and its adapter left off: the pins do not touch. Decides nothing here;
                                // whatever the outcome, the screen says so, and a verdict has no confidence word
typedef struct {
  uint8_t outcome;           // GM_ID_...
  uint8_t best;              // GM_ID_VERDICT, GM_ID_WEAK: the deepest dip that is no echo and not too wide; else GM_DIPS_MAX
  uint16_t gates;            // GM_G_...
  uint32_t khz;              // GM_ID_NO_CLEAR_DIP, GM_ID_DEEP_NO_DIP: the best spot; GM_ID_BELOW_100: the lowest dip; else 0
  int16_t down;              // ... and how far down there
} gm_id_t;
int gm_identify(const gm_fit_t *fit, const gm_dips_t *dips, const gm_levels_t *lv, const gm_answers_t *ans, gm_id_t *id);

enum { GM_CONF_NONE, GM_CONF_LIKELY, GM_CONF_VERY };
enum { GM_HEAD_ONE, GM_HEAD_RANGE, GM_HEAD_AND };
#define GM_LISTED_MAX 6
typedef struct {
  uint8_t n;                           // families listed (measurement score list_min or more), the best first. 0: no band the
                                       // guide knows is near the dip, and the screen names the frequency alone
  uint8_t family[GM_LISTED_MAX];
  uint8_t total[GM_LISTED_MAX], meas[GM_LISTED_MAX];
  uint8_t conf;                        // GM_CONF_...: NONE means "At 915 MHz usually: ..."
  uint8_t also;                        // "Could also be": the family with the most points after the first, or GM_FAMILY_NONE
  uint8_t head;                        // GM_HEAD_...
  uint32_t head_khz[2];
  uint8_t partner;                     // the dip that makes the pair of GM_HEAD_AND, else GM_DIPS_MAX
  uint8_t foreign;                     // the first family is another region's band, and the guide has a line for it
  uint8_t no_dip_5g;                   // "No dip seen from 5 to 6 GHz" applies
  uint8_t len_matters;                 // some answer to "How long is it?" would change the first family or the confidence word
  uint32_t all;                        // every family with a measurement score of list_min or more, one bit each: the region never changes it
} gm_verdict_t;
// The verdict on dip `sel` of the list (not an echo, not at an edge). top_khz: how far up the survey went.
int gm_classify(const gm_dips_t *dips, int sel, const gm_answers_t *ans, uint32_t top_khz, gm_verdict_t *v);

//------------------------------------------------------------------------------
// (d) Tune an antenna
//------------------------------------------------------------------------------
enum { GM_KIND_CUT = 1, GM_KIND_SLIDE, GM_KIND_LEGS };
enum { GM_TOUCH_NONE, GM_TOUCH_QUIET, GM_TOUCH_NOT_QUIET };
typedef struct {
  uint32_t lo_khz, hi_khz;     // the find window
  uint32_t down_khz;           // the look further down ends here (every second grid point); lo_khz if there is none
  uint32_t up_khz;             // the find sweep goes on to here, for the next dip up to be in sight; hi_khz if that is not needed
  uint8_t third, fifth;        // a dip at a third, at a fifth of the one followed could be seen
  uint8_t low_target;          // instead, the next dip up is tested for a 3/4-wave mode (as it is for any dip
                               // followed that lies below third_mult times tune_lo_khz, whatever the target)
  uint8_t clipped;             // the window is cut off at tune_lo_khz: a slide type starts all the way in
} gm_window_t;
int gm_tune_window(uint32_t target_khz, gm_window_t *w);
// What is reckoned to come off a plain wire (no coil), in mm; negative: it is too short
int gm_cut_plain(uint32_t dip_khz, uint32_t target_khz, float *mm);
// ... and off an antenna with a coil, of the length given
int gm_cut_loaded(uint32_t dip_khz, uint32_t target_khz, uint32_t len_mm, float *mm);

typedef struct {
  uint8_t done;                // the measurement ran to its end
  uint8_t kind;                // GM_KIND_...
  uint8_t coil;                // 1: it has a coil, and its length was entered
  uint8_t cable;               // measured through a cable
  uint8_t cal_ok;              // 0: the calibration is missing or no longer fits
  uint8_t first;               // the first reading of this run
  uint8_t touch;               // GM_TOUCH_...: what the touch test last read
  uint8_t have_dip;            // a dip was found in the find window, and the first close-up showed it
  uint8_t have_dip2;           // ... and so did the second
  uint16_t len_mm;             // coil: the length entered at the start of the run
  uint32_t target_khz;
  gm_dip_t dip, dip2;          // two readings of the dip followed, one after the other
  uint16_t swr_t100;           // SWR x 100 at the target
  uint32_t low_khz;            // the dip found in the look further down that lies nearest a third or a fifth (0: none);
                               // for a dip followed below fifth_mult times tune_lo_khz, nearest a third, a fifth or 3/5
  int16_t low_down;
  uint32_t next_khz;           // the next dip up from the one followed (0: none)
  uint8_t n_cuts;              // confirmed cuts of this run that still count, oldest first
  uint16_t cut_mm10[GM_CUTS_MAX];   // each in 0.1 mm (two legs: off each leg)
  uint32_t was_khz[GM_CUTS_MAX];    // where the dip was before each
} gm_tune_in_t;
enum { GM_T_ROUGH, GM_T_PUSH_IN, GM_T_NO_DIP, GM_T_NOT_STEADY, GM_T_THIRD, GM_T_TOO_LONG, GM_T_WRONG_WAY, GM_T_NO_MOVE,
       GM_T_FAR_OFF, GM_T_ON_FREQ, GM_T_ON_TARGET, GM_T_RIGHT_LEN, GM_T_TOO_SHORT, GM_T_LENGTHEN, GM_T_GOOD, GM_T_CLOSE,
       GM_T_NOT_QUIET, GM_T_SHORTEN, GM_T_CUT, GM_T_LEGS, GM_T_OUTCOMES };
// What holds of a reading, each on its own; the outcome is the first that holds, in the plan's order
#define GM_C_ROUGH     0x00001
#define GM_C_PUSH_IN   0x00002
#define GM_C_NO_DIP    0x00004
#define GM_C_UNSTEADY  0x00008
#define GM_C_THIRD     0x00010
#define GM_C_TOO_LONG  0x00020
#define GM_C_AWAY      0x00040   // after the last cut the dip moved away from the target
#define GM_C_STUCK     0x00080   // ... moved less than a cut can
#define GM_C_JUMPED    0x00100   // ... moved more than a cut can: shown as NOT STEADY, and the cuts so far no longer count
#define GM_C_FAR       0x00200
#define GM_C_ON_FREQ   0x00400   // within the reading tolerance of the target
#define GM_C_SWR_GOOD  0x00800   // SWR at the target swr_good or less
#define GM_C_SWR_HIGH  0x01000   // ... above swr_ok
#define GM_C_ABOVE     0x02000   // the dip is above the target by more than the reading tolerance
#define GM_C_SMALL     0x04000   // what is left to take off is less than the smallest step
#define GM_C_TOUCH     0x08000   // the touch test read NOT QUIET
#define GM_C_LEARNED   0x10000   // the antenna's own figure, learned from its cuts, is in use
typedef struct {
  uint8_t outcome;             // GM_T_...
  uint8_t drop;                // 1: the confirmed cuts so far no longer count (the flow forgets them)
  uint16_t cut_mm10;           // GM_T_CUT, GM_T_LEGS: the advice, in 0.1 mm; else 0
  uint16_t pct10;              // GM_T_SHORTEN, GM_T_LENGTHEN: in 0.1 % of its length; else 0
  uint32_t dip_khz;            // the dip as judged: the mean of the two readings (0: none)
  uint32_t main_khz;           // GM_T_THIRD: where its main dip is
  uint8_t mult;                // GM_T_THIRD: how many times too long it is: third_mult or fifth_mult; else 0
  uint32_t conds;              // GM_C_...
  float est_mm;                // what is reckoned to be left to take off (cut and two legs with the dip below the
                               // target; 0 otherwise, and 0 for every outcome up to FAR OFF TARGET)
} gm_tune_out_t;
// THE function that decides what a tuning reading leads to (plan D7)
int gm_tune_decide(const gm_tune_in_t *in, gm_tune_out_t *out);

// The touch and the grip test: two readings, hands off and holding
enum { GM_TT_QUIET, GM_TT_NOT_QUIET, GM_TT_CANNOT_TELL };
typedef struct { uint8_t have_dip; uint32_t dip_khz; uint16_t swr_t100; } gm_touch_t;
int gm_touch_test(const gm_touch_t *off, const gm_touch_t *held, uint8_t *result);

// One figure from this file's own arithmetic on a fixed list of inputs (logarithm, power, square
// root, division, the correction, a cut): a machine that reckons as IEEE 754 says gives
// GM_SELF_FIGURE. The harness holds a PC to it; a unit can show it (Unit check) to be held to it too.
#define GM_SELF_FIGURE 0x73E969BDu
uint32_t gm_self_figure(void);
