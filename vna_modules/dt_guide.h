/*
 * Antenna Guide: two guided modes for someone who has never used an analyzer,
 * "What is this antenna" and "Tune an antenna" (LITEVNA64/doc/antenna-guide-plan.md).
 *
 * Shared by dt_guide.c (the flow, included by dt_ui.c) and dt_guide_scr.c (the
 * drawing, included by dt_screens.c). Built only with DT_GUIDE.
 *
 * The guide is one view of DipStick, V_GUIDE, and one screen type,
 * DT_SCR_GUIDE. What it shows is a step: a row of the table in dt_guide.c with
 * its texts, its rows and where each of them and BACK lead. There are three
 * kinds of step, CHOICE, CARD and GRAPH, and three that are a card with
 * something to set: the calibration wizard's drawing for OPEN, SHORT and LOAD,
 * a number pad and an amount.
 *
 * A step that shows a measured figure can be entered only while gd_data_t.have
 * is set. Only a measurement job of the port sets it (LITEVNA64/guide_port.c).
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#pragma once
#include <stdint.h>

// In the firmware the guide's code and tables go into sections of their own, which link.ld places
// after the code that was there before it (plan, section 3, rule 10). Text given as a string
// constant cannot be told to do the same: it goes with the other strings of its file.
#ifdef __arm__
#define GD_FN  __attribute__((section(".guide_text")))
#define GD_RO  __attribute__((section(".guide_rodata")))
#else
#define GD_FN
#define GD_RO
#endif
#define GD_API GD_FN __attribute__((noinline))   // called from outside the guide: never folded into the caller's section
// A function that writes text into a buffer of its own gets a guard word at the end of its stack
// frame, checked as it returns (plan, section 3, rule 6): LITEVNA64/compile.sh builds the guide
// with -fstack-protector-explicit, and dipstick.c has the guard and what is done when it is found changed.
// Never folded into its caller: the compiler does not carry the guard along, and the buffer
// would then lie unguarded in the caller's frame. compile.sh counts the functions that have the
// guard in the image against the ones marked here ("static GD_FN GD_GUARD" at the start of a line).
#ifdef __arm__
#define GD_GUARD __attribute__((stack_protect, noinline))
#else
#define GD_GUARD
#endif

enum { GD_CHOICE, GD_CARD, GD_GRAPH, GD_CALSTEP, GD_PAD, GD_AMOUNT };

// The steps. Their names on the contact sheets (gd_step_t.name) begin with the plan's screen ids.
enum {
  GD_G0,
  GD_I0, GD_I0B, GD_I1, GD_I1A, GD_I1B, GD_I1C, GD_I1X, GD_I2, GD_I2A,
  GD_C_PART, GD_C_EMPTY,
  GD_I3, GD_I5, GD_I5Z, GD_I6, GD_I7, GD_I7W,
  GD_I8A, GD_I8B, GD_I8C, GD_I8D, GD_I8E, GD_I8F, GD_I8G, GD_I8H, GD_I8I, GD_I8J,
  GD_T0, GD_T1, GD_T1A, GD_T1B, GD_T1C, GD_T2, GD_T2A, GD_T3, GD_T3A, GD_T4, GD_T5,
  GD_T6_CUT, GD_T6_LEGS, GD_T6_SHORTEN, GD_T6_LENGTHEN, GD_T6_PUSH_IN,
  GD_T6_ROUGH, GD_T6_NO_DIP, GD_T6_NOT_STEADY, GD_T6_THIRD, GD_T6_TOO_LONG, GD_T6_WRONG_WAY, GD_T6_NO_MOVE,
  GD_T6_FAR_OFF, GD_T6_ON_TARGET, GD_T6_RIGHT_LEN, GD_T6_TOO_SHORT, GD_T6_GOOD, GD_T6_CLOSE, GD_T6_ON_FREQ,
  GD_T6M, GD_T7, GD_T8, GD_T8_QUIET, GD_T8_NOT_QUIET, GD_T8_CANNOT, GD_T8_REFUSED, GD_T9,
  GD_X_STOPPED, GD_X_HALT, GD_X_USB, GD_X_BATT, GD_X_NIY,
  GD_I8K,                  // (the last outcome of identify, added after the others had their numbers)
  GD_STEPS,
  // Not steps: where a row, a key or BACK can lead besides
  GD_TO_PREV = GD_STEPS,   // the step this one was reached from
  GD_TO_HOME,              // the guide's first screen
  GD_TO_MENU,              // out of the guide, to the main menu
  GD_TO_HELP,              // the guide's help page
  GD_TO_IDENTIFY,          // begin "What is this antenna"
  GD_TO_TUNE,              // begin "Tune an antenna"
  GD_TO_CONN_DONE,         // the connector is settled: the shape question, or when tuning the target
  GD_TO_KIND_DONE,         // the kind is settled: the connector, unless a verdict has just settled it
  GD_TO_TARGET_DONE,       // the target is settled: the coil question, or for a slide type the calibration
  GD_TO_ASKED,             // back from the set-up screen: the last question of this run before it
  GD_TO_GATE,              // the calibration if there is none yet, then on with what was begun
  GD_TO_RECAL,             // the calibration, whether there is one or not
  GD_TO_ATTACH,            // calibrated: screw it on (identify) or set it up (tune)
  GD_TO_RESULT,            // what the measurement found
  GD_TO_KEEP,              // a calibration whose empty port did not read as one is kept all the same
  GD_TO_NOWHERE,
};
_Static_assert(GD_TO_NOWHERE < 256, "a step fits a byte");

// Step flags
#define GD_F_DATA    0x01   // shows what was measured: not entered without a measurement
#define GD_F_RESULT  0x02   // a result: ends in the result-code line
#define GD_F_WARN    0x04   // its headline is in the warning colour
#define GD_F_GOOD    0x08   // ... or in the colour for good news
#define GD_F_CLOSEUP 0x10   // (graph) a close-up of one dip
#define GD_F_LIVE    0x20   // (graph) the live view
#define GD_F_TABLE   0x40   // (graph) the numbered dips, and the table of them under it
#define GD_F_TARGET  0x80   // (graph) the target line, and the curve from before the last change under the new one
// Row and key flags
#define GD_R_MEAS    0x01   // choosing it measures
#define GD_R_ARM     0x02   // records something: the first choice only arms it ("again to confirm")
#define GD_R_DEFAULT 0x04   // highlighted when the step opens
#define GD_R_CAL     0x08   // (with GD_R_MEAS) a calibration reading: refused on a low battery
#define GD_R_REDO    0x10   // leads back to an earlier step: BACK from there stays what it was
// Pictures
enum { GD_PIC_NONE, GD_PIC_CHAIN, GD_PIC_CHAIN_OFF, GD_PIC_EMPTY, GD_PIC_PIN_NUT, GD_PIC_HOLE_NUT, GD_PIC_HOLE_THREAD, GD_PIC_PIN_THREAD,
       GD_PIC_CUT, GD_PIC_SLIDE, GD_PIC_LEGS };
// What a row records (gd_row_t.set), with its value in gd_row_t.val
enum { GD_SET_NONE, GD_SET_ADAPTER, GD_SET_SHAPE, GD_SET_KIND, GD_SET_COIL, GD_SET_CABLE, GD_SET_TARGET, GD_SET_LENGTH, GD_SET_RESUME,
       GD_SET_RECHECK };   // (the connector is looked at once more: the shape is not asked again)
enum { GD_KIND_NONE, GD_KIND_CUT, GD_KIND_SLIDE, GD_KIND_LEGS };
enum { GD_ADAPTER_NONE, GD_ADAPTER_ON, GD_ADAPTER_LEFT_OFF };
enum { GD_SHAPE_MAGNET = 8 };

// Conditions. A row is shown, a paragraph drawn or a step passed over only while one holds: a
// small letter means "while it holds", the capital "while it does not". In a text, "?a" before a
// paragraph means "only with a", "?A" "only without", and two of them both.
//   a  an adapter is fitted                      b  measured through a cable
//   c  a guide calibration exists                d  the dip has a width at SWR 2
//   e  an adapter is needed and was left off     f  first reading of a tuning run
//   g  the grip test (identify), not the touch test (tune)
//   h  "no dip from 5 to 6 GHz" applies          i  "You will need" was shown in this run
//   j  ITU Region 1                              k  the last run stopped inside a step (breadcrumb)
//   l  the touch test read QUIET                 m  on a magnet base
//   n  the dip's band belongs to another region  o  a calibration was being made
//   p  a second family is close                  q  a confidence word is earned
//   r  a tuning run is stored                    s  a measurement was stopped
//   t  the touch test read NOT QUIET             u  ITU Region 3
//   v  tuning what a verdict has just named      w  the curve has no dip that can be named
//   x  the dip is an echo of another
//   y  the length could change the answer        z  Settings > Reference is 75 ohm
#define GD_COND(letter) (1u << (((letter) | 32) - 'a'))

typedef struct {
  const char *label;
  const char *note;        // CHOICE: under the list while this row is highlighted
  uint8_t next;            // the step it leads to, or a GD_TO_...
  uint8_t flags;           // GD_R_...
  uint8_t when;            // shown only while this holds: a letter, 0 always
  uint8_t set, val;        // what it records
  uint8_t pic;             // a picture drawn in the row
} gd_row_t;

typedef struct {
  const char *name;        // as on the contact sheets
  uint8_t kind, flags;
  uint8_t back;            // where BACK leads
  uint8_t skip_when, skip_to;   // passed over while this holds, for that step
  uint8_t pic;
  const char *label;       // small, above the headline
  const char *head;        // headline: title font
  const char *ask;         // heading of a question or an instruction: big font
  const char *body;        // paragraphs divided by '\n'; "$x" stands for a figure (gd_put in dt_guide_scr.c)
  const char *key;         // the main key of a step without rows
  uint8_t key_next, key_flags;
  uint8_t n_rows;
  const gd_row_t *rows;
} gd_step_t;

// What a measurement found. Filled by the port's job (LITEVNA64/guide_port.c).
#define GD_DIPS_MAX 4
enum { GD_PH_READY, GD_PH_HANDS_OFF, GD_PH_MEASURING, GD_PH_LOOKING };       // the graph's state line
enum { GD_HEAD_ONE, GD_HEAD_RANGE, GD_HEAD_AND };                            // "915 MHz", "868 - 915 MHz", "2.4 AND 5 GHz"
enum { GD_CONF_NONE, GD_CONF_LIKELY, GD_CONF_VERY };
#define GD_N_LENGTH 0x01     // knowing its length could change the verdict
#define GD_N_NO_5G  0x02     // "No dip seen from 5 to 6 GHz" can be said
typedef struct { uint32_t khz, lo_khz, hi_khz; uint16_t swr100; uint8_t echo_of; } gd_dip_t;   // lo to hi: SWR 2 or less (0: none); echo_of: 1-4, 0 none
typedef struct {
  uint8_t have;            // 0: nothing was measured, and no step that shows a figure is entered
  uint8_t result, result2; // the step the measurement led to, and the one a second reading there leads to
  uint8_t phase, count;    // GD_PH_...; HANDS OFF count
  const int16_t *trace, *prev;       // per point, how far the reflection is down, in 0.01 dB (a dip is a large number); prev: before the last change
  const uint32_t *trace_khz;
  uint16_t trace_n, trace_total;     // points measured so far, and in all
  uint32_t ax_lo_khz, ax_hi_khz;     // the graph's frequency axis
  gd_dip_t dip[GD_DIPS_MAX];         // numbered left to right
  uint8_t n_dips, dip_sel;
  uint8_t head_fmt, conf, family, also;   // family, also: index into the family names
  uint32_t head_khz[2];
  uint32_t dip_khz, was_khz, start_khz;       // tuning: the dip now, before the last change, at the start
  uint16_t swr100, swr_t100, start_swr100, best_swr100;   // at the dip, at the target, at the start, best so far (live view)
  uint16_t cut_mm10, pct10, total_mm10;       // the advice, in 0.1 mm or 0.1 %; all cuts so far
  uint8_t n_cuts, stop_code;
  uint8_t notes;                     // GD_N_...
} gd_data_t;

// Why the guide stopped by itself (rule 6), shown as G-01 and so on: LITEVNA64/doc/guide-headlines.md
// says each in a sentence. G-04 and G-05 end on GUIDE STOPPED, the others on the result screen STOPPED.
enum { GD_STOP_DEADLINE = 1, GD_STOP_FLASH, GD_STOP_SELF_CHECK, GD_STOP_CANARY, GD_STOP_ASSERT, GD_STOP_NO_READING, GD_STOP_NOT_BUILT,
       GD_STOP_CODES };

// What dt_guide_scr.c draws: the step, and what of the guide's state it needs
#define GD_ROWS_MAX 10
#define GD_PAD_LEN  6                 // "3000.0"
#define GD_PAD_OK   12                // the pad's keys: 0-11 as on the frequency keypad, then OK
typedef struct gd_view {
  const gd_step_t *st, *steps;        // the step shown, and the first of the table (the result code gives the step's number)
  const gd_data_t *d;                 // never NULL; d->have says whether it holds anything
  uint32_t cond;                      // the conditions that hold, GD_COND() of each
  const gd_row_t *row[GD_ROWS_MAX];   // the rows shown
  uint8_t n_rows, sel, armed;         // armed: row + 1 that waits for "again to confirm", 0 none
  uint8_t busy;                       // a measurement is running: the legend says how to stop it
  uint8_t adapter;                    // GD_ADAPTER_...: the connection picture shows it
  const char *banner;                 // a condition that needs something done, or NULL
  const char *fam_band, *fam_use, *also_band, *also_use;   // the verdict's names
  const char *region, *foreign;
  const char *build;                  // the result code begins with it
  uint8_t crumb;                      // the step the last run stopped in
  uint32_t target_khz;
  uint32_t stored_khz;                // the stored tuning run: its target and its cuts so far
  uint8_t stored_cuts;
  uint16_t amount;                    // GD_AMOUNT: the figure being set, in mm or 0.1 mm
  uint8_t amount_step, amount_mm10;   // its step, and whether both are in 0.1 mm
  char pad[GD_PAD_LEN + 1];           // GD_PAD: what is typed so far
  uint8_t pad_key;                    // ... and the key highlighted
  const char *pad_err;
} gd_view_t;

// The legend line of every guide screen (plan D8), and what it says while a measurement runs
#define GD_LEGEND      "Jog: click = move \x80 hold right = OK \x80 hold left = back"
#define GD_LEGEND_BUSY "Tap the screen to stop"
#define GD_LEGEND_LIVE "Any jog press or DONE ends the live view"
// After a change of step a tap is taken only once the new screen has been on the panel for this
// long, so that the second of two quick taps does not answer a screen nobody has read
#define GD_QUIET_MS 700

// Layout shared by the drawing and the touch handling
#define GD_X        18
#define GD_TEXT_W   (DT_W - 2 * GD_X)   // 284: the widest a headline may be
#define GD_LEGEND_Y (DT_KEYS_Y - 17)
#define GD_BANNER_Y (GD_LEGEND_Y - 17)
#define GD_CODE_Y   (GD_BANNER_Y - 16)
// What a touch at (x, y) falls on in the guide screen last drawn: a row (0 to n - 1), a dip of
// the graph (GD_HIT_DIP + n), a key of the pad (GD_HIT_PAD + key), or GD_HIT_NONE
#define GD_HIT_NONE (-1)
#define GD_HIT_DIP  32
#define GD_HIT_PAD  64
int gd_hit(int x, int y);
