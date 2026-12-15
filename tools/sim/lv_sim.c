/*
 * PC simulator for DipStick on the LiteVNA 64 (the port in LITEVNA64/).
 *
 * Compiles the port's real dipstick.c (and with it every file that one
 * includes, dt_analyzer.c and dt_ui.c among them) together with the real
 * dt_screens.c, dt_gfx.c and dt_fonts.c, against a stand-in for the board:
 * this file supplies every function of LITEVNA64/board.h. A script then uses
 * the unit the way a person does, by jog and by touch, checks each claim and
 * saves each screen.
 *
 *  - Time is simulated: lv_ms() and lv_sleep_ms() move a clock, a reading costs
 *    what it costs on the unit, and nothing really waits.
 *  - PORT 1 carries a part or an antenna, seen through an imperfect test set,
 *    so only a real calibration makes the readings right.
 *  - The jog and the touch panel are levels over time. The port's own debounce,
 *    hold timing and touch decoding turn them into actions.
 *  - The saved-data flash is memory at its real address with the chip's rules
 *    enforced, and the unit can be switched off and on.
 *  - The LCD is a 320 x 480 picture, saved to out_lv/ under the name the script
 *    gives it and fingerprinted (golden.h: --check FILE, --update FILE).
 *  - The script is a list of numbered sections, and no section depends on how
 *    long an earlier one took or on how many presses it made: each starts by
 *    switching the unit off and on, with the clock at 0 and the noise and the
 *    pauses between presses started from the section's own name (section()).
 *    What a section does get from the ones before it is what they saved in
 *    flash and what they left on PORT 1.
 *
 * Two options run the same script a little differently, to show that it does
 * not pass by luck. Neither compares or saves pictures.
 *    --disturb N   a few harmless presses more at the start of section N.
 *                  Everything the run prints from section N+1 on must be the
 *                  same as without them; check_lv.sh compares the two.
 *    --salt N      other noise and other pauses between presses, in every
 *                  section. Every claim must hold for any N.
 *
 * A third runs something else in place of the script:
 *    --fuzz N      N made-up sequences of jog levels, then N more with taps
 *                  among them, from fixed seeds (other ones with --salt),
 *                  each checked against the rules of holding the jog
 *                  (t_fuzz). check_lv.sh runs 20,000 of each in a build
 *                  without the sanitizers, and fewer in the one with them.
 *
 * Build and run with tools/sim/check_lv.sh: the compiler flags are written
 * there and nowhere else. Linux only (the flash area is mapped at 0x08050000).
 * A run takes a few seconds; one that is still going after 100 s is stopped and
 * counted as failed, so a fault that hangs the firmware cannot hang the check.
 *
 * GPL v3 or later, like DipStick.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include <complex.h>
#include <setjmp.h>
#include <signal.h>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "golden.h"
#include "../../LITEVNA64/board.h"
#include "dt_gfx.h"
#include "dt_screens.h"

#ifndef DT_BUILD
#define DT_BUILD "unknown"
#endif
#ifndef DT_BUILD_ID
#define DT_BUILD_ID "nogit"
#endif

//------------------------------------------------------------------------------
// What things cost on the unit, in microseconds. The reading is the plan's
// figure (worked out from AetherVNA's capture constants); the others are round
// numbers of the right size. None of them has been timed on a unit.
//------------------------------------------------------------------------------
#define US_CAPTURE   12300        // one capture of one point
#define US_PIXEL     2            // one pixel sent to the panel: a full redraw is 0.31 s
#define US_LCD_INIT  300000
#define US_ERASE     40000        // one 2 KB sector
#define US_PROGRAM   50           // one 16-bit word
#define US_CALL      5            // lv_ms() and the other short calls
#define US_LOOP      20           // AetherVNA's main loop around dipstick_poll()

enum { DEV_NOTHING, DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_RESISTOR, DEV_ANTENNA, DEV_READS_AS };
enum { HALT_NONE, HALT_POWER_CUT, HALT_BOOTLOADER, HALT_STUCK, HALT_WATCHDOG, HALT_GUIDE_STOPPED };
enum { EV_KEYS, EV_TOUCH, EV_LIFT };
enum { LATCH_OFF, LATCH_BLIT, LATCH_FRAME, LATCH_AVERAGING, LATCH_TIME, LATCH_CUE };   // keep the picture: before the next frame, after it, ...
#define SIM_SEED    0x2545F491u
#define SIM_REAL_SECONDS 100         // real ones: the longest a run may take
#define SIM_REAL_SECONDS_FUZZ 300    // and a run of made-up presses (--fuzz): half a minute on a fast PC, more on a shared one
#define SIM_STR_(x) #x
#define SIM_STR(x) SIM_STR_(x)
#define SIM_EVENTS  64
#define SIM_TEXTS   160
#define SIM_TEXT_LEN 72
#define SIM_VIEWS   24               // room for every screen dt_ui.c has
#define SIM_ACTED   40               // room for everything sim_acted_now() looks at
#define SIM_ACTED_FLASH 34           // where among them the number of calls to flash is

// Everything the simulator itself has to remember. It is the one thing (with the
// fingerprint table) that switching the unit off and on does not put back.
static struct {
  // power and time
  uint64_t us, deadline;
  int powered, in_poll, halt_why;
  jmp_buf halt;
  uint8_t *statics;                       // the firmware's variables as they were when the program started
  // start-up
  int init_result;
  uint64_t usb_busy_from, usb_busy_until;  // a computer setting up the USB link
  // PORT 1
  int dev;
  double dev_f, dev_q, dev_r, dev_x;
  int noise_off, avg, meas_fail;          // meas_fail: this many readings fail, once `readings` has passed fail_after
  int meas_flag;                          // every reading comes with this warning (the PF_ flags of aether/vna.h): it is still a reading
  uint32_t last_hz;                       // the frequency last asked for
  uint32_t seed, rng, rng_cal;            // the section's seed; the noise of ordinary readings, and of a calibration step's
  long captures, readings, fail_after, busy_readings;   // busy_readings: taken while the computer was setting up USB
  uint64_t avg_on_us, avg_took_us;        // when averaging was last forced, and for how long
  // jog and touch, as levels
  struct { uint64_t t; int kind, a, b; } ev[SIM_EVENTS];
  int n_ev, keys, touch, touch_x, touch_y;
  struct { int on, kind, a, b; uint64_t t, us; } wait;   // a press that begins when the unit next reads its inputs, from t on
  struct { uint64_t dt; int keys; } then[4];             // ... and what the jog does this long after it has begun (jog_then)
  int n_then;
  int seen, unseen, gestures, made;       // was a press read, from when to when; how many never were; pause number; presses made
  uint64_t seen_from, seen_to;
  uint64_t script_end;
  double touch_gain[2], touch_off[2];     // a panel that differs from AetherVNA's bench unit
  int click_in_redraw;
  int touch_jump, touch_reads;            // a panel that reads every other time this many pixels further down
  int touch_bounce, touch_gap_us;         // a finger that loses contact once in this many microseconds (0: never), for this long
  uint64_t touch_since;                   // when the finger now on the panel came down
  int sweep_reads, key_reads;             // readings since the sweep began; times the jog was read since the last of them
  int end_click;                          // a jog click to the right that begins as a sweep of this many readings is complete
  // the jog as the firmware reads it, and what it does then (sim_watch)
  int key_read;                           // what lv_keys() last answered
  uint64_t keys_down_us, keys_up_us;      // when the jog last went down, and when it was last let go
  uint64_t key_up_read_us, key_up_last_us;// when the firmware first read it released after reading it held, and when it last read it released
  long turn, acted_turn;                  // turns of the main loop so far; the one in which an action was last begun, the jog let go
  int acted_on;                           // how often such an action went on after one of its saves found the jog pushed meanwhile
  uint64_t key_run_us, key_held_us;       // the press last read (readings of "held" less than 19 ms of "released" apart): its first, and its last so far
  uint32_t acted[SIM_ACTED];              // everything that only an action changes, as it last was
  int acted_n, acted_held;                // how often it changed; how often with the jog last read as held
  int acted_early, acted_late;            // ... before the jog had read released for 19 ms; for a hold, let go after the 2 s
  int hold_acts, cue_acted, cue_early;    // holds seen to act, and the last of them by its cue; cues that came up too soon
  uint64_t acted_us, acted_first_us;      // when it last changed; when it first did since acted_first_us was set to 0
  char acted_held_s[160];
  // flash and the jog itself, whatever the firmware last read of it (sim_flash_begun)
  uint64_t flash_begin_us, flash_end_us;  // when the last save began (an erase, or a write that follows no erase), and when it was over
  int flash_jog;                          // erases and writes begun with the jog down for 5 ms or more
  char flash_jog_s[120];
  long sweeps;                            // sweeps begun
  // the LET GO cue
  int cue_n, cue_up, cue_view, cue_sel;   // times drawn; not drawn over since; the screen and the row it was drawn on
  int cue_save, cue_saves;                // the last one was drawn before a calibration is saved, not for a hold; how many were
  uint64_t cue_us, cue_gone_us;           // when it was last drawn, and when a frame last took it away
  long cue_readings;                      // readings taken up to then
  uint16_t cue_px[DT_KEYS_H][LV_W];       // the row of keys with the cue on it
  int (*fail_if)(uint32_t hz);            // readings that fail by their frequency, for as long as this is set
  // how long the firmware leaves the jog and the panel unread
  uint64_t read_us, poll_end_us;          // the last time it read them (0: not since switch-on); when the main loop last ended a turn
  int read_skip, read_drew;               // the stretch now running: has a reason of its own, and is not counted; drew on the screen
  uint64_t unread[2][SIM_VIEWS];          // the longest stretch that ended on each screen: [0] only measuring, [1] with drawing in it
  // screen
  uint16_t fb[LV_H][LV_W], latch[LV_H][LV_W];
  int rot_alt, backlight, capture, lcd_bad;
  long capture_px;
  int latch_arm, latch_have;
  uint64_t latch_t, latch_us, last_blit_us;
  char latch_text[SIM_TEXTS * (SIM_TEXT_LEN + 1)];
  // what the screen says: DipStick's own text of the frame on screen, and the port's plain text
  struct { int16_t x, y, w, h; char s[SIM_TEXT_LEN]; } txt[SIM_TEXTS];
  int n_txt, txt_bad;
  char txt_bad_s[SIM_TEXT_LEN];
  int jog_words;                          // saved screens that tell of a jog this unit does not have (jog_wording)
  char jog_words_s[SIM_TEXT_LEN];
  char lvt[24][SIM_TEXT_LEN];
  int n_lvt, lvt_rot;
  uint64_t lvt_us;
  // flash
  int flash_bad, flash_calls, flash_fail, flash_cut, flash_fail_nth;   // (the last: only the nth call from now is refused)
  long flash_sectors, flash_words;
  uint32_t flash_lo, flash_hi;            // lowest and highest address changed
  uint8_t flash_erased[(LV_FLASH_END - LV_FLASH_BASE) / LV_FLASH_SECTOR];    // sector by sector: erased by the firmware,
  uint8_t flash_written[(LV_FLASH_END - LV_FLASH_BASE) / LV_FLASH_SECTOR];   // and written to by it, at any time in the run
  char flash_bad_s[80];
  // the rest of the board
  int vbat_mv, bootloader;
  // the Antenna Guide's own measuring (guide_port.c), and the rules it is held to (sim_guide_rules)
  int rf_on;                              // a signal source is on: any reading switches one on, lv_rf_off() both off
  int usb_host, usb_conf;                 // a computer was seen on USB; it has set the link up
  uint64_t usb_host_at, usb_conf_at;      // ... or is seen, or sets it up, from this moment on (0: not)
  uint64_t usb_conf_until;                // ... and the link set up at usb_conf_at is lost again at this moment (0: it stays)
  uint64_t usb_gone_from, usb_gone_until; // between these two moments no computer is seen, whatever the above say
  uint64_t open_after, open_us;           // a held jog whose contact opens for open_us just as it is read: at reading
  int open_read;                          // number open_read of those made after the moment open_after (0: none)
  // AetherVNA's main loop (aether/main.c), the part of it that hands over to the bootloader: its own
  // note that the link was set up once, taken once a turn before it calls the port; when its 10 s
  // began (0: not running); and whether it has handed over since switch-on
  int main_conf, main_gone;
  uint64_t main_host_us;
  long main_handovers;                    // times it handed over, in the whole run
  int gd_usb_boot;                        // ... of them, with the jog itself down for 5 ms or more: the chip restarts into its ROM loader
  long polls_done;                        // times dipstick_poll() went back to the main loop
  int adc_ready;                          // lv_sweep_begin() was called in this turn of the main loop, and no temperature reading since
  int gd_adc, gd_range;                   // readings of the guide's without that; readings asked for outside what the board tunes to
  int flash_silent;                       // the next so many writes say they were made and leave flash as it was
  int redraw_press_ms;                    // click_in_redraw: the press lasts this long (0: a click that ends inside the redraw)
  int gd_fail_every; long gd_point_no; uint32_t gd_last_khz;   // every so many points of the guide's give no reading in any try
  int temp_mv;
  long gd_readings, gd_rf_offs;           // readings the guide asked for itself; times it switched the signal off
  uint32_t gd_khz[1300];                  // the frequencies of the readings of the job now running, tries and all
  int gd_n_khz;
  int spike_every, slow_us;               // every so many readings one is far off; every reading takes this much longer
  long jog_at_reading; int jog_at_ms;     // the jog goes down as the guide's reading number N returns, for this long
  uint64_t jog_at_us;                     // ... and when that was
  int grid_bad;                           // the guide's check of its grid fails
  uint64_t gd_rf_on_us, gd_rf_off_us;     // when the guide's signal last came on, and when it last went off
  int crumb_trap;                         // the unit stops, as the watchdog would stop it, when the breadcrumb is set in this handler
  int guide_stopped, halt_rf, halt_spins, halt_other;   // GUIDE STOPPED is up; the signal was on as it was drawn; board calls after it
  uint32_t gd_job;                        // the job as it last was: phase and point
  uint64_t gd_prev_us;                    // when the board call before this one began
  int gd_jog_work, gd_rf_leak, gd_avg_leak, gd_crumb_left, gd_usb_back;
  long gd_flash_calls; int gd_flash_out;  // erases and writes the guide made; those outside its own part of flash
  struct { uint8_t erase; uint32_t addr, len; } gd_flash_log[8];   // ... and the first eight of them since the script set gd_flash_n to 0
  int gd_flash_n;
  long jog_at_flash; int jog_at_flash_us; // the jog goes down this long after the guide's call number N to flash begins, for jog_at_ms
  char gd_bad_s[160];
  // the test run
  int fails, salt, disturb, fuzz;         // --salt, --disturb and --fuzz, 0 without
  uint32_t fz_rng;                        // t_fuzz: its own run of random numbers
  uint64_t fz_t0;                         // ... the sequence now running: when it began, and its changes of level
  struct { uint64_t t; int kind, a, b; } fz_ev[40];
  int fz_n;
} sim;

static void sim_latch(void);
static void sim_watch(void);              // after the port, below: it looks at the firmware's own variables

// Simulated time cannot catch a loop that never asks the board for anything: real time does
static const char *sim_time_said = "\nFAILED: still running after " SIM_STR(SIM_REAL_SECONDS) " s of real time\n";
static void sim_out_of_time(int sig)
{
  (void)sig;
  if (write(STDOUT_FILENO, sim_time_said, strlen(sim_time_said)) < 0) {}
  _exit(3);
}

static void sim_halt(int why)
{
  if (!sim.in_poll) { printf("  FAIL the unit stopped (%d) outside the main loop\n", why); exit(2); }
  if (why == HALT_STUCK) { printf("  FAIL one turn of the main loop took more than ten minutes: switched off\n"); sim.fails++; }
  sim.powered = 0;
  sim.halt_why = why;
  longjmp(sim.halt, 1);
}
static void sim_tick(uint64_t us)
{
  sim.us += us;
  if (sim.latch_arm == LATCH_TIME && sim.us >= sim.latch_t) sim_latch();
  if (sim.in_poll && sim.us > sim.deadline) sim_halt(HALT_STUCK);
}

//------------------------------------------------------------------------------
// Time, start-up, battery
//------------------------------------------------------------------------------
uint32_t lv_ms(void)
{
  // GUIDE STOPPED loops on this call and nothing else, for good: the script switches the unit off
  if (sim.guide_stopped) { sim_tick(US_CALL); if (++sim.halt_spins >= 1000) sim_halt(HALT_GUIDE_STOPPED); return (uint32_t)(sim.us / 1000); }
  sim_watch(); sim_tick(US_CALL); return (uint32_t)(sim.us / 1000);
}
void lv_sleep_ms(uint32_t ms) { sim_watch(); sim_tick((uint64_t)ms * 1000); }
int lv_usb_busy(void)
{
  int busy = sim.us >= sim.usb_busy_from && sim.us < sim.usb_busy_until;
  if (busy) sim.read_skip = 1;            // the firmware waits on purpose
  return busy;
}
int lv_vbat_mv(void) { sim_watch(); sim_tick(US_CALL); return sim.vbat_mv; }
void lv_bootloader(void) { sim.bootloader++; sim_watch(); sim_halt(HALT_BOOTLOADER); }

int lv_init(void)
{
  sim_tick(US_LCD_INIT);
  memset(sim.fb, 0, sizeof sim.fb);
  sim.rot_alt = 0;
  sim.backlight = 100;
  sim.n_txt = sim.n_lvt = 0;
  return sim.init_result;
}

//------------------------------------------------------------------------------
// PORT 1 and the test set behind it
//------------------------------------------------------------------------------
static double sim_noise(uint32_t *rng)    // close to normal, variance 1
{
  double s = 0;
  for (int i = 0; i < 4; i++) {
    *rng ^= *rng << 13; *rng ^= *rng >> 17; *rng ^= *rng << 5;
    s += *rng / 4294967296.0;
  }
  return (s - 2.0) * 1.7320508;
}

// The reflection of what is screwed onto PORT 1
static double complex sim_port(double f)
{
  double complex z;
  switch (sim.dev) {
    case DEV_OPEN:     return 1;
    case DEV_SHORT:    return -1;
    case DEV_LOAD:     return 0;
    case DEV_RESISTOR: return (sim.dev_r - 50) / (sim.dev_r + 50);
    case DEV_ANTENNA:  // one series resonance: dev_r ohms at dev_f, quality factor dev_q
      z = sim.dev_r * (1 + _Complex_I * sim.dev_q * (f / sim.dev_f - sim.dev_f / f));
      return (z - 50) / (z + 50);
    case DEV_READS_AS: // no real part: whatever this unit, with the calibration it holds, reads as dev_r + j dev_x ohms
      z = sim.dev_r + _Complex_I * sim.dev_x;
      return (z - 50) / (z + 50);
  }
  z = 1 / (_Complex_I * 2 * M_PI * f * 0.05e-12);    // nothing fitted: the bare connector, about 0.05 pF
  return (z - 50) / (z + 50);
}

// The unit's own errors: directivity, source match and tracking, each changing smoothly with
// frequency. The tracking term carries the 1.13 ns of line inside the unit, and a gain and a
// phase of its own, so that a raw reading is wrong at every frequency.
static void sim_test_set(double f, double complex *ed, double complex *es, double complex *er)
{
  double x = f / 3e9;
  *ed = (0.02 + 0.04 * x) * cexp(_Complex_I * (-0.4 + 3.0 * x));
  *es = (0.06 + 0.10 * x) * cexp(_Complex_I * (0.8 + 5.0 * x));
  *er = (0.62 - 0.18 * x) * cexp(_Complex_I * (0.9 + 0.3 * x - 2 * M_PI * f * 1.13e-9));
}
static double complex sim_uncorrected(double f, double complex g);   // after the port, below: it needs the calibration in use
static double complex sim_raw(double f)
{
  double complex ed, es, er, g = sim_port(f);
  if (sim.dev == DEV_READS_AS) return sim_uncorrected(f, g);
  sim_test_set(f, &ed, &es, &er);
  return ed + er * g / (1 - es * g);
}

void lv_sweep_begin(void) { sim_watch(); sim_tick(US_CALL); sim.sweep_reads = 0; sim.sweeps++; sim.adc_ready = 1; }
void lv_set_averaging(int n)
{
  sim_watch();
  if (n && !sim.avg) { sim.avg_on_us = sim.us; if (sim.latch_arm == LATCH_AVERAGING) sim_latch(); }
  if (!n && sim.avg) sim.avg_took_us = sim.us - sim.avg_on_us;
  if (n) sim.read_skip = 1;               // a calibration step reads neither jog nor panel, and says so on the screen
  sim.avg = n;
}
int lv_measure_s11(uint32_t hz, float *re, float *im)
{
  // captures a point when left to choose: as avg_for() in aether/vna.c
  int n = sim.avg ? sim.avg : hz < 187500000u ? 1 : hz < 3000000000u ? 2 : 4;
  sim_watch();
  sim.captures += n;
  if (lv_usb_busy()) sim.busy_readings++;
  sim_tick((uint64_t)n * US_CAPTURE);
  sim.sweep_reads++; sim.key_reads = 0;
  sim.last_hz = hz;
  sim.rf_on = 1;
  *re = *im = 0;
  if (sim.readings++ >= sim.fail_after && sim.meas_fail > 0) { sim.meas_fail--; return -1; }
  if (sim.fail_if && sim.fail_if(hz)) return -1;
  double complex raw = sim_raw(hz);
  double sd = sim.noise_off ? 0 : 2e-4 / sqrt(n);
  // A calibration step (the only readings with the averaging forced) takes its noise from a run
  // of its own. Its readings are what ends up in flash, and so in every later section: this way
  // they do not depend on how many background sweeps went by before the step was started.
  uint32_t *rng = sim.avg ? &sim.rng_cal : &sim.rng;
  *re = (float)(creal(raw) + sd * sim_noise(rng));
  *im = (float)(cimag(raw) + sd * sim_noise(rng));
  return sim.meas_flag;
}

//------------------------------------------------------------------------------
// Jog and touch: levels that change at scripted times
//------------------------------------------------------------------------------
static void sim_event(uint64_t t, int kind, int a, int b)
{
  if (sim.n_ev >= SIM_EVENTS) { printf("  FAIL too many scripted presses\n"); sim.fails++; return; }
  int i = sim.n_ev++;
  for (; i > 0 && sim.ev[i - 1].t > t; i--) sim.ev[i] = sim.ev[i - 1];
  sim.ev[i].t = t; sim.ev[i].kind = kind; sim.ev[i].a = a; sim.ev[i].b = b;
  if (t > sim.script_end) sim.script_end = t;
}
static int sim_view(void);                // the screen DipStick is on, or -1 (after the port, below)

// `reading`: the firmware is reading the jog or the panel at this moment
static void sim_levels(int reading)
{
  if (reading) {
    // How long since it last did, kept per screen. Not counted: the time up to the first reading
    // after switch-on, a calibration step, a wait for USB, and what the script ran itself.
    int v = sim_view(), drew = sim.read_drew;
    uint64_t unread = sim.us - sim.read_us;
    if (sim.read_us && !sim.read_skip && v >= 0 && v < SIM_VIEWS && unread > sim.unread[drew][v]) sim.unread[drew][v] = unread;
    sim.read_us = sim.us; sim.read_skip = sim.read_drew = 0;
  }
  if (reading && sim.wait.on && sim.us >= sim.wait.t) {   // the press that waited for this (press_when_read)
    sim.wait.on = 0;
    sim_event(sim.us, sim.wait.kind, sim.wait.a, sim.wait.b);
    sim_event(sim.us + sim.wait.us, sim.wait.kind == EV_KEYS ? EV_KEYS : EV_LIFT, 0, 0);
    for (int i = 0; i < sim.n_then; i++) sim_event(sim.us + sim.then[i].dt, EV_KEYS, sim.then[i].keys, 0);
    sim.n_then = 0;
  }
  while (sim.n_ev && sim.ev[0].t <= sim.us) {
    if (sim.ev[0].kind == EV_KEYS) {
      if (!sim.keys && sim.ev[0].a) sim.keys_down_us = sim.ev[0].t;
      if (sim.keys && !sim.ev[0].a) sim.keys_up_us = sim.ev[0].t;
      sim.keys = sim.ev[0].a;
    }
    if (sim.ev[0].kind == EV_TOUCH) {
      if (!sim.touch) sim.touch_since = sim.us;
      sim.touch = 1; sim.touch_x = sim.ev[0].a; sim.touch_y = sim.ev[0].b;
    }
    else if (sim.ev[0].kind == EV_LIFT) sim.touch = 0;
    sim.n_ev--;
    memmove(&sim.ev[0], &sim.ev[1], sim.n_ev * sizeof sim.ev[0]);
  }
}

static void sim_seen(void)
{
  if (!sim.seen) sim.seen_from = sim.us;
  sim.seen = 1; sim.seen_to = sim.us;
}
int lv_keys(void)
{
  sim_watch();
  sim_tick(US_CALL);
  // sweep() reads the jog after every reading, and dipstick_poll() once more when the sweep is
  // complete. A click that begins at that last moment, 0.4 s long (for the test of it in section 14)
  if (sim.end_click && sim.sweep_reads == sim.end_click && ++sim.key_reads == 2) {
    sim.end_click = 0;
    sim_event(sim.us, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(sim.us + 400000, EV_KEYS, 0, 0);
  }
  sim_levels(1);
  if (sim.open_read && sim.us >= sim.open_after && !--sim.open_read && sim.keys) {
    sim_event(sim.us + sim.open_us, EV_KEYS, sim.keys, 0);
    sim_event(sim.us, EV_KEYS, 0, 0);
    sim_levels(0);
  }
  if (sim.keys) sim_seen();
  if (sim.keys) {
    // A press, as the firmware reads it, is over when the jog has read released for 19 ms. A reading
    // of "held" sooner than that carries the same press on: contact lost for a moment, or a bounce.
    // (From the first reading of "released" to the last: key_is_up() in lv_input.c reads five times in
    // those 20 ms, and a "held" among them, the last one too, is the same press still.)
    if (!sim.key_read && (!sim.key_held_us || sim.key_up_last_us - sim.key_up_read_us >= 19000ull)) sim.key_run_us = sim.us;
    sim.key_held_us = sim.us;
  } else {
    if (sim.key_read) sim.key_up_read_us = sim.us;
    sim.key_up_last_us = sim.us;
  }
  sim.key_read = sim.keys;
  return sim.keys;
}

// The panel is glued to the glass: a touch at (x, y) of the picture is at the opposite corner of
// the panel when the picture is turned. From there to the controller's two readings is the
// inverse of the touch map the port starts with (dipstick.c, `config`).
int lv_touch_raw(int *a, int *b)
{
  sim_watch();
  sim_tick(US_CALL);
  sim_levels(1);
  if (!sim.touch) return 0;
  sim_seen();
  sim_tick(300);
  // Not in the first 0.1 s of a touch: the tap itself is to be taken
  if (sim.touch_bounce && sim.us - sim.touch_since > 100000 && (sim.us - sim.touch_since) % (uint64_t)sim.touch_bounce < (uint64_t)sim.touch_gap_us) return 0;
  int jump = sim.touch_reads++ & 1 ? sim.touch_jump : 0;
  int px = sim.rot_alt ? LV_W - 1 - sim.touch_x : sim.touch_x;
  int py = sim.rot_alt ? LV_H - 1 - (sim.touch_y + jump) : sim.touch_y + jump;
  double lx = py + 0.5, ly = LV_W - 1 - px + 0.5;        // the layout grid on its side
  double first = (ly + 35.39) / 0.094118, second = (lx - 519.89) / -0.131839;
  first = first * sim.touch_gain[0] + sim.touch_off[0];
  second = second * sim.touch_gain[1] + sim.touch_off[1];
  *a = first < 0 ? 0 : first > 4095 ? 4095 : (int)(first + 0.5);
  *b = second < 0 ? 0 : second > 4095 ? 4095 : (int)(second + 0.5);
  return 1;
}

//------------------------------------------------------------------------------
// Screen
//------------------------------------------------------------------------------
static const char *sim_screen_text(void);

static void sim_latch(void)               // keep the picture as it is at this moment
{
  memcpy(sim.latch, sim.fb, sizeof sim.fb);
  snprintf(sim.latch_text, sizeof sim.latch_text, "%s", sim_screen_text());
  sim.latch_us = sim.us;
  sim.latch_arm = LATCH_OFF;
  sim.latch_have = 1;
}
static void sim_lcd_cost(int w, int h)
{
  if (sim.capture) sim.capture_px += (long)w * h;
  sim.read_drew = 1;
  sim_tick((uint64_t)w * h * US_PIXEL);
}
static int sim_lcd_inside(int x, int y, int w, int h)
{
  if (w > 0 && h > 0 && x >= 0 && y >= 0 && x + w <= LV_W && y + h <= LV_H) return 1;
  sim.lcd_bad++;
  return 0;
}

void lv_lcd_rotation(int alt) { sim_watch(); sim.rot_alt = alt != 0; }
void lv_backlight(int percent) { sim_watch(); sim.backlight = percent; }
void lv_capture(int on) { sim.capture = on; }

void lv_blit_swapped(int x, int y, int w, int h, uint16_t *px)
{
  sim_watch();
  if (sim.latch_arm == LATCH_BLIT) sim_latch();
  if (y == 0 && sim.click_in_redraw) {    // a jog click that begins and ends while this redraw is going out
    sim.click_in_redraw = 0;
    sim_event(sim.us + 20000, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(sim.us + (sim.redraw_press_ms ? 20000 + (uint64_t)sim.redraw_press_ms * 1000 : 140000), EV_KEYS, 0, 0);
  }
  for (int i = 0; i < w * h; i++) px[i] = (uint16_t)((px[i] >> 8) | (px[i] << 8));   // in place, as the board does
  if (!sim_lcd_inside(x, y, w, h)) return;
  for (int r = 0; r < h; r++) memcpy(&sim.fb[y + r][x], &px[r * w], (size_t)w * 2);
  sim.last_blit_us = sim.us;
  sim_lcd_cost(w, h);
  if (sim.cue_up && y + h == LV_H) { sim.cue_up = 0; sim.cue_gone_us = sim.us; }    // a whole frame has gone out over it
  if (sim.latch_arm == LATCH_FRAME && y + h == LV_H) sim_latch();
}
void lv_fill(int x, int y, int w, int h, uint16_t c)
{
  sim_watch();
  if (!sim_lcd_inside(x, y, w, h)) return;
  if (w == LV_W && h == LV_H) { sim.n_txt = sim.n_lvt = 0; if (sim.cue_up) { sim.cue_up = 0; sim.cue_gone_us = sim.us; } }
  for (int r = 0; r < h; r++) for (int k = 0; k < w; k++) sim.fb[y + r][x + k] = c;
  sim_lcd_cost(w, h);
}

// The port's plain text: AetherVNA's 5 x 7 font, drawn as text() in aether/lcd.c draws it
#define SIM_CUE "LET GO"                  // what the jog's cue says (key_cue() in dipstick.c)
static void sim_cue_drawn(void);          // after the port, below
extern const uint8_t x5x7_bits[];
static int sim_glyph_w(char c) { if (c < 0x16 || c > 0x7E) c = '?'; return 8 - (x5x7_bits[(c - 0x16) * 7] & 7); }
int lv_text_width(const char *s, int scale) { int w = 0; for (; *s; s++) w += (sim_glyph_w(*s) + 1) * scale; return w; }
void lv_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale)
{
  int w = lv_text_width(s, scale), h = 8 * scale, cx = x;
  int cue = !strcmp(s, SIM_CUE);          // the jog's cue is not one of the port's plain screens: kept apart from their text
  int stopped = !strcmp(s, "Let go of the jog. Switch off and on.");   // the last line of GUIDE STOPPED
  sim_watch();
  if (!strcmp(s, "GUIDE STOPPED")) sim.halt_rf = sim.rf_on;
  if (!cue && sim.n_lvt < 24) snprintf(sim.lvt[sim.n_lvt++], SIM_TEXT_LEN, "%s", s);
  sim.lvt_rot = sim.rot_alt; sim.lvt_us = sim.us;
  if (!sim_lcd_inside(x, y, w, h)) return;          // (the real routine clips at 480, the panel's long side)
  for (int r = 0; r < h; r++) for (int k = 0; k < w; k++) sim.fb[y + r][x + k] = bg;
  for (; *s; s++) {
    char c = *s; if (c < 0x16 || c > 0x7E) c = '?';
    const uint8_t *g = &x5x7_bits[(c - 0x16) * 7];
    int gw = sim_glyph_w(c);
    for (int r = 0; r < 7; r++) {
      uint8_t bits = r ? g[r] : (gw == 8 ? g[0] : (uint8_t)(g[0] & ~7));
      for (int col = 0; col < gw; col++) if (bits & (0x80 >> col))
        for (int dy = 0; dy < scale; dy++) for (int dx = 0; dx < scale; dx++)
          sim.fb[y + r * scale + dy][cx + col * scale + dx] = fg;
    }
    cx += (gw + 1) * scale;
  }
  sim_lcd_cost(w, h);
  if (cue) sim_cue_drawn();
  if (stopped) sim.guide_stopped = 1;
}

// DipStick's own text goes through dt_text(). The linker hands every call to this first
// (--wrap in check_lv.sh), so the script can read the screen and tap what it says.
void __real_dt_text(int x, int y, const dt_font_t *f, dt_color_t c, int align, const char *s);
void __real_dt_gfx_begin(dt_color_t background);
void __wrap_dt_gfx_begin(dt_color_t background) { sim.n_txt = sim.txt_bad = 0; __real_dt_gfx_begin(background); }
#ifdef DT_GUIDE
static const dt_font_t *sim_txt_font[SIM_TEXTS];      // the font of each text kept, for the guide's text checks (lv_sim_guide.c)
#endif
void __wrap_dt_text(int x, int y, const dt_font_t *f, dt_color_t c, int align, const char *s)
{
  if (s && *s && sim.n_txt < SIM_TEXTS) {
    int w = dt_text_width(f, s), left = align == DT_CENTER ? x - w / 2 : align == DT_RIGHT ? x - w : x, bad = 0;
    if (left < 0 || left + w > DT_W || y < 0 || y + f->height > DT_H) bad = 1;     // leaves the screen
    for (const char *p = s; *p; p++) if ((uint8_t)*p < f->first || (uint8_t)*p > f->last) bad = 1;   // no such glyph
    if (bad && !sim.txt_bad++) snprintf(sim.txt_bad_s, sizeof sim.txt_bad_s, "%s", s);
    sim.txt[sim.n_txt].x = (int16_t)left; sim.txt[sim.n_txt].y = (int16_t)y;
    sim.txt[sim.n_txt].w = (int16_t)w; sim.txt[sim.n_txt].h = f->height;
#ifdef DT_GUIDE
    sim_txt_font[sim.n_txt] = f;
#endif
    snprintf(sim.txt[sim.n_txt++].s, SIM_TEXT_LEN, "%s", s);
  }
  __real_dt_text(x, y, f, c, align, s);
}
// All of it as one string, in drawing order: a wrapped paragraph reads straight through
static const char *sim_screen_text(void)
{
  static char b[SIM_TEXTS * (SIM_TEXT_LEN + 1)];
  char *p = b;
  for (int i = 0; i < sim.n_txt; i++) p += sprintf(p, "%s ", sim.txt[i].s);
  *p = 0;
  return b;
}

//------------------------------------------------------------------------------
// Flash: the saved-data area at its real address. Read-only to the firmware
// except through these two, which hold it to what the chip allows: erase by
// whole sectors, program 16-bit words at even addresses into erased cells only,
// and nothing outside the area. Each breach is refused and counted.
//------------------------------------------------------------------------------
#define SIM_FLASH      ((uint8_t *)(uintptr_t)LV_FLASH_BASE)
#define SIM_FLASH_SIZE (LV_FLASH_END - LV_FLASH_BASE)

static void sim_flash_writable(int on)
{
  if (mprotect(SIM_FLASH, SIM_FLASH_SIZE, on ? PROT_READ | PROT_WRITE : PROT_READ)) { perror("mprotect"); exit(2); }
}
static void sim_flash_map(void)
{
  void *p = mmap(SIM_FLASH, SIM_FLASH_SIZE, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
  if (p != (void *)SIM_FLASH) { printf("FAILED: can't map the flash area at 0x%08X\n", LV_FLASH_BASE); exit(2); }
  memset(SIM_FLASH, 0xFF, SIM_FLASH_SIZE);
  sim_flash_writable(0);
  sim.flash_lo = LV_FLASH_END; sim.flash_hi = LV_FLASH_BASE;
}
static int sim_flash_refuse(const char *why, uint32_t addr, uint32_t len)
{
  if (!sim.flash_bad++) snprintf(sim.flash_bad_s, sizeof sim.flash_bad_s, "%s at 0x%08X, %u bytes", why, addr, len);
  return 0;
}
static void sim_flash_touched(uint32_t addr, uint32_t len)
{
  if (!len) return;
  if (addr < sim.flash_lo) sim.flash_lo = addr;
  if (addr + len > sim.flash_hi) sim.flash_hi = addr + len;
}
static int sim_flash_inside(uint32_t addr, uint32_t len)
{
  return addr >= LV_FLASH_BASE && addr <= LV_FLASH_END && len <= LV_FLASH_END - addr;
}

// The jog itself at this moment, and since when it has been down: looked up in the script, which
// is not applied by that. (The firmware learns of it only by reading the jog.)
static int sim_jog_now(uint64_t *since)
{
  int level = sim.keys;
  uint64_t t = sim.keys_down_us;
  for (int i = 0; i < sim.n_ev && sim.ev[i].t <= sim.us; i++)
    if (sim.ev[i].kind == EV_KEYS) { if (!level && sim.ev[i].a) t = sim.ev[i].t; level = sim.ev[i].a; }
  *since = t;
  return level;
}
// An erase or a write begins. The rule (plan, section 3, rule 1) is about the jog itself, not
// about what the firmware last read of it: no save is begun with the jog held, however long ago
// the firmware last looked. 5 ms are allowed for a jog that goes down between the firmware's
// last look and this. An erase and the write that follows it are one save: asked once.
static void sim_flash_begun(uint32_t addr)
{
  uint64_t since = 0;
  if (sim.us - sim.flash_end_us <= 1000) return;
  sim.flash_begin_us = sim.us;
  if (sim_jog_now(&since) && sim.us - since >= 5000) {
    if (!sim.flash_jog++) snprintf(sim.flash_jog_s, sizeof sim.flash_jog_s, "at 0x%08X, %.3f s after switch-on, the jog down for %.3f s by then",
                                   addr, sim.us / 1e6, (sim.us - since) / 1e6);
  }
}
// An erase or a write made by the Antenna Guide (from a pass of its job or from one of its
// handlers: its breadcrumb is set then, see guide_port.c) lies in the guide's own part of flash
static void sim_flash_guide(uint32_t addr, uint32_t len, int erase)
{
#ifdef DT_GUIDE
  extern int sim_in_guide(void);
  if (!sim_in_guide()) return;
  sim.gd_flash_calls++;
  if (sim.gd_flash_n < 8) {
    sim.gd_flash_log[sim.gd_flash_n].erase = (uint8_t)erase;
    sim.gd_flash_log[sim.gd_flash_n].addr = addr;
    sim.gd_flash_log[sim.gd_flash_n++].len = len;
  }
  if (sim.jog_at_flash && sim.gd_flash_calls == sim.jog_at_flash) {
    sim.jog_at_us = sim.us + (uint64_t)sim.jog_at_flash_us;
    sim_event(sim.jog_at_us, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(sim.jog_at_us + (uint64_t)sim.jog_at_ms * 1000, EV_KEYS, 0, 0);
  }
  if (addr < LV_GUIDE_BASE || addr > LV_GUIDE_END || len > LV_GUIDE_END - addr) {
    if (!sim.gd_flash_out++) printf("  FAIL the guide erased or wrote outside its own part of flash: 0x%08X, %u bytes\n", addr, len);
    sim.fails++;
  }
#else
  (void)addr; (void)len; (void)erase;
#endif
}

int lv_flash_erase(uint32_t addr, uint32_t len)
{
  sim_watch();
  sim_flash_begun(addr);
  sim.flash_calls++;
  sim_flash_guide(addr, len, 1);
  if (!sim_flash_inside(addr, len)) return sim_flash_refuse("erase outside the area", addr, len);
  if (addr & (LV_FLASH_SECTOR - 1)) return sim_flash_refuse("erase not on a sector boundary", addr, len);
  if (len & (LV_FLASH_SECTOR - 1)) sim_flash_refuse("erase of part of a sector (the whole sector goes)", addr, len);
  if (sim.flash_fail > 0) { sim.flash_fail--; return 0; }
  if (sim.flash_fail_nth && --sim.flash_fail_nth == 0) return 0;
  uint32_t sectors = (len + LV_FLASH_SECTOR - 1) / LV_FLASH_SECTOR;
  int cut = sim.flash_cut && --sim.flash_cut == 0;
  if (cut) sectors = sectors / 2;                   // the power goes half-way through
  sim_flash_writable(1);
  memset(SIM_FLASH + (addr - LV_FLASH_BASE), 0xFF, (size_t)sectors * LV_FLASH_SECTOR);
  sim_flash_writable(0);
  sim_flash_touched(addr, sectors * LV_FLASH_SECTOR);
  for (uint32_t s = 0; s < sectors; s++) sim.flash_erased[(addr - LV_FLASH_BASE) / LV_FLASH_SECTOR + s] = 1;
  sim.flash_sectors += sectors;
  if (cut) sim_halt(HALT_POWER_CUT);
  sim_tick((uint64_t)sectors * US_ERASE);
  sim.flash_end_us = sim.us;
  return 1;
}
int lv_flash_write(uint32_t addr, const void *data, uint32_t len)
{
  const uint8_t *b = data;
  uint8_t *cell = SIM_FLASH + (addr - LV_FLASH_BASE);
  sim_watch();
  sim_flash_begun(addr);
  sim.flash_calls++;
  sim_flash_guide(addr, len, 0);
  if (!sim_flash_inside(addr, len + (len & 1))) return sim_flash_refuse("write outside the area", addr, len);
  if (addr & 1) return sim_flash_refuse("write at an odd address", addr, len);
  if (sim.flash_fail > 0) { sim.flash_fail--; return 0; }
  if (sim.flash_fail_nth && --sim.flash_fail_nth == 0) return 0;
  if (sim.flash_silent > 0) { sim.flash_silent--; sim_tick((uint64_t)(len / 2) * US_PROGRAM); return 1; }   // a chip that says yes and wrote nothing
  int cut = sim.flash_cut && --sim.flash_cut == 0, ok = 1;
  uint32_t n = cut ? (len / 2) & ~1u : len, i;
  sim_flash_writable(1);
  for (i = 0; i < n; i += 2) {
    if (cell[i] != 0xFF || cell[i + 1] != 0xFF) { ok = sim_flash_refuse("write to a cell that is not erased", addr + i, len); break; }
    cell[i] = b[i];
    cell[i + 1] = i + 1 < len ? b[i + 1] : 0xFF;
  }
  sim_flash_writable(0);
  sim_flash_touched(addr, i);
  for (uint32_t k = 0; k < i; k += 2) sim.flash_written[(addr + k - LV_FLASH_BASE) / LV_FLASH_SECTOR] = 1;
  sim.flash_words += i / 2;
  if (cut) sim_halt(HALT_POWER_CUT);
  sim_tick((uint64_t)(i / 2) * US_PROGRAM);
  sim.flash_end_us = sim.us;
  return ok;
}

//------------------------------------------------------------------------------
// The port itself
//------------------------------------------------------------------------------
#ifdef DT_GUIDE
//------------------------------------------------------------------------------
// The board as the Antenna Guide's own measuring uses it. A model made up on a
// PC: the raw signal of sim_raw() carried on to 6 GHz, with a small step of its
// own at each frequency where the hardware changes something (the divider's
// edges and the two changes of gain, as board.c lists them), more noise above
// 3 GHz, and a reference level that falls with frequency and jumps with the
// gain. It says nothing about what the unit does there.
//------------------------------------------------------------------------------
static const double sim_gd_edges[7] = {187.5e6, 375e6, 750e6, 1500e6, 2800e6, 3000e6, 5300e6};
static double complex sim_raw_khz(uint32_t khz)
{
  double f = khz * 1e3;
  double complex raw = sim_raw(f);
  for (int i = 0; i < 7; i++) if (f >= sim_gd_edges[i]) raw *= (1 + (i & 1 ? -0.035 : 0.045)) * cexp(_Complex_I * (0.11 + 0.03 * i));
  return raw;
}
static double sim_ref_khz(uint32_t khz)
{
  double f = khz * 1e3, level = 1400 / (1 + (f / 2.2e9) * (f / 2.2e9));
  return level * (f < 2800e6 ? 1.9 : f < 5300e6 ? 3 : 8) / 1.9;
}
static void sim_guide_bad(int *count, const char *what)
{
  if (!(*count)++) snprintf(sim.gd_bad_s, sizeof sim.gd_bad_s, "%s, %.4f s after switch-on", what, sim.us / 1e6);
}
int lv_measure_s11_khz(uint32_t khz, float *re, float *im, float *ref)
{
  int n = sim.avg ? sim.avg : khz < 187500u ? 1 : khz < 3000000u ? 2 : 4;
  uint64_t since = 0;
  sim_watch();
  // The rule (plan, section 3, rule 1) is about the jog itself: no reading of the guide's is begun,
  // and so the signal never switched on, with the jog down. 5 ms are allowed for a jog that goes
  // down between the firmware's last look at it and this.
  if (sim_jog_now(&since) && sim.us - since >= 5000) sim_guide_bad(&sim.gd_jog_work, "a reading of the guide's was begun with the jog itself down for 5 ms or more");
  // Every pass of the guide's that measures sets the ADC up first (plan, D8): the main loop has had its turn since the last one
  if (!sim.adc_ready) sim_guide_bad(&sim.gd_adc, "a reading of the guide's was made in a turn of the main loop that had not set the ADC up first (lv_sweep_begin)");
  // The board tunes from 50 kHz to 6.3 GHz (aether/vna.c) and gives no reading outside that
  if (khz < 50u || khz > 6300000u) { sim_guide_bad(&sim.gd_range, "the guide asked for a reading at a frequency the board cannot tune to"); *re = *im = *ref = 0; return -1; }
  if (!sim.rf_on) sim.gd_rf_on_us = sim.us;
  sim.rf_on = 1;
  if (sim.slow_us) sim.read_skip = 1;     // (a reading made slow by the script: not a stretch to hold the firmware to)
  sim.captures += n; sim.gd_readings++;
  if (sim.gd_n_khz < 1300) sim.gd_khz[sim.gd_n_khz++] = khz;
  if (lv_usb_busy()) sim.busy_readings++;
  sim_tick((uint64_t)n * US_CAPTURE + (uint64_t)sim.slow_us);
  *re = *im = *ref = 0;
  if (sim.jog_at_reading && sim.gd_readings == sim.jog_at_reading) {
    sim.jog_at_us = sim.us;
    sim_event(sim.us, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(sim.us + (uint64_t)sim.jog_at_ms * 1000, EV_KEYS, 0, 0);
  }
  if (khz != sim.gd_last_khz) { sim.gd_last_khz = khz; sim.gd_point_no++; }
  if (sim.readings++ >= sim.fail_after && sim.meas_fail > 0) { sim.meas_fail--; return -1; }
  if (sim.gd_fail_every && sim.gd_point_no % sim.gd_fail_every == 0) return -1;
  double complex raw = sim_raw_khz(khz);
  double sd = sim.noise_off ? 0 : (khz < 3000000u ? 2e-4 : 8e-4) / sqrt(n);
  if (sim.spike_every && sim.gd_readings % sim.spike_every == 0) raw *= 2.5;
  *re = (float)(creal(raw) + sd * sim_noise(&sim.rng));
  *im = (float)(cimag(raw) + sd * sim_noise(&sim.rng));
  *ref = (float)sim_ref_khz(khz);
  return sim.meas_flag;
}
void lv_rf_off(void) { sim_watch(); sim_tick(8 * US_CALL); if (sim.rf_on) sim.gd_rf_off_us = sim.us; sim.rf_on = 0; sim.gd_rf_offs++; }
// A computer seen, and the link set up, as they were at the moment t
static int sim_usb_at(uint64_t t)
{
  int host = sim.usb_host || (sim.usb_host_at && t >= sim.usb_host_at);
  int conf = sim.usb_conf || (sim.usb_conf_at && t >= sim.usb_conf_at && !(sim.usb_conf_until && t >= sim.usb_conf_until));
  if (t >= sim.usb_gone_from && t < sim.usb_gone_until) return 0;     // (a reset of the bus clears both, aether/usb.c)
  return (host ? LV_USB_HOST : 0) | (conf ? LV_USB_CONFIGURED : 0);
}
int lv_usb_state(void) { return sim_usb_at(sim.us) | (lv_usb_busy() ? LV_USB_SETTING_UP : 0); }
int lv_temp_mv(void) { sim_watch(); sim_tick(US_CALL); sim.adc_ready = 0; return sim.temp_mv; }
// What AetherVNA's main loop does about USB on every turn, before it calls the port (aether/main.c):
// it notes a link that is set up, once and for good; and a computer that is seen and has set
// nothing up for 10 s makes it hand over to the bootloader, which restarts the chip, whatever the
// jog reads. Here that is counted and the unit runs on, so that the scripts need not end there;
// with the jog down it is the one thing rule 8 is there to prevent, and a rule broken. (5 ms are
// allowed, as everywhere: a jog pushed in the very moment of the hand-over is beyond what the
// port can do anything about.) Its look at the link lies half-way between two calls of the port.
static void sim_main_usb(void)
{
  uint64_t t = sim.us >= US_LOOP / 2 ? sim.us - US_LOOP / 2 : 0, since = 0;
  int s = sim_usb_at(t);
  if (s & LV_USB_CONFIGURED) sim.main_conf = 1;
  else if (!sim.main_conf && (s & LV_USB_HOST)) {
    if (!sim.main_host_us) sim.main_host_us = t ? t : 1;
    else if (t - sim.main_host_us > 10000000ull && !sim.main_gone) {
      sim.main_gone = 1; sim.main_handovers++;
      if (sim_jog_now(&since) && sim.us - since >= 5000)
        sim_guide_bad(&sim.gd_usb_boot, "the main loop handed over to the bootloader with the jog down: the chip restarts into its ROM loader");
    }
  } else if (!sim.main_conf) sim.main_host_us = 0;
}
// The breadcrumb has just been set (GP_CRUMB_HOOK in guide_port.c): the script may stop the unit here
static void sim_crumb_hook(int where)
{
  if (sim.crumb_trap && sim.crumb_trap == where) { sim.crumb_trap = 0; sim_halt(HALT_WATCHDOG); }
}
#define GP_CRUMB_HOOK() sim_crumb_hook(gp_crumb_rec.where)
#define GP_GRID_IS(n) ((n) == GP_GRID_POINTS && !sim.grid_bad)
#endif

#undef I                                  // complex.h's; the maths above uses _Complex_I
#include "../../LITEVNA64/dipstick.c"

static int sim_view(void) { return U.active ? (int)U.view : -1; }
#ifdef DT_GUIDE
// The notes of the Antenna Guide's script (lv_sim_guide.c): kept through a switch-off, as `sim` is
static struct {
  FILE *list;                               // out_lv/guide_sheets.txt
  long figures;                             // made-up presses: times the guide was found on a screen with a measured figure
  uint8_t fz_seen[GD_STEPS];                // ... and the guide's screens they came to
  int holds, scenes, heads;
  int worst[3];
  char worst_at[3][48];
  struct { char id[40], text[40]; int in_doc; } head[96];
} gk;
#endif
static const char *const view_name[] = {"MENU", "CHECK", "MULTI", "GROUPS", "BANDS", "CAL_SETUP", "CAL_STEP", "CAL_DONE", "SETTINGS",
                                        "ABOUT", "SAVED", "TUNE", "KEYPAD", "CHART", "CABLE", "HELP", "CABLE_TBL", "COAXT", "ADV",
#ifdef DT_GUIDE
                                        "GUIDE",
#endif
                                        };

// Everything that only an action changes: the screen DipStick is on and what is chosen on it, a
// step of a calibration, the band, its mode and target, the range swept, a setting, a call to
// flash, averaging forced for a calibration step, the picture turned, the backlight, a restart.
// Not what a sweep brings in by itself: results, readings, the marker that follows the dip.
static void sim_acted_now(uint32_t a[SIM_ACTED])
{
  int n = 0;
  memset(a, 0, SIM_ACTED * sizeof a[0]);
  a[n++] = U.active; a[n++] = U.view; a[n++] = U.sel; a[n++] = U.group; a[n++] = U.cal_range; a[n++] = U.cal_step;
  a[n++] = U.cal_done; a[n++] = U.cal_warn; a[n++] = U.multi_group; a[n++] = U.cmp_seq; a[n++] = U.del_armed;
  a[n++] = U.chart; a[n++] = U.chart_adv; a[n++] = U.help_from; a[n++] = U.about_taps; a[n++] = U.cab_pick; a[n++] = U.cab_pick_sel;
  a[n++] = U.cx_step; a[n++] = U.cx_lstep; a[n++] = (uint32_t)U.cx_len10; a[n++] = U.vf_edit; a[n++] = U.vf_key;
  a[n++] = U.tune_f; a[n++] = U.tune_step; a[n++] = (uint32_t)strlen(U.kp);
  a[n++] = (uint32_t)dt_band; a[n++] = (uint32_t)dt_mode; a[n++] = dt_target_freq; a[n++] = (uint32_t)dt_itu;
  a[n++] = frequency0; a[n++] = frequency1; a[n++] = sweep_points; a[n++] = cal_status;
  a[n++] = (uint32_t)golden_hash(&config, sizeof config);
  if (n != SIM_ACTED_FLASH) { printf("FAILED: SIM_ACTED_FLASH is not where the calls to flash are\n"); exit(2); }
  a[n++] = (uint32_t)sim.flash_calls; a[n++] = (uint32_t)sim.avg; a[n++] = (uint32_t)sim.rot_alt; a[n++] = (uint32_t)sim.backlight;
  a[n++] = (uint32_t)sim.bootloader;
#ifdef DT_GUIDE
  // The Antenna Guide: its step, what is chosen on it, and what a row or a key of it sets
  a[n++] = (uint32_t)golden_hash(&G, __builtin_offsetof(__typeof__(G), d));
  if (sim.fuzz && ((gd_steps[G.step].flags & GD_F_DATA) || G.d.have || G.cal)) gk.figures++;
  if (sim.fuzz && U.active && U.view == V_GUIDE) gk.fz_seen[G.step] = 1;
#endif
  if (n > SIM_ACTED) { printf("FAILED: SIM_ACTED is too small\n"); exit(2); }
}
// Called as the firmware asks the board for anything, before that is done: has it acted since it
// last asked? Time moves only inside the board's calls, so what is found here happened at this
// very moment on the clock. The rule (plan, section 3, rule 1): never while the jog, as the
// firmware itself last read it, is held, and never before it has since read released for 20 ms on
// end (19 on the clock: the port counts whole milliseconds). That goes for whatever the action
// came from: a hold, a click, a tap, a save that was waiting. For a hold there is more. The press
// the firmware last read was a hold if LET GO came up in it, and what such a press does it may do
// only if the first of those readings of "released" came within 2 s of the cue, less the 20 ms.
// (That is counted here and claimed only where no tap is made: a tap that waited for the jog to be
// let go is taken however long the jog was held.)
// What this cannot see is a stretch in which the firmware does not read the jog at all (a
// calibration step, a scan, Cable Check): there the level last read is an old one. Flash has a
// rule of its own for that (sim_flash_begun).
// One thing is done with the jog read as held. The last step of a calibration measures for
// seconds without reading the jog; if it is found held then, and stays held for the 2 s of LET
// GO, the wizard goes on to its last screen, which says Not saved. It must: nothing may wait
// without end. It writes nothing to flash in that, and this checks so.
// And one thing is finished with it. An action that saves a setting asks the jog once more before
// the save (config_save), 20 ms long. A jog pushed in those 20 ms stops the save, and the action
// that was begun with the jog let go is then carried to its end: what it changes after that, in
// the same turn of the main loop, is not a new action. (One turn takes one press or tap.) Flash is
// not part of that allowance: sim_flash_begun judges every erase and write by the jog itself.
#ifdef DT_GUIDE
// What the guide's measuring is held to, looked at with every call to the board (plan, section 3
// and section 6, item 1). The signal: off whenever the guide owns the radio and no phase that
// measures is running. Averaging: the guide's one capture a point only in such a phase, and
// never on another screen. The job: no step forward (a phase begun, a point taken) once the
// jog itself has been down for 5 ms, whatever the firmware last read of it; ending, which only
// switches things off, is allowed, and so is the step to DONE, which does the same; what DONE
// works out and saves is held to the rule by the flash calls. "Down for 5 ms" is asked of the
// moment the board call before this one began: a reading begun with the jog up is finished, and
// its point kept.
int sim_in_guide(void) { return gp_crumb_rec.magic == GP_CRUMB_MAGIC; }
// --grid: the survey's grid as the arithmetic of guide_port.c gives it, in the layout of the table in LITEVNA64/guide_grid.h
static int sim_print_grid(void)
{
  gp_grid_t g = {GP_F_LO, 0};
  uint32_t f;
  for (int n = 0; n < 2 * GP_POINTS_MAX && (f = gp_grid_next(&g)) != 0; n++) printf("%s%7u,", n % 8 ? " " : n ? "\n  " : "  ", f);
  printf("\n");
  return 0;
}
static void sim_guide_rules(void)
{
  int measuring = gp_running() && gp.phase < GP_PHASES && gp_phases[gp.phase].measures;
  uint64_t since = 0;
  if (gp.owns && sim.rf_on && !measuring) sim_guide_bad(&sim.gd_rf_leak, "the signal is on while the guide owns the radio and no phase that measures is running");
  if (sim.avg == GP_SURVEY_AVG && (!measuring || !U.active || U.view != V_GUIDE))
    sim_guide_bad(&sim.gd_avg_leak, "averaging is still set as the guide sets it, outside a phase of its that measures");
  uint32_t job = (uint32_t)gp.phase << 24 | (uint32_t)gp.primed << 16 | gp.point;
  if (job != sim.gd_job) {
    int ends = gp.phase == GP_IDLE || gp.phase == GP_STOPPED || gp.phase == GP_DONE;   // (to DONE: the signal goes off)
    if (!ends && sim_jog_now(&since) && sim.gd_prev_us > since && sim.gd_prev_us - since >= 5000)
      sim_guide_bad(&sim.gd_jog_work, "the guide's job went on with the jog itself down for 5 ms or more");
    sim.gd_job = job;
  }
  sim.gd_prev_us = sim.us;
}
#endif
static void sim_watch(void)
{
  uint32_t now[SIM_ACTED];
  if (!sim.powered) return;
#ifdef DT_GUIDE
  if (sim.guide_stopped) sim.halt_other++;          // GUIDE STOPPED asks the board for the time and for nothing else
  sim_guide_rules();
#endif
  sim_acted_now(now);
#ifdef DT_GUIDE
  // The guide's job switching itself off is not an action: a phase that runs out of time ends,
  // and one that has taken its last point is over, and averaging goes back to automatic with the
  // signal, whether the jog is held or not
  if (sim.acted[SIM_ACTED_FLASH + 1] == GP_SURVEY_AVG && now[SIM_ACTED_FLASH + 1] == 0 && (gp.phase == GP_STOPPED || gp.phase == GP_DONE))
    sim.acted[SIM_ACTED_FLASH + 1] = 0;
#endif
  if (!memcmp(now, sim.acted, sizeof now)) return;
  // (Nor is starting up an action. A new unit reads the jog as it starts, before it saves its
  // settings for the first time, and starts whether the jog is held or not.)
  if (state != 1) { memcpy(sim.acted, now, sizeof now); return; }
  int unsaved = sim.cue_save && sim.key_read && sim.acted[1] == V_CAL_STEP && now[1] == V_CAL_DONE && now[SIM_ACTED_FLASH] == sim.acted[SIM_ACTED_FLASH];
  int hold = sim.cue_us && sim.key_run_us && sim.cue_us >= sim.key_run_us && !sim.cue_save;
  const char *why = unsaved ? NULL : sim.key_read ? "with the jog last read as held" :
                    sim.key_held_us && sim.us - sim.key_up_read_us < 19000ull ? "with the jog not yet read released for 19 ms" : NULL;
  if (why && sim.in_poll && sim.acted_turn == sim.turn && now[SIM_ACTED_FLASH] == sim.acted[SIM_ACTED_FLASH]) { why = NULL; sim.acted_on++; }
  else if (!why && !unsaved && sim.in_poll) sim.acted_turn = sim.turn;
  if (why && sim.key_read) sim.acted_held++;
  else if (why) sim.acted_early++;
  if (hold && !sim.key_read && sim.key_up_read_us > sim.cue_us + 1985000ull) sim.acted_late++;
  if (hold && sim.cue_acted != sim.cue_n) { sim.cue_acted = sim.cue_n; sim.hold_acts++; }
  if (why && !sim.acted_held_s[0]) {
    int i = 0;
    while (i < SIM_ACTED - 1 && now[i] == sim.acted[i]) i++;
    snprintf(sim.acted_held_s, sizeof sim.acted_held_s, "%s, at %.4f s on %s: item %d went from %u to %u", why, sim.us / 1e6,
             U.view < sizeof view_name / sizeof view_name[0] ? view_name[U.view] : "?", i, (unsigned)sim.acted[i], (unsigned)now[i]);
  }
  memcpy(sim.acted, now, sizeof now);
  sim.acted_n++;
  sim.acted_us = sim.us;
  if (!sim.acted_first_us) sim.acted_first_us = sim.us;
}
// The port has just drawn its LET GO cue
static void sim_cue_drawn(void)
{
  sim.cue_n++; sim.cue_up = 1; sim.cue_us = sim.us;
  // The cue before a calibration is saved (key_await_up) is not for a hold: it comes up as soon as
  // the jog is found held when the last step has been measured
  sim.cue_save = U.active && U.view == V_CAL_STEP && U.cal_step == 2 && U.cal_done == 7;
  sim.cue_saves += sim.cue_save;
  // Any other: 20 ms of debounce and 0.6 s of holding, from the first reading that said "held": never sooner
  if (!sim.key_read || (!sim.cue_save && sim.us - sim.key_run_us < 618000ull)) sim.cue_early++;
  sim.cue_view = sim_view(); sim.cue_sel = U.sel;
  sim.cue_readings = sim.readings;
  memcpy(sim.cue_px, sim.fb[DT_KEYS_Y], sizeof sim.cue_px);
  if (sim.latch_arm == LATCH_CUE) sim_latch();
}

// The raw reading that DipStick, with the calibration it has in use, corrects to the reflection g:
// apply_error_term() the other way round
static double complex sim_uncorrected(double f, double complex g)
{
  float c[3][2];
  cal_interpolate((freq_t)f, c);
  double complex ed = c[ETERM_ED][0] + _Complex_I * c[ETERM_ED][1];
  double complex es = c[ETERM_ES][0] + _Complex_I * c[ETERM_ES][1];
  double complex er = c[ETERM_ER][0] + _Complex_I * c[ETERM_ER][1];
  return ed + g * er / (1 - g * es);
}

//------------------------------------------------------------------------------
// Off and on. A reset puts every variable of the firmware back to its start
// value, and nothing else does that reliably: so the program's whole data area
// is copied when it starts and copied back at each switch-on, around the
// simulator's own state. (Byte by byte and uninstrumented: the copy runs
// across the sanitizer's guard bytes between variables. Called through a
// pointer the compiler cannot see through, so it assumes every variable may
// have changed.)
//------------------------------------------------------------------------------
extern char __data_start[], _end[];

__attribute__((no_sanitize_address, no_sanitize_undefined, noinline))
static void sim_statics(int put_back)
{
  size_t n = (size_t)(_end - __data_start);
  volatile uint8_t *mem = (volatile uint8_t *)__data_start;
  const struct { const char *at; size_t n; } keep[] = {
    {(const char *)&sim, sizeof sim}, {(const char *)golden_got, sizeof golden_got}, {(const char *)&golden_n, sizeof golden_n},
#ifdef DT_GUIDE
    {(const char *)&gk, sizeof gk},
    {(const char *)&gp_crumb_rec, sizeof gp_crumb_rec},   // .noinit on the unit: a restart does not clear it
#endif
  };
  if (!put_back) {
    volatile uint8_t *copy = malloc(n);
    if (!copy) exit(2);
    for (size_t i = 0; i < n; i++) copy[i] = mem[i];
    sim.statics = (uint8_t *)copy;
    return;
  }
  const volatile uint8_t *copy = sim.statics;
  for (size_t i = 0; i < n; i++) {
    const char *p = __data_start + i;
    int kept = 0;
    for (unsigned k = 0; k < sizeof keep / sizeof keep[0]; k++)
      if (p >= keep[k].at && p < keep[k].at + keep[k].n) { kept = 1; i += (size_t)(keep[k].at + keep[k].n - p) - 1; break; }
    if (!kept) mem[i] = copy[i];
  }
}
static void (*volatile sim_statics_call)(int) = sim_statics;

//------------------------------------------------------------------------------
// The test driver: a person at the unit
//------------------------------------------------------------------------------
#define MS 1000ull
#define T_GAP    300                      // ms between seeing the screen and the next press
#define T_CLICK  120
#define T_HOLD   1200
#define T_TAP    150
#define T_FIRM   400                      // a press that outlasts a redraw

static const char *sim_screen_text(void);
static void expect(const char *what, int ok)
{
  printf("  %s %s\n", ok ? "ok  " : "FAIL", what);
  if (ok) return;
  sim.fails++;
  printf("       on the screen: %s\n", sim_screen_text());
}
static void expect_view(int v, int sel)
{
  char b[96];
  if (sel < 0) snprintf(b, sizeof b, "view %s (got %s)", view_name[v], view_name[U.view]);
  else snprintf(b, sizeof b, "view %s sel %d (got %s sel %d)", view_name[v], sel, view_name[U.view], U.sel);
  expect(b, U.active && U.view == v && (sel < 0 || U.sel == sel));
}
static void note(const char *fmt, double v) { printf("       "); printf(fmt, v); printf("\n"); }
static int about(uint64_t us, double seconds) { return fabs(us / 1e6 - seconds) <= 0.015 * seconds; }

// One turn of AetherVNA's main loop. 0: the unit is off (or just went off)
static int poll(void)
{
  if (!sim.powered) return 0;
  if (sim.us != sim.poll_end_us) sim.read_skip = 1; // the script ran something itself meanwhile (a console command)
  sim.deadline = sim.us + 600 * 1000 * MS;          // nothing in DipStick takes ten minutes
  if (setjmp(sim.halt)) { sim.in_poll = 0; return 0; }
  sim.in_poll = 1;
  sim.turn++;
#ifdef DT_GUIDE
  sim_main_usb();
#endif
  dipstick_poll();
  sim.in_poll = 0;
  sim.polls_done++;
#ifdef DT_GUIDE
  if (gp_crumb_rec.magic == GP_CRUMB_MAGIC) sim_guide_bad(&sim.gd_crumb_left, "the breadcrumb was left set when the main loop got its turn");
  // Rule 8: not back to the main loop with the jog down while a computer is seen and the main
  // loop (its own note, not the port's) has not seen the link set up. The jog itself, down for
  // 5 ms or more: the port's last look at it is that close to its return.
  uint64_t since = 0;
  if (GUIDE_MEASURES && sim_jog_now(&since) && sim.us - since >= 5000 && (sim_usb_at(sim.us) & LV_USB_HOST) && !sim.main_conf)
    sim_guide_bad(&sim.gd_usb_back, "back in the main loop with the jog down, and a computer seen on USB that has set nothing up");
  // ... and the port's note that the link was set up is never ahead of the main loop's
  if (GUIDE_MEASURES && gp_usb_was_set_up && !sim.main_conf)
    sim_guide_bad(&sim.gd_usb_back, "the port holds the USB link for set up, and the main loop has not seen it so");
  sim.adc_ready = 0;                                  // the main loop's turn: its temperature reading may come now
#endif
  sim.us += US_LOOP;
  sim.poll_end_us = sim.us;
  return 1;
}
// Left alone for n turns of the main loop: n sweeps, when nothing is pressed
static void idle(int n) { while (n-- > 0 && poll()) {} }
// The unit runs until every scripted press and tap is over and it has answered
static void run(void)
{
  long turns = 0;
  do {
    if (!poll()) return;
    sim_levels(0);
    if (++turns > 5000000) {
      printf("  FAIL the script is stuck%s\n", sim.wait.on ? ": the unit never read its jog and panel" : "");
      sim.fails++;
      return;
    }
  } while (sim.n_ev || sim.wait.on || sim.keys || sim.touch || sim.us < sim.script_end);
}
// The unit runs until the clock reads `us`, whatever is held or scripted then
static void run_until(uint64_t us)
{
  while (sim.us < us && poll()) sim_levels(0);
}
static void jog_at(int after_ms, int mask, int ms)
{
  sim_event(sim.us + after_ms * MS, EV_KEYS, mask, 0);
  sim_event(sim.us + (after_ms + ms) * MS, EV_KEYS, 0, 0);
}
static void touch_at(int after_ms, int x, int y, int ms)
{
  sim_event(sim.us + after_ms * MS, EV_TOUCH, x, y);
  sim_event(sim.us + (after_ms + ms) * MS, EV_LIFT, 0, 0);
}
// The firmware reads the jog and the panel between readings, not while a frame goes out or a
// calibration step measures. A press that comes and goes in such a stretch is never read, or is
// read once as it ends and dropped by the debounce (20 ms for the jog, 3 ms for the panel).
// jog_at() and touch_at() above press at a set time whatever the unit is doing, and the tests of
// lost presses are made with them. The presses that only get the script from one screen to the
// next are made as a person makes them, when the unit is seen to be listening: they begin at the
// moment the firmware next reads its inputs after the pause. Such a press cannot be lost through
// timing, so one that is not read is a failure.
static int was_read(int debounce_ms) { return sim.seen && sim.seen_to - sim.seen_from >= debounce_ms * MS; }
// People are not in step with the unit: the pause before a press is 0.3 to 0.9 s, never twice the same
static int gap(void) { return T_GAP + sim.gestures++ % 600 * 131 % 600; }
static void press_when_read(int kind, int a, int b, int ms, int debounce_ms, const char *what)
{
  sim.seen = 0; sim.made++;
  sim.wait.kind = kind; sim.wait.a = a; sim.wait.b = b;
  sim.wait.t = sim.us + gap() * MS; sim.wait.us = ms * MS;
  sim.wait.on = 1;
  run();
  int began = !sim.wait.on;
  sim.wait.on = 0;
  if (!sim.powered || (began && was_read(debounce_ms))) return;
  sim.unseen++;
  if (!began) return;                                 // the unit never read its inputs: run() has said so
  sim.fails++;
  printf("  FAIL a %s made while the unit was reading its inputs was not read\n", what);
}
static void press(int mask, int ms) { press_when_read(EV_KEYS, mask, 0, ms, 20, "jog press"); }
// The jog reads `keys` from `us` after the next tap begins (up to four changes, set before the tap)
static void jog_then(uint64_t us, int keys)
{
  if (sim.n_then < 4) { sim.then[sim.n_then].dt = us; sim.then[sim.n_then++].keys = keys; }
}
#ifdef DT_GUIDE
// A person reads a new screen of the Antenna Guide before tapping it, and the guide takes no tap
// until its screen has been on the panel for GD_QUIET_MS (gd_touch): the script's taps wait that
// out. The taps that come sooner on purpose are made with touch_at() (lv_sim_guide.c).
static void guide_read(void)
{
  if (!U.active || U.view != V_GUIDE) return;
  if (G.fresh) idle(1);
  uint64_t ready = ((uint64_t)G.drawn + GD_QUIET_MS + 50) * MS;
  if (sim.us < ready) run_until(ready);
}
#endif
static void tap_for(int x, int y, int ms)
{
#ifdef DT_GUIDE
  guide_read();
#endif
  press_when_read(EV_TOUCH, x, y, ms, 3, "tap");
}
static void click_right(void) { press(LV_KEY_RIGHT, T_CLICK); }
static void click_left(void)  { press(LV_KEY_LEFT, T_CLICK); }
static void hold_right(void)  { press(LV_KEY_RIGHT, T_HOLD); }      // held until LET GO shows, then let go: select
static void hold_left(void)   { press(LV_KEY_LEFT, T_HOLD); }       // the same to the left: back
static void tap(int x, int y) { tap_for(x, y, T_TAP); }

// Reading the screen
static int says(const char *phrase) { return strstr(sim_screen_text(), phrase) != NULL; }
static int kept_says(const char *phrase) { return strstr(sim.latch_text, phrase) != NULL; }
// How many texts on the screen are exactly this: for words too short to look for inside others
static int shown(const char *exact)
{
  int n = 0;
  for (int i = 0; i < sim.n_txt; i++) n += !strcmp(sim.txt[i].s, exact);
  return n;
}
static int port_said(const char *phrase)
{
  for (int i = 0; i < sim.n_lvt; i++) if (strstr(sim.lvt[i], phrase)) return 1;
  return 0;
}
// Where the screen says exactly this: in the row of keys along the bottom, or above it
static int find_text(const char *label, int keys, int *x, int *y)
{
  for (int i = 0; i < sim.n_txt; i++)
    if (!strcmp(sim.txt[i].s, label) && (sim.txt[i].y >= DT_KEYS_Y) == keys) {
      *x = sim.txt[i].x + sim.txt[i].w / 2; *y = sim.txt[i].y + sim.txt[i].h / 2;
      return 1;
    }
  return 0;
}
static void nothing_says(const char *label)
{
  printf("  FAIL nothing on the screen says \"%s\" (view %s)\n", label, view_name[U.view]);
  printf("       on the screen: %s\n", sim_screen_text());
  sim.fails++;
}
// Tap the words on the screen: a list row by its name, a number-pad key by its digit
static void tap_text(const char *label)
{
  int x, y;
  if (!find_text(label, 0, &x, &y)) { nothing_says(label); return; }
  tap(x, y);
}
// Where a key of the bottom row is, by its label. The arrow keys are drawn, not written: those
// are found through the key layout.
static int find_key(const char *label, int *x, int *y)
{
  if (find_text(label, 1, x, y)) return 1;
  if (!strcmp(label, DT_KEY_UP) || !strcmp(label, DT_KEY_DOWN))
    for (int px = 0; px < DT_W; px++) {
      int k = dt_key_at(&M, px);
      if (k >= 0 && M.keys[k] && !strcmp(M.keys[k], label)) { *x = px + 12; *y = DT_KEYS_Y + 16; return 1; }
    }
  return 0;
}
// Tap a key of the bottom row by its label
static void tap_key(const char *label)
{
  int x, y;
  if (!find_key(label, &x, &y)) { nothing_says(label); return; }
  tap(x, y);
}
// A finger put down on one spot and left there for `ms`
static void rest(int x, int y, int ms) { touch_at(gap(), x, y, ms); run(); }
// Row i of the list on screen
static int item(int i, const char *label, const char *value)
{
  return i < M.n_items && M.items[i].label && !strcmp(M.items[i].label, label) &&
         (!value || (M.items[i].value && !strcmp(M.items[i].value, value)));
}
// Where the last touch landed, as the firmware worked it out, on the picture
static void touch_landed(int *x, int *y) { int lx, ly; touch_position(&lx, &ly); dt_touch_to_portrait(lx, ly, x, y); }

// PORT 1
static void attach(int dev) { sim.dev = dev; sim.rng = sim.seed; }
static void antenna(double hz, double q, double ohms) { sim.dev_f = hz; sim.dev_q = q; sim.dev_r = ohms; attach(DEV_ANTENNA); }
static void resistor(double ohms) { sim.dev_r = ohms; attach(DEV_RESISTOR); }
// The distance, for point i of the last sweep, between what DipStick holds and what is on PORT 1
static double point_error(int i)
{
  double complex g = sim_port(getFrequency(i));
  return hypot(measured[0][i][0] - creal(g), measured[0][i][1] - cimag(g));
}
// The largest such distance over the last full sweep (point `but` left out, if there is such a point)
static double sweep_error_but(int but)
{
  double worst = 0;
  for (int i = 0; i < sweep_points; i++) if (i != but && point_error(i) > worst) worst = point_error(i);
  return worst;
}
static double sweep_error(void) { return sweep_error_but(-1); }

// Does DipStick hold, for point i of the sweep, the reading of point `of` (corrected as point i
// is)? For sweeps made without noise: next-door points then differ by far more than rounding.
static int point_holds(int i, int of)
{
  double complex raw = sim_raw(getFrequency(of));
  float d[2] = {(float)creal(raw), (float)cimag(raw)}, c[3][2];
  cal_interpolate(getFrequency(i), c);
  apply_error_term(d, c);
  return fabsf(measured[0][i][0] - d[0]) < 1e-6f && fabsf(measured[0][i][1] - d[1]) < 1e-6f;
}

// Power
static void power_off(void)
{
  sim.powered = 0;
  sim.n_ev = sim.wait.on = sim.keys = sim.touch = 0;
  sim.script_end = 0;
  memset(sim.fb, 0, sizeof sim.fb);
  sim.n_txt = sim.n_lvt = 0;
}
static void power_on(void)
{
  power_off();
  sim_statics_call(1);
  sim.us = 0; sim.powered = 1; sim.halt_why = HALT_NONE;
  sim.read_us = 0;
  sim.key_read = sim.cue_up = 0;
  sim.keys_down_us = sim.keys_up_us = sim.key_up_read_us = sim.key_up_last_us = sim.acted_us = sim.cue_us = sim.cue_gone_us = 0;
  sim.key_run_us = sim.key_held_us = 0;
  sim.flash_end_us = 0; sim.cue_save = 0;
  sim_acted_now(sim.acted);
  sim.rot_alt = sim.backlight = sim.avg = sim.capture = 0;
  sim.rf_on = sim.guide_stopped = sim.halt_spins = sim.halt_other = sim.halt_rf = 0;
  sim.gd_job = 0; sim.gd_prev_us = 0; sim.gd_last_khz = 0;
  sim.main_conf = sim.main_gone = sim.adc_ready = 0; sim.main_host_us = 0;
  sim.rng = sim.seed;
  sim.latch_arm = LATCH_BLIT; sim.latch_have = 0;     // the power-on screen, as it is when the menu starts to cover it
}
static void off_on(void) { power_on(); poll(); }      // and the first turn of the main loop: start-up

// The start of a numbered section of the script. Whatever the sections before it did, and however
// long they took, the unit is in the same state here: just switched on (so every variable of the
// firmware is at its start value and the clock at 0), with the noise, a calibration step's noise
// and the run of pauses between presses each started from the section's name (the number in front
// is left out, so a section put in ahead of this one changes nothing in it), and nothing left
// scripted. Two things do come from earlier sections: what is on PORT 1, and, with SAVED_KEPT, the
// saved data in flash. Neither depends on how long anything took: a calibration step's readings
// have their own noise (lv_measure_s11). With SAVED_ERASED the unit is as it was when the run
// began: nothing saved, and the touch panel the port's own touch map fits.
enum { SAVED_ERASED, SAVED_KEPT };
static uint32_t seed_of(const char *name, char salt)
{
  uint32_t h = 2166136261u;                           // FNV-1a
  for (const char *p = name; *p; p++) h = (h ^ (uint8_t)*p) * 16777619u;
  h = (h ^ (uint8_t)salt) * 16777619u;
  if (sim.salt) h = (h ^ (uint32_t)sim.salt) * 16777619u;   // --salt
  return h ? h : SIM_SEED;                            // the noise generator cannot start from 0
}
// What a section is handed by the ones before it, as one line of the log: if this line and all that
// follow are the same in two runs, nothing an earlier section did differently has reached this one
static void handed_on(const char *when)
{
  static const char *const part[] = {"nothing", "the OPEN", "the SHORT", "the LOAD"};
  char on_port[80];
  if (sim.dev == DEV_ANTENNA) snprintf(on_port, sizeof on_port, "an antenna, %.3f MHz, Q %.0f, %.0f ohm", sim.dev_f / 1e6, sim.dev_q, sim.dev_r);
  else if (sim.dev == DEV_RESISTOR) snprintf(on_port, sizeof on_port, "%.0f ohm", sim.dev_r);
  else if (sim.dev == DEV_READS_AS) snprintf(on_port, sizeof on_port, "a part made to read %.0f %+.0fj ohm", sim.dev_r, sim.dev_x);
  else snprintf(on_port, sizeof on_port, "%s", part[sim.dev]);
  printf("       %s: saved data %08x; on PORT 1 %s; touch panel %.2f %+.0f, %.2f %+.0f\n", when,
         (unsigned)golden_hash(SIM_FLASH, SIM_FLASH_SIZE), on_port, sim.touch_gain[0], sim.touch_off[0], sim.touch_gain[1], sim.touch_off[1]);
}
// --disturb: presses that change nothing the unit keeps, made where a section starts. They shift the
// clock, the pauses and the noise of everything the section does after them. (Not counted in the
// totals at the end of the run, so those lines compare too.)
static void disturb(void)
{
  int made = sim.made, acted = sim.acted_n, menu = U.view == V_MENU;
  printf("       (disturbed here: %stwice a click and a click back, two sweeps left alone)\n", menu ? "a tap where nothing is, " : "");
  if (menu) tap(DT_W - 20, 8);                        // the right half of the status bar: on the menu nothing is there
  click_right(); click_left(); click_right(); click_left();
  idle(2);
  sim.made = made; sim.acted_n = acted;
}
static void section(const char *title, int saved)
{
  const char *name = title + strspn(title, "0123456789. ");
  printf("%s\n", title);
  sim.seed = seed_of(name, 'n');
  sim.rng_cal = seed_of(name, 'c');
  sim.gestures = (int)(seed_of(name, 'g') % 600);
  sim.init_result = 0;
  sim.usb_busy_from = sim.usb_busy_until = 0;
  sim.noise_off = sim.meas_fail = sim.meas_flag = sim.flash_fail = sim.flash_cut = sim.flash_fail_nth = sim.click_in_redraw = 0;
  sim.touch_jump = sim.touch_reads = sim.touch_bounce = sim.end_click = 0;
  sim.touch_gap_us = 2500;
  sim.fail_if = NULL;
  sim.usb_host = sim.usb_conf = sim.spike_every = sim.slow_us = sim.crumb_trap = 0;
  sim.usb_host_at = sim.usb_conf_at = sim.usb_conf_until = sim.usb_gone_from = sim.usb_gone_until = 0;
  sim.flash_silent = 0;
  sim.redraw_press_ms = sim.gd_fail_every = sim.grid_bad = 0;
  sim.jog_at_reading = sim.jog_at_flash = 0;
  sim.temp_mv = 1430;
  if (saved == SAVED_ERASED) {
    sim_flash_writable(1);
    memset(SIM_FLASH, 0xFF, SIM_FLASH_SIZE);
    sim_flash_writable(0);
    sim.touch_gain[0] = sim.touch_gain[1] = 1; sim.touch_off[0] = sim.touch_off[1] = 0;
  }
  handed_on("starts with");
  off_on();
  if (sim.disturb == atoi(title)) disturb();
}

// Screenshots
static void save_picture(const char *name, uint16_t px[LV_H][LV_W])
{
  char path[96];
  snprintf(path, sizeof path, "out_lv/%s.ppm", name);
  int keep = !sim.salt && !sim.disturb && !sim.fuzz;  // with any of these, out_lv/ is left with the pictures of the plain run
  FILE *f = keep ? fopen(path, "wb") : NULL;
  if (keep && !f) { printf("  FAIL can't write %s\n", path); sim.fails++; }
  if (f) {
    fprintf(f, "P6 %d %d 255\n", LV_W, LV_H);
    for (int y = 0; y < LV_H; y++) for (int x = 0; x < LV_W; x++) {
      uint16_t v = px[y][x];
      uint8_t rgb[3] = {(uint8_t)(((v >> 11) & 31) * 255 / 31), (uint8_t)(((v >> 5) & 63) * 255 / 63), (uint8_t)((v & 31) * 255 / 31)};
      fwrite(rgb, 1, 3, f);
    }
    if (fclose(f)) { printf("  FAIL can't finish %s\n", path); sim.fails++; }
  }
  for (int i = 0; i < golden_n; i++)
    if (!strcmp(golden_got[i].name, name)) { printf("  FAIL two screenshots are called %s\n", name); sim.fails++; }
  if (golden_n >= GOLDEN_MAX) { printf("  FAIL %s: more screenshots than golden.h holds (%d)\n", name, GOLDEN_MAX); sim.fails++; }
  golden_add(name, px, sizeof sim.fb);
  printf("       picture %s %016llx\n", name, (unsigned long long)golden_hash(px, sizeof sim.fb));
}
// Nothing a DipStick screen says may tell of a jog that is pushed, rolled or held to keep going:
// this unit's jog has two directions, no push that can be read, and does not repeat.
static const char *jog_wording(const char *s)
{
  static const char *const not_here[] = {"Push", "PUSH", "push it", "the push", "Roll", "roll the", "keep going", "middle key"};
  for (unsigned i = 0; s && i < sizeof not_here / sizeof not_here[0]; i++) if (strstr(s, not_here[i])) return not_here[i];
  return NULL;
}

static void jog_words(const char *name, const char *text)
{
  const char *w = jog_wording(text);
  if (w && !sim.jog_words++) snprintf(sim.jog_words_s, sizeof sim.jog_words_s, "\"%s\" on %s", w, name);
}
static void shot(const char *name)
{
  jog_words(name, sim_screen_text());
  if (sim.txt_bad) { printf("  FAIL %s: %d text(s) leave the screen or lack a glyph, first \"%s\"\n", name, sim.txt_bad, sim.txt_bad_s); sim.fails++; }
  if (dt_gfx_overflow()) { printf("  FAIL %s: more on the screen than the drawing memory holds\n", name); sim.fails++; }
  save_picture(name, sim.fb);
}
static void shot_latch(const char *name)
{
  if (!sim.latch_have) { printf("  FAIL %s: nothing was kept\n", name); sim.fails++; return; }
  jog_words(name, sim.latch_text);
  save_picture(name, sim.latch);
  sim.latch_have = 0;
}

static int flash_blank(uint32_t addr, uint32_t len)
{
  for (uint32_t i = 0; i < len; i++) if (SIM_FLASH[addr - LV_FLASH_BASE + i] != 0xFF) return 0;
  return 1;
}

// How far from its dip the antenna on PORT 1 stays within 0.01 of its lowest SWR
static double dip_flat_hz(void)
{
  double hz = 0, g0 = cabs(sim_port(sim.dev_f)), least = (1 + g0) / (1 - g0);
  if (sim.dev != DEV_ANTENNA) return 0;
  for (;; hz += sim.dev_f * 1e-5) {
    double g = cabs(sim_port(sim.dev_f + hz));
    if ((1 + g) / (1 - g) > least + 0.01) return hz;
  }
}
// Antenna Check after a full sweep, read off the screen: the BEST SWR line must give the antenna's
// own SWR to 0.03, and a frequency on the flat bottom of its dip, where the antenna itself is within
// 0.01 of that SWR (which point of the bottom reads lowest is for the noise to decide), or one
// sweep step off if that is more. `but`: a point of the sweep that is known to hold something else
// than its own reading, or -1
static void check_reading_but(const char *band, double hz, double swr_at_dip, int but)
{
  char b[240];
  const char *line = "(no such line)";
  double swr = 0, mhz = 0, tol = fmax(getFrequencyStep(), dip_flat_hz());
  for (int i = 0; i < sim.n_txt; i++)
    if (sscanf(sim.txt[i].s, "%lf at %lf MHz", &swr, &mhz) == 2) { line = sim.txt[i].s; break; }
  snprintf(b, sizeof b, "%s: BEST SWR on the screen is \"%s\"; the antenna is %.2f at %.3f MHz, give or take %.3f",
           band, line, swr_at_dip, hz / 1e6, tol / 1e6);
  expect(b, says("BEST SWR") && fabs(swr - swr_at_dip) < 0.03 && fabs(mhz * 1e6 - hz) <= tol + 500);
  if (but < 0) snprintf(b, sizeof b, "%s: every point of the sweep within 0.005 of what is on PORT 1 (worst %.4f)", band, sweep_error());
  else snprintf(b, sizeof b, "%s: every other point of the sweep within 0.005 of what is on PORT 1 (worst %.4f)", band, sweep_error_but(but));
  expect(b, sweep_error_but(but) < 0.005);
}
static void check_reading(const char *band, double hz, double swr_at_dip) { check_reading_but(band, hz, swr_at_dip, -1); }

// A chart after one sweep with this on PORT 1: the marker's Z line must be there, fit the screen
// and be right, however large the figures. Returns the length of that line. (With the SHORT on,
// a resistance a shade below zero shows as -0.0: dt_fmt_fixed() keeps the sign.)
static int chart_with(int dev, const char *what)
{
  char b[200];
  const char *z = "";
  attach(dev); idle(1);
  for (int i = 0; i < sim.n_txt; i++) if (!strncmp(sim.txt[i].s, "Z ", 2)) z = sim.txt[i].s;
  double complex g = sim_port(M.mk_f), truth = 50 * (1 + g) / (1 - g);
  double size = hypot(M.r, M.x);
  int right = dev == DEV_OPEN ? size > 50000 : dev == DEV_SHORT ? size < 1 :
              fabs(M.x - cimag(truth)) < 0.05 * cabs(truth) && fabs(M.r - creal(truth)) < 0.05 * cabs(truth);
  snprintf(b, sizeof b, "%s with %s on PORT 1: the marker reads R %.1f, X %.1f ohm in a line of %d characters, on the screen",
           M.title, what, M.r, M.x, (int)strlen(z));
  expect(b, U.view == V_CHART && *z && right && !sim.txt_bad && !dt_gfx_overflow());
  return (int)strlen(z);
}

// One calibration by jog, from the list of ranges with the highlight on the range wanted
static void calibrate_by_jog(void)
{
  hold_right();
  attach(DEV_OPEN);  hold_right();
  attach(DEV_SHORT); hold_right();
  attach(DEV_LOAD);  hold_right();
}

//------------------------------------------------------------------------------
static void t_stub(void)
{
  printf("0. The stand-in board keeps its own rules\n");
  uint8_t two[2] = {0x34, 0x12}, four[4] = {1, 2, 3, 4};
  expect("flash starts erased", flash_blank(LV_FLASH_BASE, SIM_FLASH_SIZE));
  expect("an erased cell takes a write and reads it back",
         lv_flash_erase(LV_FLASH_BASE, LV_FLASH_SECTOR) == 1 && lv_flash_write(LV_FLASH_BASE, two, 2) == 1 &&
         SIM_FLASH[0] == 0x34 && SIM_FLASH[1] == 0x12 && sim.flash_bad == 0);
  expect("writing the same cell again is refused and counted", lv_flash_write(LV_FLASH_BASE, two, 2) == 0 && sim.flash_bad == 1);
  expect("an odd address is refused and counted", lv_flash_write(LV_FLASH_BASE + 0x801, two, 2) == 0 && sim.flash_bad == 2);
  expect("an erase off a sector boundary is refused and counted", lv_flash_erase(LV_FLASH_BASE + 0x100, LV_FLASH_SECTOR) == 0 && sim.flash_bad == 3);
  expect("an erase below the area is refused and counted", lv_flash_erase(LV_FLASH_BASE - LV_FLASH_SECTOR, LV_FLASH_SECTOR) == 0 && sim.flash_bad == 4);
  expect("a write across the end of the area is refused and counted", lv_flash_write(LV_FLASH_END - 2, four, 4) == 0 && sim.flash_bad == 5);
  expect("an erase of half a sector is counted", lv_flash_erase(LV_FLASH_BASE, LV_FLASH_SECTOR / 2) == 1 && sim.flash_bad == 6);
  expect("and after all that the area is erased and nothing outside the first sector was touched",
         flash_blank(LV_FLASH_BASE, SIM_FLASH_SIZE) && sim.flash_lo == LV_FLASH_BASE && sim.flash_hi == LV_FLASH_BASE + LV_FLASH_SECTOR);
  sim.flash_bad = sim.flash_calls = 0; sim.flash_sectors = sim.flash_words = 0;
  sim.flash_lo = LV_FLASH_END; sim.flash_hi = LV_FLASH_BASE;

  // The test set: raw readings are wrong, and the textbook three-term correction puts them right
  sim.noise_off = 1;
  double least_raw = 9, worst_fixed = 0;
  for (double f = 2e6; f < 3e9; f *= 1.7) {
    attach(DEV_OPEN);  double complex o = sim_raw(f);
    attach(DEV_SHORT); double complex s = sim_raw(f);
    attach(DEV_LOAD);  double complex l = sim_raw(f);
    antenna(f * 1.02, 10, 70);
    double complex m = sim_raw(f), g = sim_port(f);
    double complex fixed = (m - l) * (o - s) / ((o + s - 2 * l) * (m - l) - 2 * (o - l) * (s - l));
    if (cabs(o - 1) < least_raw) least_raw = cabs(o - 1);
    if (cabs(fixed - g) > worst_fixed) worst_fixed = cabs(fixed - g);
  }
  sim.noise_off = 0;
  expect("a raw reading of the OPEN is 0.3 or more from the truth at every frequency", least_raw > 0.3);
  expect("OPEN, SHORT and LOAD readings correct an antenna's reading exactly", worst_fixed < 1e-9);

  uint64_t t0 = sim.us;
  float re, im;
  lv_sleep_ms(100);
  expect("lv_sleep_ms(100) is 100 ms on the clock", sim.us - t0 == 100 * MS);
  t0 = sim.us; lv_measure_s11(14000000, &re, &im);
  expect("a reading at 14 MHz costs one capture, 12.3 ms", sim.us - t0 == 12300);
  t0 = sim.us; lv_measure_s11(900000000, &re, &im);
  expect("at 900 MHz two captures, 24.6 ms", sim.us - t0 == 24600);
  attach(DEV_NOTHING);
}

static void t_first_start(void)
{
  section("1. First switch-on, nothing saved", SAVED_ERASED);
  expect("the power-on screen says DipStick and LiteVNA 64", port_said("DipStick") && port_said("LiteVNA 64"));
  shot_latch("power_on");
  expect_view(V_MENU, M_CAL);
  expect("the picture is upright and the backlight full", !sim.rot_alt && sim.backlight == 100);
  expect("Calibrate says START HERE and the status bar NO CAL", says("START HERE") && says("NO CAL"));
  expect("the note says where to begin", says("No calibration saved yet. Start with Calibrate"));
  expect("the battery reads 83% (3.95 V)", says("83%"));
  expect("the settings sector was written once, and nothing else", sim.flash_sectors == 1 && sim.flash_lo == LV_FLASH_BASE &&
         sim.flash_hi <= LV_FLASH_BASE + LV_FLASH_SECTOR && ((const config_t *)CONFIG_ADDR)->magic == LV_MAGIC);
  shot("menu_first_run");
  uint64_t t0 = sim.us;
  idle(1);
  note("one background sweep on the menu: %.2f s", (sim.us - t0) / 1e6);
  expect("a sweep of 101 points near 14 MHz takes 1.24 s", about(sim.us - t0, 101 * 0.0123));
}

static void t_jog(void)
{
  section("2. Getting around with the jog", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  click_right(); expect_view(V_MENU, M_ADV);
  click_right(); click_right(); expect_view(V_MENU, M_CHECK);       // past the last row: round to the first
  shot("menu_antenna_check");
  click_left(); expect_view(V_MENU, M_SETTINGS);
  hold_right(); expect_view(V_SETTINGS, 0);
  expect("eight settings: Theme, Screen, Jog direction, Touch calibration, Reference, ITU region, Firmware update, About",
         M.n_items == 8 && says("Theme") && says("Screen") && says("Jog direction") && says("Touch calibration") &&
         says("Reference") && says("ITU region") && says("Firmware update") && says("About"));
  shot("settings");
  hold_left(); expect_view(V_MENU, M_SETTINGS);
  // The README says half a second; the port waits 0.6 s after its 20 ms debounce
  press(LV_KEY_RIGHT, 550);
  expect("a press of 0.55 s is still a click: it moves", U.view == V_MENU && U.sel == M_CHECK);
  press(LV_KEY_RIGHT, 700);
  expect("a press of 0.7 s is a hold: it opens (no band yet, so the band groups)", U.view == V_GROUPS);
  shot("band_groups");
  hold_left(); expect_view(V_MENU, 0);
  click_left();
  // A hold is acted on when the jog is let go, and then only within 2 s of the LET GO cue. (Until
  // V0.2 it was acted on with the jog still held: held for 3 s, this opened Settings.) Sections 29, 30.
  press(LV_KEY_RIGHT, 3000);
  expect("held for 3 s, longer than LET GO waits: nothing opens, nothing moves", U.view == V_MENU && U.sel == M_SETTINGS && DT_THEME_IDX == 0);
  // As on the H4, back from the main menu is Antenna Check
  antenna(14.2e6, 20, 60);
  hold_left(); expect_view(V_CHECK, -1);
  idle(1);
  int x, y;
  expect("uncalibrated: the screen says NOT CALIBRATED and has a CAL key", says("NOT CALIBRATED") && find_text("CAL", 1, &x, &y) && M.uncal);
  note("without calibration the readings are up to %.2f from what is on PORT 1", sweep_error());
  expect("and the readings are indeed far off (0.1 or more)", sweep_error() > 0.1);
  shot("check_not_calibrated");
  hold_left(); expect_view(V_MENU, M_CHECK);
}

static void t_touch(void)
{
  section("3. Getting around by touch", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  tap_text("Settings"); expect_view(V_SETTINGS, 0);
  tap_key("DOWN"); expect_view(V_SETTINGS, 1);
  tap_key("UP"); expect_view(V_SETTINGS, 0);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
  tap_text("Advanced"); expect_view(V_ADV, 0);
  shot("advanced");
  tap_key("MENU"); expect_view(V_MENU, M_ADV);
  tap(40, 8); expect_view(V_HELP, -1);
  // (Until V0.2 the page was the H4's: "Roll the jog to move (hold it to keep going), push it to open")
  expect("the help page tells of this unit's jog: click to move, hold right until LET GO shows and let go to choose, hold left the same way to go back",
         says("Click the jog left or right to move. To choose, hold it right until LET GO shows, then let go. To go back, hold it left the same way. "
              "Nothing happens until you let go.") &&
         says("You can also tap rows and the keys along the bottom. Tap a title with a ? for its help page."));
  expect("all of the help page shows", !dt_help_clipped && !sim.txt_bad);
  shot("help_menu");
  tap_key("BACK"); expect_view(V_MENU, M_ADV);
  // A finger left on the row: acted on once, and the new screen is drawn when it lifts
  int x, y;
  find_text("Settings", 0, &x, &y);
  uint64_t t0 = sim.us + T_GAP * MS;
  touch_at(T_GAP, x, y, 1500); run();
  expect("a finger left on Settings for 1.5 s opens it once and changes nothing in it", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0);
  note("the new screen was complete %.2f s after the finger went down", (sim.last_blit_us - t0) / 1e6);
  expect("the new screen is drawn only once the finger has lifted", sim.last_blit_us - t0 > 1500 * MS && sim.last_blit_us - t0 < 2000 * MS);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // Left on for more than 2 s. dt_ui.c stops waiting for the finger after 2 s, with touch_check()
  // still holding it to be down. The port's input_poll() asks for the panel again when the finger
  // lifts, so touch_check() sees that, and the next tap is a new one. (Until V0.2 it asked only
  // while the panel read touched: the lift was never seen, every later touch was taken for that
  // same finger, and touch was dead until the unit was switched off.) More of this in section 24.
  t0 = sim.us + T_GAP * MS;
  touch_at(T_GAP, x, y, 3000); run();
  expect("a finger left on Settings for 3 s opens it once too", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0);
  expect("and the screen changes 2 s after the touch began, when the wait gives up", sim.last_blit_us - t0 > 2000 * MS && sim.last_blit_us - t0 < 2700 * MS);
  tap_key("MENU");
  expect("after that a tap on MENU goes to the menu", U.view == V_MENU && U.sel == M_SETTINGS);
  tap_text("Settings"); tap_key("DOWN"); tap_text("About");
  expect("and so does every other tap: Settings, DOWN, About", U.view == V_ABOUT);
  tap_key("BACK"); expect_view(V_SETTINGS, S_ABOUT);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
}

static void t_calibrate_hf(void)
{
  section("4. Calibrating HF with the jog", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  hold_right(); expect_view(V_CAL_SETUP, 0);
  expect("four ranges: HF, VHF/UHF, LoRa/33cm and 1 to 3 GHz", M.n_items == 4 && says("HF all bands") && says("VHF / UHF") && says("LoRa / 33cm") && says("1 to 3 GHz"));
  shot("cal_setup");
  hold_right(); expect_view(V_CAL_STEP, -1);
  expect("step 1 of 3 asks for the OPEN on PORT 1", says("STEP 1 OF 3") && says("Attach the OPEN") && says("PORT 1") && says("CALIBRATE \x80 HF ALL"));
  expect("the sweep is 1.5 to 31 MHz, 201 points", frequency0 == 1500000 && frequency1 == 31000000 && sweep_points == 201);
  shot("cal_step_open");
  attach(DEV_OPEN);
  sim.latch_arm = LATCH_AVERAGING;
  long c0 = sim.captures;
  hold_right();
  expect("while it measures the screen says so", kept_says("measuring...") && kept_says("MEASURING"));
  shot_latch("cal_measuring");
  note("one calibration step: %.2f s", sim.avg_took_us / 1e6);
  expect("the step read 201 points at two captures each, 4.9 s", about(sim.avg_took_us, 201 * 2 * 0.0123) && sim.captures - c0 >= 402);
  expect("averaging is back to automatic afterwards", sim.avg == 0);
  expect("step 2 asks for the SHORT", U.view == V_CAL_STEP && U.cal_step == 1 && says("STEP 2 OF 3") && says("Attach the SHORT"));
  shot("cal_step_short");
  // Nothing reads the jog while a step measures: a click then is not seen at all
  attach(DEV_SHORT);
  jog_at(T_GAP + 2500, LV_KEY_LEFT, T_CLICK);
  hold_right();
  expect("a jog click during the measurement is lost: step 3 follows as if it had not happened", U.view == V_CAL_STEP && U.cal_step == 2 && !U.cal_warn);
  shot("cal_step_load");
  attach(DEV_LOAD);
  hold_right(); expect_view(V_CAL_DONE, -1);
  expect("the screen says Calibrated, 1.500 to 31.000 MHz, 201 points, saved as HF ALL",
         says("Calibrated") && says("1.500 MHz \x83 31.000 MHz") && says("201") && says("SAVED AS HF ALL") && !U.cal_save_bad);
  expect("ready bands 160m to CB", says("160m \x83 CB"));
  shot("cal_done_hf");
  const properties_t *p = get_properties(0);
  expect("it is in flash, in the first calibration slot, and reads back whole",
         p && p->_cal_frequency0 == 1500000 && p->_cal_frequency1 == 31000000 && p->_cal_sweep_points == 201 && (p->_cal_status & CALSTAT_APPLY));
  expect("only that slot and the settings sector were written", sim.flash_hi == SLOT_ADDR(1) && flash_blank(RESULTS_ADDR, LV_FLASH_SECTOR));
  expect("no flash rule was broken", sim.flash_bad == 0);
  antenna(14.2e6, 20, 60);
  sim.latch_arm = LATCH_FRAME;
  hold_right(); expect_view(V_CHECK, -1);             // the main key of the Calibrated screen
  expect("its first frame says Sweeping...: the sweeps so far were made without this calibration", kept_says("CAL OK") && kept_says("Sweeping...") && !kept_says("BEST SWR 1"));
  sim.latch_have = 0;
  idle(1);
  expect("with no band chosen it sweeps the whole calibrated range and finds the dip near 14.2 MHz",
         dt_band < 0 && frequency0 == 1500000 && frequency1 == 31000000 && fabs(U.res.f_dip - 14.2e6) <= getFrequencyStep() && says("CAL OK"));
  shot("check_whole_range");
  hold_left(); expect_view(V_MENU, M_CHECK);
}

static void t_check_20m(void)
{
  section("5. Antenna Check on 20m", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect_view(V_MENU, M_CHECK);
  expect("with a calibration saved and no band chosen yet, it starts on the menu and sweeps the calibrated range",
         dt_band < 0 && frequency0 == 1500000 && frequency1 == 31000000 && sweep_points == 201);
  idle(1);                                            // left on the menu for one whole sweep, of the whole range
  expect("the menu's Calibrate row now says OK", item(M_CAL, "Calibrate", "OK") && shown("OK") == 1 && !says("START HERE"));
  shot("menu_calibrated");
  hold_right(); expect_view(V_GROUPS, 0);
  hold_right(); expect_view(V_BANDS, 0);
  expect("the HF bands show the HF ALL calibration", M.n_items == 10 && item(5, "20m", "HF ALL"));
  shot("bands_hf");
  for (int i = 0; i < 5; i++) click_right();
  expect_view(V_BANDS, 5);
  sim.latch_arm = LATCH_FRAME;
  hold_right(); expect_view(V_CHECK, -1);
  expect("20m: sweep 13.825 to 14.525 MHz, target 14.175", dt_band == 5 && frequency0 == 13825000 && frequency1 == 14525000 && dt_target_freq == 14175000);
  // The sweep before was of the whole range, where the target was 16.25 MHz and read HIGH. A result
  // is shown only while it comes from a whole sweep of the band and calibration in use (`swept` in
  // dipstick.c), so that one is not drawn under the new band's name. (Until V0.2 it was.)
  expect("the first frame for 20m says Sweeping... and gives no figures: no sweep of 20m is in yet",
         kept_says("20m") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - ") && !kept_says("HIGH"));
  shot_latch("check_20m_first_frame");
  uint64_t t0 = sim.us;
  idle(1);
  note("one sweep of 20m: %.2f s", (sim.us - t0) / 1e6);
  expect("a 201-point sweep at one capture and its redraw take 2.8 s", about(sim.us - t0, 201 * 0.0123 + 0.31));
  check_reading("20m", 14.2e6, 1.20);
  expect("rated GOOD at the target, 14.175 MHz, and ON TARGET: the dip is 25 kHz away and the 2:1 width far more", says("GOOD") && says("ON TARGET") && says("2:1 WIDTH"));
  shot("check_20m");
  // A reading that fails is tried twice more; after that its point takes the reading before it.
  // Without noise for these two sweeps, so that one point's reading can be told from the next one's.
  sim.noise_off = 1;
  long r0 = sim.readings;
  sim.fail_after = sim.readings + 100; sim.meas_fail = 2;
  idle(1);
  expect("a reading that fails twice is tried a third time: 203 readings for 201 points, and point 100 holds its own",
         sim.readings - r0 == 203 && sim.meas_fail == 0 && point_holds(100, 100) && !point_holds(100, 99));
  check_reading("20m, a reading near the dip failing twice", 14.2e6, 1.20);
  r0 = sim.readings;
  sim.fail_after = sim.readings + 100; sim.meas_fail = 3;
  idle(1);
  expect("one that fails three times is given up: 203 readings again, and point 100 holds the reading of point 99",
         sim.readings - r0 == 203 && sim.meas_fail == 0 && point_holds(100, 99) && !point_holds(100, 100));
  // Point 100 is then off by one step along the antenna's curve, which near the dip is 0.005 by itself
  note("point 100, holding its neighbour's reading, is %.4f from what is on PORT 1", point_error(100));
  check_reading_but("20m, the same reading failing three times", 14.2e6, 1.20, 100);
  // The first point of a sweep has no reading before it: it takes the first good one that follows.
  // (Until V0.2 it was left at a raw reading of zero, which a calibration corrects to very nearly
  // a perfect match: BEST SWR 1.07 at low edge, and SHORTEN.) More of this in section 27.
  r0 = sim.readings;
  sim.fail_after = sim.readings; sim.meas_fail = 3;
  idle(1);
  note("with the first point failing three times, the best SWR of the sweep reads %.2f", U.res.swr);
  expect("when it is the first point that fails three times, it takes the reading of the second: 203 readings, and no match at the low edge",
         sim.readings - r0 == 203 && sim.meas_fail == 0 && point_holds(0, 1) && !point_holds(0, 0) && !says("at low edge") && !says("dip is outside"));
  check_reading_but("20m, the first reading failing three times", 14.2e6, 1.20, 0);
  sim.noise_off = 0;
  idle(1);
  check_reading("20m, the sweep after that", 14.2e6, 1.20);
  attach(DEV_LOAD); idle(1);
  expect("the LOAD reads 1.00 and NO DIP", says("1.00") && says("NO DIP") && says("FLAT"));
  shot("check_20m_load");
  attach(DEV_NOTHING); idle(1);
  expect("with nothing on PORT 1 it says No load", says("No load") && says("Check coax and connector"));
  shot("check_20m_nothing");
  antenna(14.2e6, 20, 60); idle(1);
  hold_right();
  expect("holding right steps MODE to CW and moves the target to 14.035 MHz", U.view == V_CHECK && dt_mode == DT_MODE_CW && dt_target_freq == 14035000 && says("CW"));
  click_right();
  expect("a click right nudges the target up 7 kHz", dt_target_freq == 14042000);
  tap_text("TARGET (TAP TO TYPE)"); expect_view(V_KEYPAD, -1);
  expect("tapping TARGET opens the number pad", says("ENTER TARGET"));
  tap_text("1"); tap_text("4"); tap_text("."); tap_text("3");
  expect("14.3 typed", !strcmp(U.kp, "14.3"));
  shot("keypad_target");
  tap_key("MHz"); expect_view(V_CHECK, -1);
  idle(1);
  expect("target 14.300 MHz: the dip is 100 kHz below it, so SHORTEN 0.7%", dt_target_freq == 14300000 && says("SHORTEN 0.7%") && says("below target"));
  shot("check_20m_shorten");
}

static void t_off_on(void)
{
  int words = sim.flash_words;
  section("6. Off and on again", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("the calibration is still there", get_properties(0) != NULL && (cal_status & CALSTAT_APPLY) && cal_frequency0 == 1500000);
  expect("it starts straight in Antenna Check on 20m, the band last opened", U.view == V_CHECK && dt_band == 5 && says("20m") && says("CAL OK"));
  expect("switching on wrote nothing to flash", sim.flash_words == words);
  idle(1);
  check_reading("20m after off and on", 14.2e6, 1.20);
  expect("the MODE and the typed target are not kept: BAND, 14.175 MHz", dt_mode == DT_MODE_BAND && dt_target_freq == 14175000);
  shot("check_20m_after_off_on");
}

static void t_calibrate_vhf(void)
{
  section("7. Calibrating VHF/UHF by touch, with the wrong parts on the way", SAVED_KEPT);
  expect("it starts in Antenna Check on 20m", U.view == V_CHECK && dt_band == 5);
  tap_key("MENU"); expect_view(V_MENU, M_CHECK);
  tap_text("Calibrate"); expect_view(V_CAL_SETUP, 0);
  expect("with a band in use there is a fifth row, This band only", M.n_items == 5 && says("This band only"));
  shot("cal_setup_with_band");
  tap_text("VHF / UHF"); expect_view(V_CAL_STEP, -1);
  expect("45 to 475 MHz", frequency0 == 45000000 && frequency1 == 475000000 && says("CALIBRATE \x80 VHF/UHF"));
  attach(DEV_OPEN); tap_key("MEASURE");
  expect("OPEN taken: step 2", U.cal_step == 1 && !U.cal_warn);
  attach(DEV_LOAD); tap_key("MEASURE");
  expect("a LOAD at the SHORT step: That reads like a LOAD", U.cal_step == 1 && U.cal_warn == 3 && says("That reads like a LOAD") &&
         says("Step 2 needs the SHORT. Check the part on PORT 1 and measure again.") && says("check part"));
  expect("the keys are BACK, IGNORE and MEASURE AGAIN", says("BACK") && says("IGNORE") && says("MEASURE AGAIN"));
  shot("cal_wrong_part_load");
  attach(DEV_SHORT); tap_key("MEASURE AGAIN");
  expect("with the SHORT on: step 3", U.cal_step == 2 && !U.cal_warn);
  attach(DEV_OPEN); tap_key("MEASURE");
  expect("the OPEN again at the LOAD step: That reads like an OPEN", U.cal_step == 2 && U.cal_warn == 1 && says("That reads like an OPEN") && says("Step 3 needs the LOAD"));
  shot("cal_wrong_part_open");
  attach(DEV_LOAD); hold_right();                     // with a warning up, the jog's select measures again
  expect_view(V_CAL_DONE, -1);
  expect("saved as VHF/UHF in the second slot", says("SAVED AS VHF/UHF") && get_properties(1) && get_properties(1)->_cal_frequency1 == 475000000);
  shot("cal_done_vhf");
  tap_key("ANTENNA CHECK"); expect_view(V_CHECK, -1);

  section("8. Antenna Check on 2m", SAVED_KEPT);
  expect("it starts in Antenna Check, still on 20m", U.view == V_CHECK && dt_band == 5);
  tap_key("BAND"); expect_view(V_GROUPS, -1);
  tap_text("VHF / UHF"); expect_view(V_BANDS, -1);
  expect("2m is covered, 23cm is not yet", item(1, "2m", "VHF/UHF") && item(5, "23cm", "NO CAL"));
  shot("bands_vhf");
  antenna(146.0e6, 25, 40);
  tap_text("2m"); expect_view(V_CHECK, -1);
  idle(1);
  expect("2m: sweep 142 to 150 MHz", dt_band == 11 && frequency0 == 142000000 && frequency1 == 150000000);
  check_reading("2m", 146.0e6, 1.25);
  shot("check_2m");
}

static void t_calibrate_lora(void)
{
  section("9. A band with no calibration, and an OPEN step done with the LOAD", SAVED_KEPT);
  expect("it starts in Antenna Check on 2m", U.view == V_CHECK && dt_band == 11);
  tap_key("BAND"); tap_text("LoRa / ISM"); expect_view(V_BANDS, -1);
  tap_text("LoRa 915");
  expect("LoRa 915 has no calibration: it goes to Calibrate with LoRa / 33cm picked", U.view == V_CAL_SETUP && U.sel == 2 && dt_band == 18 && says("This band only"));
  shot("cal_setup_lora");
  attach(DEV_LOAD);
  hold_right(); expect_view(V_CAL_STEP, -1);
  hold_right();
  expect("the OPEN step cannot be judged alone: step 2", U.cal_step == 1 && !U.cal_warn);
  attach(DEV_SHORT); hold_right();
  expect("the SHORT step shows it: OPEN read like a LOAD, with a REDO OPEN key", U.cal_warn == 4 && says("OPEN read like a LOAD") && says("REDO OPEN") && says("IGNORE"));
  shot("cal_open_was_load");
  attach(DEV_OPEN); hold_right();
  expect("select goes back to step 1 without measuring", U.view == V_CAL_STEP && U.cal_step == 0 && !U.cal_warn && !U.cal_done);
  hold_right();
  attach(DEV_SHORT); hold_right();
  attach(DEV_LOAD); hold_right();
  expect_view(V_CAL_DONE, -1);
  expect("saved as LoRa/33cm in the third slot, 800 to 1000 MHz", says("SAVED AS LoRa/33cm") && get_properties(2) && get_properties(2)->_cal_frequency0 == 800000000);
  shot("cal_done_lora");
  antenna(915e6, 20, 55);
  hold_right(); expect_view(V_CHECK, -1);
  idle(1);
  expect("LoRa 915: sweep 889 to 941 MHz", dt_band == 18 && frequency0 == 889000000 && frequency1 == 941000000);
  check_reading("LoRa 915", 915e6, 1.10);
  shot("check_lora915");
}

static void t_check_2g4(void)
{
  section("10. 1 to 3 GHz, and the 2.4 GHz band", SAVED_KEPT);
  expect("it starts in Antenna Check on LoRa 915", U.view == V_CHECK && dt_band == 18);
  hold_left(); expect_view(V_MENU, M_CHECK);
  click_left(); click_left(); click_left(); expect_view(V_MENU, M_CAL);
  hold_right(); expect_view(V_CAL_SETUP, 0);
  click_right(); click_right(); click_right(); expect_view(V_CAL_SETUP, 3);
  calibrate_by_jog();
  expect_view(V_CAL_DONE, -1);
  expect("saved as 1-3 GHz in the fourth slot; ready bands 23cm to 2.4 GHz",
         says("SAVED AS 1-3 GHz") && says("1000.00 MHz \x83 3000.00 MHz") && says("23cm \x83 2.4 GHz") && get_properties(3) && get_properties(3)->_cal_frequency1 == 3000000000u);
  shot("cal_done_1_3ghz");
  tap_key("MENU"); expect_view(V_MENU, M_CHECK);
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  tap_key("BAND");
  tap_text("Other services"); expect_view(V_BANDS, -1);
  expect("eight bands, the last one 2.4 GHz on the 1-3 GHz calibration", M.n_items == 8 && item(7, "2.4 GHz", "1-3 GHz"));
  shot("bands_services");
  antenna(2440e6, 12, 75);
  tap_text("2.4 GHz"); expect_view(V_CHECK, -1);
  expect("2.4 GHz: sweep 2350 to 2550 MHz, target 2450", dt_band == 26 && frequency0 == 2350000000u && frequency1 == 2550000000u && dt_target_freq == 2450000000u);
  uint64_t t0 = sim.us;
  idle(1);
  note("one sweep of 2.4 GHz: %.2f s", (sim.us - t0) / 1e6);
  expect("a 201-point sweep at two captures and its redraw take 5.3 s", about(sim.us - t0, 201 * 2 * 0.0123 + 0.31));
  check_reading("2.4 GHz", 2440e6, 1.50);
  expect("the status bar names the band and the screen has no MODE for it", says("2.4 GHz") && dt_mode == DT_MODE_BAND);
  shot("check_2g4");
  tap_key(DT_KEY_DOWN);
  expect("the down arrow steps to the next service below: ADS-B 1090", dt_band == 25 && frequency0 == 1070000000);
  expect("until that band's first sweep is in, the screen says Sweeping... and gives no figures", says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - "));
  tap_key(DT_KEY_UP);
  expect("the up arrow comes back to 2.4 GHz", dt_band == 26);
  off_on();
  expect("after off and on: all four calibrations are there and it starts on 2.4 GHz",
         get_properties(0) && get_properties(1) && get_properties(2) && get_properties(3) && !get_properties(4) && U.view == V_CHECK && dt_band == 26);
  idle(1);
  check_reading("2.4 GHz after off and on", 2440e6, 1.50);
}

static void t_charts_scan_saved(void)
{
  section("11. Charts", SAVED_KEPT);
  antenna(2440e6, 12, 75);
  expect("it starts in Antenna Check on 2.4 GHz", U.view == V_CHECK && dt_band == 26);
  idle(1);
  tap_key("MENU");
  sim.latch_arm = LATCH_FRAME;
  tap_text("SWR Chart"); expect_view(V_CHART, -1);
  expect("the chart's first frame says Sweeping...", kept_says("SWR CHART") && kept_says("MARKER Sweeping..."));
  shot_latch("chart_first_frame");
  idle(1);
  expect("the SWR chart puts its marker on the dip, 2440 MHz", U.chart == DT_CHART_SWR && fabs(M.mk_f - 2440e6) <= 2e6);
  shot("chart_swr");
  hold_right();
  expect("select shows the Smith chart", U.view == V_CHART && U.chart == DT_CHART_SMITH && says("SMITH CHART"));
  shot("chart_smith");
  tap_key("CHART");
  expect("the CHART key shows R + jX", U.chart == DT_CHART_RX);
  shot("chart_rx");
  int mk = U.mk;
  click_right();
  expect("a click right moves the marker one step up", U.mk == mk + 1 && U.mk_set);
  // The calibration parts, and nothing, on each chart. With the OPEN on, R and X at the marker run
  // to tens or hundreds of thousands of ohms.
  static const char *const with_shot[3] = {"chart_rx_open", "chart_swr_short", "chart_smith_nothing"};
  int open_line = 0;
  for (int c = 0; c < 3; c++) {
    open_line = chart_with(DEV_OPEN, "the OPEN"); if (c == 0) shot(with_shot[c]);
    chart_with(DEV_SHORT, "the SHORT");           if (c == 1) shot(with_shot[c]);
    chart_with(DEV_NOTHING, "nothing");           if (c == 2) shot(with_shot[c]);
    tap_key("CHART");
  }
  expect("three presses of CHART come round to R + jX again", U.view == V_CHART && U.chart == DT_CHART_RX);
  // build_chart() in dt_screens.c once had room for 23 characters in that line and wrote past them.
  // How long the OPEN's line is, the noise decides: its figures are 100 ohms divided by what the
  // noise left of a perfect reflection. So, for a line of a known length, something no kit holds:
  // a part made to read 300000 + j300000 ohm on this unit with the calibration it has, and no noise.
  note("with the OPEN on, the line was %.0f characters long: by the noise, it can be 23 or less", open_line);
  sim.dev_r = sim.dev_x = 300000;
  sim.noise_off = 1;
  int line = chart_with(DEV_READS_AS, "a part made to read 300000 + j300000 ohm");
  sim.noise_off = 0;
  expect("that line is 24 characters long, one more than there once was room for", line == 24);
  antenna(2440e6, 12, 75);
  hold_left(); expect_view(V_MENU, M_SWR);

  section("12. Multi-band Scan", SAVED_KEPT);
  // One sweep first, with the 2.4 GHz antenna of section 11 still on: that band's result is on the screen
  idle(1);
  expect("it starts in Antenna Check on 2.4 GHz", U.view == V_CHECK && dt_band == 26 && U.have);
  check_reading("2.4 GHz", 2440e6, 1.50);
  antenna(14.2e6, 20, 60);
  tap_key("MENU"); expect_view(V_MENU, M_CHECK);
  tap_text("Multi-band Scan"); expect_view(V_MULTI, -1);
  note("the HF scan held the unit for %.1f s", (sim.us - sim.seen_from) / 1e6);
  expect("ten HF bands scanned, 20m best at 1.20 near 14.200, 40m HIGH", U.multi_n == 10 && U.multi_state[9] == 1 &&
         fabs(U.multi_swr[5] - 1.20) < 0.03 && says("1.20 \x80 14.") && item(3, "40m", "HIGH"));
  shot("multi_hf");
  sim.latch_arm = LATCH_FRAME;
  tap_text("20m"); expect_view(V_CHECK, -1);
  expect("tapping the 20m row opens it in Antenna Check", dt_band == 5);
  // (Until V0.2 that frame showed 2.4 GHz's result, the one that was on the screen before the scan, under the name 20m)
  expect("whose first frame says Sweeping... and gives no figures: neither 2.4 GHz's result nor the scan's readings are 20m's",
         kept_says("20m") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - "));
  sim.latch_have = 0;
  idle(1);

  section("13. Saved results", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, the band opened from the scan", U.view == V_CHECK && dt_band == 5);
  idle(1);
  tap_key("SAVE"); expect_view(V_SAVED, 0);
  expect("one result saved, in the results sector", dt_saved_count() == 1 && !flash_blank(RESULTS_ADDR, sizeof(dt_saved_t)) && says("#1  20m") && says("1.20 \x80 14."));
  shot("saved_list");
  antenna(14.1e6, 20, 70);
  tap_key("COMPARE"); expect_view(V_CHECK, -1);
  idle(1);
  expect("COMPARE lays the saved curve under the live one", U.cmp_seq == 1 && says("COMPARE #1") && says("was 1.20 \x80 14.") && M.ref_curve);
  shot("check_compare");
  tap_key("CLEAR");
  expect("CLEAR takes it off again", !U.cmp_seq && U.view == V_CHECK);
  antenna(14.2e6, 20, 60);
  tap_key("MENU"); tap_text("Saved Results"); expect_view(V_SAVED, 0);
  tap_key("DELETE");
  expect("DELETE asks first: the key turns to DELETE?", U.del_armed && dt_saved_count() == 1 && says("DELETE?"));
  tap_key("DELETE?");
  expect("the second press deletes it", dt_saved_count() == 0 && !says("#1"));
  shot("saved_none");
  tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  // Three results, and the one in the middle deleted: the other two stay, each as it was saved
  static const float at[3] = {14.05e6f, 14.2e6f, 14.3e6f};
  for (int i = 0; i < 3; i++) {
    antenna(at[i], 20, 50 + 10 * i);
    idle(2);
    tap_key("SAVE"); expect_view(V_SAVED, i);
    tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  }
  tap_key("MENU"); tap_text("Saved Results"); expect_view(V_SAVED, 2);
  dt_saved_t was[3];
  memcpy(was, DT_SAVED_AREA, sizeof was);
  expect("three results saved, #1 to #3, no two alike",
         dt_saved_count() == 3 && says("#1  20m") && says("#2  20m") && says("#3  20m") && was[0].f_dip != was[1].f_dip && was[1].f_dip != was[2].f_dip);
  click_left(); expect_view(V_SAVED, 1);
  tap_key("DELETE"); tap_key("DELETE?");
  expect("the one in the middle deleted: #1 and #3 are left, each as it was saved, and the highlight is on #3",
         dt_saved_count() == 2 && !memcmp(&DT_SAVED_AREA[0], &was[0], sizeof was[0]) && !memcmp(&DT_SAVED_AREA[1], &was[2], sizeof was[0]) &&
         says("#1  20m") && says("#3  20m") && !says("#2") && U.sel == 1 && !U.del_armed);
  tap_key("DELETE"); tap_key("DELETE?"); tap_key("DELETE"); tap_key("DELETE?");
  expect("the two deleted one at a time: none is left", dt_saved_count() == 0);
  antenna(14.2e6, 20, 60);
  tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);
}

static void t_tune(void)
{
  section("14. Tune Mode", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect_view(V_CHECK, -1);
  idle(1);
  tap_key("MENU"); tap_text("Tune Mode"); expect_view(V_TUNE, -1);
  // The bottom of the dip is flat and the noise picks the point: 14.190 or 14.200 MHz
  freq_t opened = U.tune_f;
  char b[24];
  dt_fmt_freq(b, opened);
  note("it opened on %.3f MHz", opened / 1e6);
  expect("it opens on the dip, 14.2 MHz to the nearest 10 kHz step, with a 10 kHz step",
         opened % 10000 == 0 && opened >= 14190000 && opened <= 14210000 && dt_tune_steps[U.tune_step] == 10000 && U.tune_cal == 0);
  uint64_t t0 = sim.us;
  idle(1);
  note("one Tune Mode reading and its redraw: %.2f s", (sim.us - t0) / 1e6);
  expect("SWR 1.20 there, and the screen gives the frequency", U.tune_have && fabs(U.tune_swr - 1.20) < 0.03 && shown(b) == 1);
  shot("tune_20m");
  // A reading here is 21 points (0.26 s) and each is followed by a full redraw (0.31 s with this
  // file's figure): the jog and the panel go unread for more than half the time
  press(LV_KEY_RIGHT, T_FIRM);
  expect("a click right of 0.4 s moves up one step", U.tune_f == opened + 10000);
  hold_right();
  expect("select picks the next step size, 100 kHz", dt_tune_steps[U.tune_step] == 100000);
  // Ordinary clicks of 0.12 s that begin and end inside a redraw never arrive
  freq_t f0 = U.tune_f;
  for (int i = 0; i < 12; i++) jog_at(T_GAP + i * 650, LV_KEY_RIGHT, T_CLICK);
  run();
  int arrived = (int)((U.tune_f - f0) / 100000);
  note("of 12 clicks 0.65 s apart, %.0f moved the frequency", arrived);
  expect("some of 12 steady clicks in Tune Mode are lost (9 arrive, with this file's redraw time)", arrived == 9);
  tap_key("FREQ"); expect_view(V_KEYPAD, -1);
  tap_text("1"); tap_text("4"); tap_text("6");
  shot("keypad_frequency");
  tap_key("MHz");
  expect("146 MHz typed: Tune Mode moves there, on the VHF/UHF calibration", U.view == V_TUNE && U.tune_f == 146000000 && U.tune_cal == 1);
  tap_key("FREQ");
  tap_text("3"); tap_text("5"); tap_text("0"); tap_text("0"); tap_key("MHz");
  expect("3500 MHz is refused: Too high for this unit", U.view == V_KEYPAD && says("Too high for this unit"));
  tap_key("BACK"); expect_view(V_TUNE, -1);
  // The unit begins at 50 kHz (FREQUENCY_MIN): below that it would measure at 50 kHz, and the
  // reading must not be shown under the frequency typed
  static const char *const low[] = {"20", "49", "10"};
  for (unsigned i = 0; i < sizeof low / sizeof low[0]; i++) {
    char b[120];
    tap_key("FREQ");
    tap_text((char[]){low[i][0], 0}); tap_text((char[]){low[i][1], 0}); tap_key("kHz");
    snprintf(b, sizeof b, "%s kHz is refused: Too low: 50 kHz or more. Tune Mode stays at 146 MHz", low[i]);
    expect(b, U.view == V_KEYPAD && says("Too low: 50 kHz or more") && U.tune_f == 146000000 && !sim.txt_bad);
    tap_key("BACK"); expect_view(V_TUNE, -1);
  }
  tap_key("FREQ");
  tap_text("5"); tap_text("0"); tap_key("kHz");
  idle(1);
  expect("50 kHz is taken: Tune Mode measures at 50 kHz", U.view == V_TUNE && U.tune_f == 50000 && frequency0 == 50000 && frequency1 == 50000 && sim.last_hz == 50000);
  tap_key("FREQ");
  tap_text("1"); tap_text("4"); tap_text("6"); tap_key("MHz");
  expect("and back to 146 MHz", U.view == V_TUNE && U.tune_f == 146000000);
  hold_left(); expect_view(V_MENU, M_TUNE);
  // Tune Mode's readings are all of one frequency: they are no result for the band. Straight from
  // there to Antenna Check, by two taps, there is no time for a sweep of the band in between
  tap_text("Tune Mode"); expect_view(V_TUNE, -1);
  idle(1);
  tap_key("MENU");
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("from Tune Mode straight to Antenna Check on 20m: the first frame says Sweeping..., and shows nothing made of Tune Mode's readings",
         dt_band == 5 && kept_says("20m") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - "));
  sim.latch_have = 0;
  idle(1);
  check_reading("20m after Tune Mode", 14.2e6, 1.20);

  // A click that begins at the very moment a reading is complete: the frequency moves before that
  // reading is taken in, and it is not the new frequency's. (dipstick_poll() takes a sweep in only
  // if it is still of the band, or frequency, in use after the press that followed it.)
  tap_key("MENU"); tap_text("Tune Mode"); expect_view(V_TUNE, -1);
  hold_right();
  idle(2);
  freq_t on_dip = U.tune_f;
  expect("Tune Mode on the dip again, step 100 kHz: SWR 1.20, and the best seen is 1.20", dt_tune_steps[U.tune_step] == 100000 && U.tune_have &&
         fabs(U.tune_swr - 1.20) < 0.03 && fabs(U.tune_best - 1.20) < 0.03 && says("best 1.2"));
  sim.end_click = sweep_points;
  idle(1);
  expect("a click right that begins just as a reading is complete moves the frequency up 100 kHz", U.tune_f == on_dip + 100000 && !sim.end_click && !sim.keys);
  expect("and the reading that was complete, of the frequency before, is not shown for the new one: Measuring...", !U.tune_have && says("SWR Measuring..."));
  idle(1);
  note("100 kHz above the dip the SWR reads %.2f", U.tune_swr);
  expect("the best seen there is that frequency's own SWR, about 1.4, not the 1.20 of the dip", U.tune_have && U.tune_swr > 1.3 && U.tune_best == U.tune_swr && !says("best 1.2"));
  hold_left(); expect_view(V_MENU, M_TUNE);
}

static void t_settings(void)
{
  section("15. Settings", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  int words = sim.flash_words;
  hold_right();
  expect("select on Theme: the next theme, NIGHT, saved at once", DT_THEME_IDX == 1 && item(S_THEME, "Theme", "NIGHT") && shown("NIGHT") == 1 && sim.flash_words > words &&
         (((const config_t *)CONFIG_ADDR)->_reserved[0] & 15) == 1);
  shot("settings_night");
  for (int i = 0; i < 4; i++) tap_key("CHANGE");
  expect("four more and it is back on the first, DT", DT_THEME_IDX == 0 && item(S_THEME, "Theme", "DT") && shown("DT") == 2);   // and the logo

  // Screen. (Until V0.2 the two values were the V2_2 port's, where the other way up is the normal one.)
  expect("the picture as first switched on is listed as Normal", !(DT_CFG_FLAGS & DT_FLAG_ROT_ALT) && !sim.rot_alt && item(S_SCREEN, "Screen", "Normal"));
  expect("Touch calibration is listed with what it asks for: 3 crosses", item(S_TOUCH, "Touch calibration", "3 crosses") && !says("landscape"));
  tap_text("Screen");
  expect("Screen turns the picture half a turn and saves that; the row now says Flipped",
         sim.rot_alt == 1 && item(S_SCREEN, "Screen", "Flipped") && (((const config_t *)CONFIG_ADDR)->_reserved[1] & DT_FLAG_ROT_ALT));
  shot("settings_turned");
  expect_view(V_SETTINGS, S_SCREEN);
  click_right();
  expect("turned, a click right moves the highlight up", U.sel == S_SCREEN - 1);
  click_left();
  expect("and a click left moves it down", U.sel == S_SCREEN);
  // The holds change places as the clicks do: select is the hold towards the right of the picture,
  // which is now the jog's left. (Until V0.2 the holds stayed where they were. More in section 34.)
  hold_left();
  expect("turned, holding left is select: the picture turns back", U.view == V_SETTINGS && sim.rot_alt == 0);
  hold_right();
  expect("upright, holding right is select: and round again", U.view == V_SETTINGS && sim.rot_alt == 1);
  tap_text("About"); expect_view(V_ABOUT, -1);      // touch follows the turned picture
  tap_key("BACK"); expect_view(V_SETTINGS, S_ABOUT);
  off_on();
  expect("after off and on the picture is turned as it was left", sim.rot_alt == 1 && U.view == V_CHECK);
  // The setting is read before the power-on screen is drawn. (Until V0.2 it was read after: to
  // someone who keeps the unit the other way up, that screen was upside down for as long as it showed.)
  note("the power-on screen stood for %.2f s before the first frame began to cover it", (sim.latch_us - sim.lvt_us) / 1e6);
  expect("and so was the power-on screen", port_said("DipStick") && sim.lvt_rot == 1);
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  tap_text("Screen");
  expect("turned back to how it started", sim.rot_alt == 0 && !(DT_CFG_FLAGS & DT_FLAG_ROT_ALT));

  tap_text("Jog direction");
  expect("Jog direction: Reversed", (DT_CFG_FLAGS & DT_FLAG_JOG_REV) && says("Reversed"));
  click_right();
  expect("reversed, a click right moves the highlight up", U.sel == S_JOG - 1);
  click_left();
  tap_text("Jog direction");
  expect("and Normal again", !(DT_CFG_FLAGS & DT_FLAG_JOG_REV));

  tap_text("ITU region");
  expect("ITU region steps from Region 2 to Region 3", dt_itu == DT_ITU_R3 && says("Region 3"));
  tap_text("ITU region");
  expect("then Region 1, where 40m ends at 7.2 MHz", dt_itu == DT_ITU_R1 && dt_band_hi(3) == 7200000);
  tap_text("ITU region");
  expect("then Region 2 again", dt_itu == DT_ITU_R2 && dt_band_hi(3) == 7300000);

  // Two whole sweeps of 20m go by behind the Settings screen: Antenna Check has a result, against 50 ohm
  idle(2);
  expect("left on Settings for two sweeps, 20m has its result against 50 ohm: best SWR 1.20", U.have && fabs(U.res.swr - 1.20) < 0.03);
  tap_text("Reference");
  expect("Reference: 75 ohm, shown in the status bar", (DT_CFG_FLAGS & DT_FLAG_Z75) && says("75 \x7f"));
  shot("settings_75_ohm");
  resistor(75);
  tap_key("MENU");
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("Antenna Check's first frame after that says Sweeping... and gives no figures: the result it had was worked out for 50 ohm",
         kept_says("75 \x7f") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - "));
  sim.latch_have = 0;
  idle(1);
  expect("a 75 ohm resistor then reads SWR 1.00", fabs(U.res.swr - 1.0) < 0.02);
  shot("check_75_ohm");
  tap_key("MENU"); tap_text("Settings"); tap_text("Reference");
  expect("back on 50 ohm", !(DT_CFG_FLAGS & DT_FLAG_Z75));
  tap_key("MENU"); tap_text("Antenna Check"); idle(1);
  expect("where the same resistor reads 1.50", fabs(U.res.swr - 1.5) < 0.02);
  antenna(14.2e6, 20, 60);

  // Firmware update. Nothing in DipStick restarts the unit into its bootloader: the row opens a
  // page that tells how a file is sent. (Until V0.2 the row said "DFU mode", then "press again",
  // and its note that the screen would go dark; the second press did nothing.)
  tap_key("MENU"); tap_text("Settings");
  expect("the Firmware update row says: from a computer", item(S_DFU, "Firmware update", "from a computer") && !says("DFU mode"));
  for (int i = 0; i < S_COUNT && U.sel != S_DFU; i++) click_right();
  expect("with the highlight on it, the note under the list says where a file comes from and what CHANGE does",
         U.view == V_SETTINGS && U.sel == S_DFU && says("A firmware file is sent from a computer over USB, not from this screen. CHANGE shows the steps."));
  shot("settings_firmware_update");
  tap_text("Firmware update"); expect_view(V_HELP, -1);
  expect("a tap on the row opens a page that tells how: off, on with the jog pushed straight in, let go when the port shows, then lv_flash.py check and flash",
         says("FIRMWARE UPDATE") && says("A firmware file is sent from a computer over USB.") && says("1. Switch the unit off.") &&
         says("2. Switch it on with the jog pushed straight in, not to a side. The screen stays blank. Let go as soon as the computer shows the unit's port.") &&
         says("3. On the computer, run lv_flash.py check on the file, then lv_flash.py flash. The unit restarts by itself: keep off the jog until the menu shows.") &&
         says("The README of this port has every step."));
  expect("all of the page shows, above its BACK key", !dt_help_clipped && !sim.txt_bad && says("BACK"));
  shot("firmware_update_page");
  tap_key("BACK"); expect_view(V_SETTINGS, S_DFU);
  tap_key("CHANGE"); expect_view(V_HELP, -1);         // the CHANGE key and the jog's select open it too
  hold_right(); expect_view(V_SETTINGS, S_DFU);       // and select leaves it, as on every help page
  hold_right(); expect_view(V_HELP, -1);
  hold_left(); expect_view(V_SETTINGS, S_DFU);
  expect("through all of that nothing restarted the unit, and nothing asks to be pressed again", sim.powered && sim.bootloader == 0 && !U.dfu_armed && !says("press again"));
}

// Three touches of 0.5 s on the crosses of Settings > Touch calibration, where they show on the picture
static void touch_three_crosses(int after_ms)
{
  touch_at(after_ms, 40, 60, 500);
  touch_at(after_ms + 1500, 280, 60, 500);
  touch_at(after_ms + 3000, 40, 420, 500);
}
// How far, in pixels, taps land from where they were made (three places between the list and
// the keys, where a tap does nothing)
static int touch_miss(void)
{
  static const int at[3][2] = {{60, 372}, {160, 385}, {260, 398}};
  int worst = 0;
  for (int i = 0; i < 3; i++) {
    int x, y;
    tap(at[i][0], at[i][1]);
    touch_landed(&x, &y);
    if (abs(x - at[i][0]) > worst) worst = abs(x - at[i][0]);
    if (abs(y - at[i][1]) > worst) worst = abs(y - at[i][1]);
  }
  return worst;
}

static void t_touch_cal(void)
{
  section("16. Touch calibration", SAVED_KEPT);
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  expect("with the touch map the port starts with, taps land within 1 pixel", touch_miss() <= 1);
  for (int i = 0; i < S_COUNT && U.sel != S_TOUCH; i++) click_left();
  expect_view(V_SETTINGS, S_TOUCH);
  // Started with the jog, then left with a jog click: nothing changes
  float ax = config.touch_ax, by = config.touch_by;
  sim.latch_arm = LATCH_TIME; sim.latch_t = sim.us + 2500 * MS;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  jog_at(4000, LV_KEY_LEFT, T_CLICK);
  run();
  expect("it asks for the centre of each yellow cross", port_said("Touch calibration") && port_said("Touch the centre of each yellow cross"));
  shot_latch("touch_calibration");
  expect("a jog click leaves the touch map as it was", U.view == V_SETTINGS && config.touch_ax == ax && config.touch_by == by);

  // A unit whose panel reads differently from AetherVNA's bench unit
  sim.touch_gain[0] = 0.97; sim.touch_off[0] = 200; sim.touch_gain[1] = 1.03; sim.touch_off[1] = -230;
  int miss = touch_miss();
  note("on a panel that reads differently, taps land up to %.0f pixels off", miss);
  expect("on such a panel taps land more than 15 pixels off", miss > 15);
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_three_crosses(2500);
  run();
  expect("after touching the three crosses the map is new and saved", U.view == V_SETTINGS && config.touch_ax != ax &&
         ((const config_t *)CONFIG_ADDR)->touch_ax == config.touch_ax);
  miss = touch_miss();
  expect("and taps land within 2 pixels", miss <= 2);
  off_on();
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  expect("the same after off and on", touch_miss() <= 2);
  // Once more with the picture turned, started by a tap on the row this time
  tap_text("Screen");
  int x, y;
  find_text("Touch calibration", 0, &x, &y);
  touch_at(T_GAP, x, y, T_TAP);
  touch_three_crosses(2500);
  run();
  expect("calibrated again with the picture turned: taps within 2 pixels", sim.rot_alt == 1 && U.view == V_SETTINGS && touch_miss() <= 2);
  tap_text("Screen");
  expect("and still within 2 pixels with the picture turned back", sim.rot_alt == 0 && touch_miss() <= 2);
}

// How many pixels of exactly this colour the picture has in rows y0 to y1 - 1
static int pixels_of(dt_color_t c, int y0, int y1)
{
  int n = 0;
  for (int y = y0; y < y1; y++) for (int x = 0; x < LV_W; x++) n += sim.fb[y][x] == c;
  return n;
}

static void t_about(void)
{
  section("17. About", SAVED_KEPT);
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, 0);
  tap_text("About"); expect_view(V_ABOUT, -1);
  expect("About shows DT-1.16 and LiteVNA 64 port with the build's name", says("DT-1.16 \x80 LiteVNA 64 port " DT_BUILD) && says("DipStick"));
  // Which build exactly: what lv_flash.py says of a file ("About must show build ..."), so that a
  // person can see on the unit that the file just sent is the one running
  expect("and under it which build exactly: the word build and the build id, on the panel", says("build " DT_BUILD_ID) && !sim.txt_bad);
  int build_y = 0, rule_y = 0;
  for (int i = 0; i < sim.n_txt; i++) {
    if (!strncmp(sim.txt[i].s, "build ", 6)) build_y = sim.txt[i].y;
    if (!strncmp(sim.txt[i].s, "Free and open source", 20)) rule_y = sim.txt[i].y;
  }
  expect("(that line lies above the rule and the credits)", build_y > 0 && build_y + dt_font_small.height <= rule_y);
  // (Until V0.2 the credits were the V2_2 port's: "runs on the NanoVNA V2 firmware (nanovna-v2)")
  expect("its credits name what this port runs on, AetherVNA's hardware layer, and DipStick's own roots and licence",
         says("Free and open source (GPL). This port runs on AetherVNA's hardware layer (the AetherSDR project); "
              "DipStick was built on NanoVNA-D by DiSlord, from the original NanoVNA by edy555.") && !says("nanovna-v2"));
  expect("and the fonts and the presets", says("Text: Atkinson Hyperlegible, Braille Institute (SIL OFL). Presets: ideas from NanoAnalyzer by pcpackrat."));
  shot("about");
  // The credits are the only thing drawn in their colour between the rule and the line "Text: ..."
  int text_y = 0;
  for (int i = 0; i < sim.n_txt; i++) if (!strncmp(sim.txt[i].s, "Text: Atkinson", 14)) text_y = sim.txt[i].y;
  dt_color_t credits = dt_themes[DT_THEME_IDX].para;
  expect("(the credits are on the picture, above the line that begins Text:)", text_y > 124 && pixels_of(credits, 124, text_y) > 500);
  for (int i = 0; i < 5; i++) tap(160, 300);
  expect("five taps on the page bring up DUDE APPROVED", says("DUDE APPROVED"));
  expect("and the stamp covers the credits whole: nothing of them shows under it", pixels_of(credits, 124, text_y) == 0);
  shot("about_approved");
  hold_right(); expect_view(V_SETTINGS, S_ABOUT);     // select leaves the page too
  hold_right(); expect_view(V_ABOUT, -1);
  hold_left(); expect_view(V_SETTINGS, S_ABOUT);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
}

static void t_start_faults(void)
{
  section("18. Start-up with something wrong", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  sim.init_result = LV_NO_CLOCK;
  long caps0 = sim.captures, calls0 = sim.flash_calls;
  off_on();
  expect("no reference clock: it says so and stops", port_said("No reference clock") && port_said("DipStick cannot measure without it.") && !U.active);
  // (Until V0.2 it told how to go back to the stock firmware, which did not start on the one unit tried)
  expect("the same screen says that switching off and on is safe, and what to do if it comes back",
         port_said("DipStick has stopped. It is safe to switch") && port_said("off and on again.") &&
         port_said("If this comes back every time, send the") && port_said("firmware file again: the README says how.") && sim.n_lvt == 6);
  expect("it says nothing of the stock firmware or of holding the jog, and all of it is on the panel",
         !port_said("stock") && !port_said("jog") && !port_said("pressed") && sim.lcd_bad == 0);
  expect("the signal source was never switched on, nothing was read from PORT 1 and nothing in flash was touched",
         sim.captures == caps0 && sim.flash_calls == calls0 && sim.bootloader == 0 && sim.powered);
  shot("stop_no_clock");
  uint64_t blit = sim.last_blit_us, pic = golden_hash(sim.fb, sizeof sim.fb);
  long caps = sim.captures;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD); touch_at(2000, 160, 240, T_TAP);
  jog_at(3000, LV_KEY_LEFT, T_HOLD); jog_at(5000, LV_KEY_RIGHT, 4000); run();
  expect("stopped: nothing measures, nothing is drawn, jog and touch do nothing, and nothing restarts",
         sim.captures == caps && sim.last_blit_us == blit && !U.active && golden_hash(sim.fb, sizeof sim.fb) == pic &&
         sim.flash_calls == calls0 && sim.bootloader == 0 && sim.powered);

  sim.init_result = LV_NO_SYNTH;
  power_on();
  uint64_t t0 = sim.us;
  poll();
  expect("signal source silent: a warning under the power-on screen for 3 s, then the menu all the same",
         strstr(sim.lvt[2], "Signal source does not answer") && sim.us - t0 > 3000 * MS && U.view == V_CHECK);
  shot_latch("power_on_no_signal_source");
  sim.init_result = 0;

  // Plugged into a computer as it starts: dipstick_poll() lets the computer set up USB first, for
  // 3 s at most, counted from its first call whatever the millisecond count reads then. AetherVNA
  // starts that count as its main loop begins, so on the unit the first call comes at 0 ms; the
  // other counts here, two of them just before the 32-bit count wraps round, show that the wait
  // does not depend on it. (Until V0.2 the time of the first call was kept as `now | 1`, with 0
  // for "not noted yet": at an even count that is 1 ms in the future, the difference wrapped round
  // to a huge number, and the unit did not wait at all.)
  static const uint64_t first_ms[] = {0, 2, 777, 4294966796ull, 4294967295ull, 1};
  for (unsigned i = 0; i < sizeof first_ms / sizeof first_ms[0]; i++) {
    static const int busy_ms[3] = {0, 1200, 60000};   // no computer; one that takes 1.2 s; one that never finishes
    uint64_t at = first_ms[i] * MS, took[3];
    char b[240];
    for (int k = 0; k < 3; k++) {
      power_on();
      sim.us = at;
      sim.usb_busy_from = at; sim.usb_busy_until = at + busy_ms[k] * MS;
      while (sim.powered && !U.active && sim.us < at + 10000 * MS) poll();
      took[k] = U.active ? sim.lvt_us - at : 0;
    }
    snprintf(b, sizeof b, "first call at %llu ms: the screen starts %.2f s later with no computer, %.2f s with one busy on USB for 1.2 s, "
             "and %.2f s, the 3 s limit, with one that never finishes", (unsigned long long)first_ms[i], took[0] / 1e6, took[1] / 1e6, took[2] / 1e6);
    expect(b, took[0] > 0 && took[0] < 400 * MS && took[1] > 1200 * MS && took[1] < 1700 * MS && took[2] > 3000 * MS && took[2] < 3500 * MS);
  }
  sim.usb_busy_from = sim.usb_busy_until = 0;

  // The same computer, plugged in while the unit is running
  expect_view(V_CHECK, -1);
  idle(1);
  long r0 = sim.readings;
  t0 = sim.us; blit = sim.last_blit_us;
  sim.busy_readings = 0;
  sim.usb_busy_from = sim.us; sim.usb_busy_until = sim.us + 1200 * MS;
  while (sim.powered && lv_usb_busy()) poll();
  expect("between sweeps: for the 1.2 s the computer takes, no reading and nothing drawn",
         sim.readings == r0 && sim.last_blit_us == blit && sim.us - t0 >= 1200 * MS && sim.us - t0 < 1201 * MS);
  idle(1);
  check_reading("20m, the sweep after that", 14.2e6, 1.20);
  r0 = sim.readings; t0 = sim.us;
  sim.usb_busy_from = sim.us + 1000 * MS; sim.usb_busy_until = sim.us + 2200 * MS;
  idle(1);
  note("a sweep of 20m with the computer busy for 1.2 s in the middle of it: %.2f s", (sim.us - t0) / 1e6);
  expect("in the middle of a sweep: the sweep waits, takes no reading meanwhile, and ends 1.2 s later than usual",
         sim.busy_readings == 0 && sim.readings - r0 == 201 && about(sim.us - t0, 201 * 0.0123 + 0.31 + 1.2));
  check_reading("20m, the sweep that waited", 14.2e6, 1.20);
  // No point waits for more than 3 s (sweep() in dipstick.c): AetherVNA gives a computer up after
  // 1.5 s. A link that reads busy for longer than that does not stop the sweeps for good.
  r0 = sim.readings; t0 = sim.us;
  sim.busy_readings = 0;
  sim.usb_busy_from = sim.us + 1000 * MS; sim.usb_busy_until = sim.us + 8000 * MS;
  idle(1);
  expect("busy for 7 s in the middle of a sweep: each point waits 3 s at most, so two readings are taken meanwhile, and the sweep ends 7 s later than usual",
         sim.busy_readings == 2 && sim.readings - r0 == 201 && about(sim.us - t0, 201 * 0.0123 + 0.31 + 7.0));
  check_reading("20m, that sweep", 14.2e6, 1.20);
  sim.usb_busy_from = sim.usb_busy_until = 0;
}

// The console's `erase`, run by the script itself between two turns of the main loop
static int console_erase(void) { sim.read_skip = 1; return dipstick_erase_all(); }

static void t_flash(void)
{
  section("19. This band only, and the calibration slots' place in flash", SAVED_KEPT);
  expect("on again after all that: Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  tap_key("MENU"); tap_text("Calibrate"); expect_view(V_CAL_SETUP, 0);
  tap_text("This band only"); expect_view(V_CAL_STEP, -1);
  expect("this band only: 13.825 to 14.525 MHz", frequency0 == 13825000 && frequency1 == 14525000 && says("CALIBRATE \x80 20m"));
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD); tap_key("MEASURE");
  expect_view(V_CAL_DONE, -1);
  expect("saved in the fifth and last slot", get_properties(4) && get_properties(4)->_cal_frequency0 == 13825000 && says("SAVED AS 20m"));
  shot("cal_done_band_only");
  antenna(14.2e6, 20, 60);
  tap_key("ANTENNA CHECK"); idle(1);
  expect("20m now uses it, on its own points", dt_band_cal_slot(5) == 4 && cal_frequency0 == 13825000);
  check_reading("20m on its own calibration", 14.2e6, 1.20);
  expect("everything written so far lies in 0x08050000 to 0x0805AFFF", sim.flash_lo == LV_FLASH_BASE && sim.flash_hi == LV_FLASH_BASE + STORE_SIZE &&
         sim.flash_hi == 0x0805B000u && flash_blank(LV_FLASH_BASE + STORE_SIZE, LV_FLASH_END - LV_FLASH_BASE - STORE_SIZE));

  section("20. Flash that fails, and power lost while saving", SAVED_KEPT);
  expect("it starts in Antenna Check on 20m, with that band's own calibration", U.view == V_CHECK && dt_band == 5 && dt_band_cal_slot(5) == 4);
  tap_key("MENU"); tap_text("Calibrate"); tap_text("HF all bands");
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD);
  sim.flash_fail = 1;                               // the erase before the save is refused by the chip
  tap_key("MEASURE"); expect_view(V_CAL_DONE, -1);
  expect("a save that fails is reported: Not saved", U.cal_save_bad && says("Not saved") && says("Measured, but flash didn't keep it"));
  // (Until V0.2 the paragraph under it was the H4's, about chips that report 128 KB of flash)
  expect("its explanation says what to do, and nothing about another unit's chip",
         says("The calibration works until you switch off, but it did not save. Try once more; if it fails again, please open an issue on GitHub.") && !says("H4"));
  shot("cal_not_saved");
  expect("the calibration saved before is still in the slot", get_properties(0) && get_properties(0)->_cal_frequency0 == 1500000);

  tap_key("REDO"); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD);
  sim.flash_cut = 2;                                // erase, then the power goes half-way through the write
  tap_key("MEASURE");
  expect("the power went during the write", !sim.powered && sim.halt_why == HALT_POWER_CUT);
  off_on();
  expect("on again: the HF slot reads as empty, the other four are whole", !get_properties(0) && get_properties(1) && get_properties(2) && get_properties(3) && get_properties(4));
  expect("it starts normally, on 20m with its own calibration", U.active && U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  tap_key("BAND"); tap_text("HF"); expect_view(V_BANDS, -1);
  expect("the other HF bands are back to NO CAL; 20m shows its own calibration as BAND ONLY",
         item(3, "40m", "NO CAL") && item(5, "20m", "BAND ONLY") && !says("SLOT"));
  shot("bands_hf_after_power_cut");
  expect("no flash rule was broken through any of it", sim.flash_bad == 0);
  tap_key("BACK"); tap_key("BACK"); expect_view(V_CHECK, -1);

  section("21. The console's capture and erase", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect_view(V_CHECK, -1);
  idle(1);
  uint64_t before = golden_hash(sim.fb, sizeof sim.fb);
  sim.capture_px = 0;
  dipstick_screenshot();
  expect("capture redraws the whole screen once with the copy switched on, and off again after",
         sim.capture_px == (long)LV_W * LV_H && !sim.capture && golden_hash(sim.fb, sizeof sim.fb) == before);
  // The console's `erase` clears DipStick's own 44 KB and the 88 KB set aside for the Antenna Guide
  // (board.h), and nothing else. Nothing writes to the guide's part yet, so it is filled here
  // behind the firmware's back, with the rest of the area above DipStick's own.
  const uint32_t own_end = LV_FLASH_BASE + STORE_SIZE;
  expect("the Antenna Guide's part: bank A at 0x08060000, bank B at 0x0806A000, state from 0x08074000 to 0x08075FFF",
         LV_GUIDE_BANK_A == 0x08060000u && LV_GUIDE_BANK_B == 0x0806A000u && LV_GUIDE_BANK_SIZE == 0xA000u &&
         LV_GUIDE_STATE == 0x08074000u && LV_GUIDE_END == 0x08076000u && LV_GUIDE_BASE == LV_GUIDE_BANK_A);
  sim_flash_writable(1);
  memset(SIM_FLASH + STORE_SIZE, 0xA5, LV_FLASH_END - own_end);
  sim_flash_writable(0);
  uint64_t held = golden_hash(SIM_FLASH, SIM_FLASH_SIZE);
  long sectors = sim.flash_sectors, calls = sim.flash_calls;
  // Not with the jog held: a fault in the middle of it would restart the chip into its ROM loader
  sim.keys = LV_KEY_LEFT;
  int done = console_erase();
  expect("erase with the jog held to the left: refused, and nothing in flash is touched",
         done == -1 && sim.flash_calls == calls && golden_hash(SIM_FLASH, SIM_FLASH_SIZE) == held);
  sim.keys = LV_KEY_RIGHT;
  done = console_erase();
  expect("the same with it held to the right", done == -1 && sim.flash_calls == calls && golden_hash(SIM_FLASH, SIM_FLASH_SIZE) == held);
  sim.keys = 0;
  // A chip that refuses the first of the two erases
  sim.flash_fail = 1;
  done = console_erase();
  expect("erase with the chip refusing to clear DipStick's own part: it reports the failure, and still clears the guide's part",
         done == 0 && !flash_blank(LV_FLASH_BASE, STORE_SIZE) && flash_blank(LV_GUIDE_BASE, LV_GUIDE_END - LV_GUIDE_BASE));
  sim_flash_writable(1);
  memset(SIM_FLASH + STORE_SIZE, 0xA5, LV_FLASH_END - own_end);
  sim_flash_writable(0);
  // One reading of "released" is not "let go": the jog goes down 1 ms after erase first reads it
  calls = sim.flash_calls;
  sim_event(sim.us + 1 * MS, EV_KEYS, LV_KEY_LEFT, 0);
  done = console_erase();
  expect("erase as the jog goes down, read released once and held 5 ms later: refused, and nothing in flash is touched",
         done == -1 && sim.flash_calls == calls && sim.key_read == LV_KEY_LEFT);
  sim_event(sim.us + 300 * MS, EV_KEYS, 0, 0);
  run();
  click_right();                                    // (that press was a click to the left: the target one step down. And up again)
  idle(1);
  sectors = sim.flash_sectors;
  uint64_t t0 = sim.us;
  done = console_erase();
  note("erase took %.2f s here, at 0.04 s a sector (not timed on a unit)", (sim.us - t0) / 1e6);
  expect("erase clears settings, results and all five calibrations", done == 1 && flash_blank(LV_FLASH_BASE, STORE_SIZE) && sim.flash_bad == 0);
  expect("and both of the guide's calibration banks and its state sectors: 66 sectors in all", sim.flash_sectors - sectors == 66 &&
         flash_blank(LV_GUIDE_BANK_A, LV_GUIDE_BANK_SIZE) && flash_blank(LV_GUIDE_BANK_B, LV_GUIDE_BANK_SIZE) && flash_blank(LV_GUIDE_STATE, LV_GUIDE_STATE_SIZE));
  int kept = 1;
  for (uint32_t a = own_end; a < LV_FLASH_END; a++) if ((a < LV_GUIDE_BASE || a >= LV_GUIDE_END) && SIM_FLASH[a - LV_FLASH_BASE] != 0xA5) kept = 0;
  expect("what lies between the two (0x0805B000 to 0x0805FFFF) and above them (from 0x08076000) is left as it was", kept);
  sim_flash_writable(1);
  memset(SIM_FLASH + STORE_SIZE, 0xFF, LV_FLASH_END - own_end);     // and that is put back as the script found it
  sim_flash_writable(0);
  expect("until the next start the unit carries on with what it has in memory", U.view == V_CHECK && dt_cal_ok());
  // And writes none of it back, so that the unit does start as new: not a result, not the band
  // 5 s after it was picked with the arrows (section 31), not a setting
  calls = sim.flash_calls;
  tap_key("SAVE"); expect_view(V_SAVED, -1);
  expect("SAVE: nothing is written, and Saved Results has nothing", sim.flash_calls == calls && dt_saved_count() == 0 && flash_blank(LV_FLASH_BASE, STORE_SIZE));
  tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  tap_key(DT_KEY_UP);
  int stepped = dt_band == 6 && U.band_save;
  run_until(sim.us + 9000 * MS);
  expect("the band stepped with the arrow, from 20m to 17m: 9 s later it has not been saved", stepped && dt_band == 6 && sim.flash_calls == calls && flash_blank(LV_FLASH_BASE, STORE_SIZE));
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
  hold_right();
  expect("a setting changed: the theme changes, and nothing is written", DT_THEME_IDX == 1 && sim.flash_calls == calls && flash_blank(LV_FLASH_BASE, STORE_SIZE));
  off_on();
  expect("after off and on it is a new unit again: main menu, Calibrate, START HERE", U.view == V_MENU && U.sel == M_CAL && says("START HERE") && dt_band < 0);
  shot("menu_after_erase");
}

static void t_lost_click(void)
{
  section("22. A click while the screen is being redrawn", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  idle(1);
  click_right(); expect_view(V_MENU, M_ADV);
  // The redraw that answers one click is when the next one arrives, start to finish
  sim.click_in_redraw = 1;
  click_right();
  expect("a click that begins and ends inside a redraw is lost: the highlight moved once, not twice", U.view == V_MENU && U.sel == M_SETTINGS && !sim.click_in_redraw);
}

static void t_touch_faults(void)
{
  section("23. A touch that jumps about, and touch calibration after a finger left on the panel", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  // touch_check() takes a touch only when two readings 3 ms apart agree to 16 pixels. A panel that
  // reads Antenna Check and SWR Chart, 100 pixels further down, in turn never gives it two that agree.
  int x, y;
  find_text("Antenna Check", 0, &x, &y);
  sim.touch_jump = 100;
  tap_for(x, y, 300);
  sim.touch_jump = 0;
  expect("a touch of 0.3 s that reads at two places 100 pixels apart in turn is no tap: nothing opens, the highlight stays",
         U.view == V_MENU && U.sel == M_CAL);
  tap(x, y);
  expect("the same place, touched steadily, opens Antenna Check (no band yet, so the band groups)", U.view == V_GROUPS);
  hold_left(); expect_view(V_MENU, 0);

  // A finger left on for 3 s, as in section 3, then touch calibration by jog: taps go on working after it.
  find_text("Settings", 0, &x, &y);
  touch_at(T_GAP, x, y, 3000); run();
  expect("a finger left on Settings for 3 s opens it", U.view == V_SETTINGS && U.sel == 0);
  for (int i = 0; i < S_COUNT && U.sel != S_TOUCH; i++) click_left();
  expect_view(V_SETTINGS, S_TOUCH);
  float ax = config.touch_ax;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  jog_at(4000, LV_KEY_LEFT, T_CLICK);
  run();
  expect("touch calibration, started with the jog and left with a jog click, changes nothing in the touch map",
         port_said("Touch calibration") && U.view == V_SETTINGS && config.touch_ax == ax);
  tap_key("MENU");
  expect("and after it a tap on MENU opens the menu", U.view == V_MENU && U.sel == M_SETTINGS);
  tap_text("Settings");
  expect("and the next tap acts once: Settings opens, and nothing in it is changed", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0);

  // A panel that reads touched for good (stuck, or squeezed by its case) must not keep the unit
  // in touch calibration for good. Opened by a tap that never lifts: given up after 5 s. (And the
  // tap that opened it is given 2 s more to lift, as every tap is: dt_touch_wait_up_or_cmd.)
  char b[300];
  uint64_t map = golden_hash(&config, sizeof config);
  long calls = sim.flash_calls;
  if (!find_text("Touch calibration", 0, &x, &y)) nothing_says("Touch calibration");
  uint64_t t0 = sim.us;
  touch_at(T_GAP, x, y, 14000);
  run_until(t0 + 1500 * MS);                        // (the turn of the main loop that takes the tap ends when touch calibration is left)
  snprintf(b, sizeof b, "a finger that comes down on Touch calibration and stays: the crosses' screen comes up, and Settings is back %.2f s after the finger came down, "
           "the finger still there; nothing is changed", (sim.us - t0 - T_GAP * MS) / 1e6);
  expect(b, port_said("Touch the centre of each yellow cross") && U.view == V_SETTINGS && U.sel == S_TOUCH && sim.touch &&
         sim.us > t0 + (T_GAP + 7000) * MS && sim.us < t0 + (T_GAP + 8000) * MS && sim.flash_calls == calls && golden_hash(&config, sizeof config) == map);
  run();
  expect("that finger, when it lifts at last, was no tap on anything", U.view == V_SETTINGS && U.sel == S_TOUCH && sim.flash_calls == calls);
  // The same on a cross: touched, it turns green, and the finger never lifts
  t0 = sim.us;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_at(2500, 40, 60, 14000);
  run_until(t0 + 2000 * MS);
  snprintf(b, sizeof b, "touch calibration by the jog, and a finger that comes down on the first cross and stays: Settings is back %.2f s after it came down, "
           "the finger still there; nothing is changed", (sim.us - t0 - 2500 * MS) / 1e6);
  expect(b, U.view == V_SETTINGS && U.sel == S_TOUCH && sim.touch && sim.us > t0 + (2500 + 5000) * MS && sim.us < t0 + (2500 + 6000) * MS &&
         sim.flash_calls == calls && golden_hash(&config, sizeof config) == map);
  run();
  expect("nor was that one a tap", U.view == V_SETTINGS && U.sel == S_TOUCH && sim.flash_calls == calls);
  // The screen says the jog leaves the map as it was. So does a click that begins and ends while
  // the finger is still on the third cross, which has turned green by then
  t0 = sim.us;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_three_crosses(2500);
  jog_at(2500 + 3000 + 250, LV_KEY_LEFT, T_CLICK);
  run();
  expect("touch calibration, the three crosses touched, and a click of the jog while the finger is still on the third: nothing is written, and the map is as it was",
         U.view == V_SETTINGS && U.sel == S_TOUCH && sim.flash_calls == calls && golden_hash(&config, sizeof config) == map &&
         sim.keys_down_us > sim.touch_since + 200 * MS && sim.keys_up_us < sim.touch_since + 500 * MS);
  // And with nothing in the way it still saves
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_three_crosses(2500);
  run();
  expect("touch calibration with the jog left alone: the map is saved", U.view == V_SETTINGS && sim.flash_calls == calls + 2 &&
         ((const config_t *)CONFIG_ADDR)->touch_ax == config.touch_ax);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
}

static void t_finger_rests(void)
{
  static const int rest_ms[4] = {1500, 2500, 10000, 60000};
  char b[200];
  int x, y;
  section("24. A finger left on the panel", SAVED_ERASED);
  // dt_ui.c waits up to 2 s for a finger to lift after it has acted on a tap. However long the
  // finger then stays, the tap is acted on once, and the tap after it is a new one.
  // On a list: the Theme row of Settings, where every tap changes the theme and saves it.
  tap_text("Settings"); expect_view(V_SETTINGS, 0);
  find_text("Theme", 0, &x, &y);
  for (int i = 0; i < 4; i++) {
    int theme = DT_THEME_IDX, calls = sim.flash_calls;
    rest(x, y, rest_ms[i]);
    snprintf(b, sizeof b, "a finger left on Theme for %.1f s changes the theme once and saves it once", rest_ms[i] / 1e3);
    expect(b, U.view == V_SETTINGS && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT && sim.flash_calls == calls + 2);
    tap_key("DOWN");
    expect("and the tap after it is taken: DOWN moves the highlight", U.view == V_SETTINGS && U.sel == 1);
    tap_key("UP");
  }
  // A finger that loses contact for a moment, as one that shifts its weight may. touch_check()
  // takes a finger as lifted only when the panel reads untouched for 30 ms on end: a shorter gap is
  // not a lift, and what follows it is not a new tap. (Each change of theme is a flash erase and
  // write: a finger that rested on a row and kept acting would wear the flash as well.)
  int theme = DT_THEME_IDX, calls = sim.flash_calls;
  sim.touch_bounce = 50000;
  rest(x, y, rest_ms[2]);
  sim.touch_bounce = 0;
  expect("a finger that loses contact for 2.5 ms twenty times a second, left on Theme for 10 s, changes the theme once too",
         U.view == V_SETTINGS && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT && sim.flash_calls == calls + 2);
  theme = DT_THEME_IDX; calls = sim.flash_calls;
  sim.touch_bounce = 500000; sim.touch_gap_us = 20000;
  rest(x, y, rest_ms[2]);
  sim.touch_bounce = 0; sim.touch_gap_us = 2500;
  expect("and so does one that loses contact for 20 ms twice a second: one change, saved once",
         U.view == V_SETTINGS && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT && sim.flash_calls == calls + 2);
  // The two sides of that limit: a finger that rests for 3 s, is off the panel for a moment and
  // rests for half a second more
  static const int away_ms[2] = {20, 100};
  for (int i = 0; i < 2; i++) {
    theme = DT_THEME_IDX;
    uint64_t t = sim.us + gap() * MS;
    sim_event(t, EV_TOUCH, x, y); sim_event(t + 3000 * MS, EV_LIFT, 0, 0);
    sim_event(t + (3000 + away_ms[i]) * MS, EV_TOUCH, x, y); sim_event(t + (3500 + away_ms[i]) * MS, EV_LIFT, 0, 0);
    run();
    int changes = (DT_THEME_IDX - theme + DT_THEME_COUNT) % DT_THEME_COUNT;
    if (i == 0) expect("off the panel for 20 ms, it is the same finger: the theme changes once", U.view == V_SETTINGS && changes == 1);
    else expect("off the panel for 100 ms, it has lifted and what follows is a new tap: the theme changes twice", U.view == V_SETTINGS && changes == 2);
    tap_key("DOWN");
    expect("and the tap after it is taken: DOWN moves the highlight", U.view == V_SETTINGS && U.sel == 1);
    tap_key("UP");
  }

  // Touch calibration left with the jog while a finger is on its first cross. Back on Settings the
  // Theme row is under that finger: it is not a tap there. (Until V0.2 the routine ended by taking
  // the panel as untouched, whatever it read, and the finger changed the theme.)
  for (int i = 0; i < S_COUNT && U.sel != S_TOUCH; i++) click_left();
  expect_view(V_SETTINGS, S_TOUCH);
  theme = DT_THEME_IDX;
  float ax = config.touch_ax;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_at(3000, 40, 60, 2000);
  jog_at(3030, LV_KEY_LEFT, 400);
  run();
  expect("touch calibration left with the jog while a finger is on a cross: the touch map is as it was, and the finger does nothing on the Settings screen that comes back",
         port_said("Touch calibration") && U.view == V_SETTINGS && U.sel == S_TOUCH && config.touch_ax == ax && DT_THEME_IDX == theme);
  tap_key("DOWN");
  expect("and the tap after it is taken: DOWN moves the highlight", U.view == V_SETTINGS && U.sel == S_TOUCH + 1);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // A finger already on the panel as the unit is switched on (in a pocket, or under the thumb
  // that works the switch) is not a tap either. (Until V0.2 it was: it opened the row under it.)
  theme = DT_THEME_IDX;
  find_text("Settings", 0, &x, &y);
  power_on();
  sim_event(0, EV_TOUCH, x, y); sim_event(5000 * MS, EV_LIFT, 0, 0);
  run();
  expect("a finger on the Settings row from switch-on, for 5 s, opens nothing: the menu, with the highlight where it starts", U.view == V_MENU && U.sel == M_CAL);
  tap(x, y);
  expect("lifted and put down again it is a tap: Settings opens, and nothing in it is changed", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == theme);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // During a calibration step: the MEASURE key. A step reads neither jog nor panel while it
  // measures (4.9 s), and the key of the screen that follows comes up under the same finger.
  tap_text("Calibrate"); tap_text("HF all bands"); expect_view(V_CAL_STEP, -1);
  find_key("MEASURE", &x, &y);
  attach(DEV_OPEN); rest(x, y, rest_ms[0]);
  expect("a finger left on MEASURE for 1.5 s measures the OPEN once: step 2, no warning", U.view == V_CAL_STEP && U.cal_step == 1 && U.cal_done == 1 && !U.cal_warn);
  attach(DEV_SHORT); rest(x, y, rest_ms[1]);
  expect("for 2.5 s, the SHORT once: step 3", U.view == V_CAL_STEP && U.cal_step == 2 && U.cal_done == 3 && !U.cal_warn);
  attach(DEV_LOAD); rest(x, y, rest_ms[2]);
  expect("for 10 s, the LOAD once: Calibrated, and the key that comes up under the finger there is not pressed", U.view == V_CAL_DONE && !U.cal_save_bad);
  tap_key("REDO"); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); rest(x, y, rest_ms[3]);
  expect("for 60 s, most of them with the next step's MEASURE under the finger: the OPEN once, and step 2 is not measured",
         U.view == V_CAL_STEP && U.cal_step == 1 && U.cal_done == 1 && !U.cal_warn);
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD); tap_key("MEASURE");
  expect_view(V_CAL_DONE, -1);

  // On a running Antenna Check: the band's up arrow, where every tap goes one band up
  antenna(14.2e6, 20, 60);
  tap_key("ANTENNA CHECK"); tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  find_key(DT_KEY_UP, &x, &y);
  for (int i = 0; i < 4; i++) {
    rest(x, y, rest_ms[i]);
    snprintf(b, sizeof b, "a finger left on the up arrow for %.1f s goes up one band, from 20m to 17m", rest_ms[i] / 1e3);
    expect(b, U.view == V_CHECK && dt_band == 6 && says("17m"));
    // The first 2 s go to the wait for the finger. After that the sweep runs on under it: a
    // finger that stays where it is asks for nothing (input_poll() in lv_input.c)
    if (rest_ms[i] >= 10000)
      expect("and 17m is swept under the resting finger: its result is on the screen when the finger lifts", U.have && says("BEST SWR") && !says("Sweeping..."));
    tap_key(DT_KEY_DOWN);
    expect("and the tap after it is taken: the down arrow goes back to 20m", U.view == V_CHECK && dt_band == 5);
  }
}

static void t_belongs(void)
{
  char b[240];
  section("25. Each result under its own band's name", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check, calibrated", U.view == V_CHECK && dt_cal_ok());
  tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  // Left for the menu and come back to with nothing changed, the result is still the band's own
  tap_key("MENU");
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("back from the menu with nothing changed, the first frame shows 20m's result at once", kept_says("20m") && kept_says("BEST SWR 1.2") && !kept_says("Sweeping..."));
  sim.latch_have = 0;
  // Which sweep the unit holds is told by its first and last frequency and its number of points
  // (`swept` in dipstick.c). No screen changes one of the three alone, so each is changed here
  // behind the screens' back: the result on the screen is then of another sweep, and is not shown.
  static const char *const part[3] = {"first frequency", "last frequency", "number of points"};
  for (int k = 0; k < 3; k++) {
    freq_t f0 = frequency0, f1 = frequency1;
    if (k == 0) frequency0 -= 1000;
    if (k == 1) frequency1 += 1000;
    if (k == 2) sweep_points = 101;
    dt_render();
    snprintf(b, sizeof b, "with only the sweep's %s changed, the result of the sweep before is not shown: Sweeping...", part[k]);
    expect(b, says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - ") && !U.have);
    frequency0 = f0; frequency1 = f1; sweep_points = 201;
    idle(1);
    snprintf(b, sizeof b, "20m, a sweep after its %s was put back", part[k]);
    check_reading(b, 14.2e6, 1.20);
  }
  // A saved result compared from another band
  tap_key("SAVE"); expect_view(V_SAVED, 0);
  tap_key("MENU"); tap_text("Antenna Check");
  tap_key(DT_KEY_UP);
  idle(1);
  expect("one band up, 17m, the same antenna reads HI", dt_band == 6 && says("17m") && says("HI"));
  tap_key("MENU"); tap_text("Saved Results"); expect_view(V_SAVED, 0);
  sim.latch_arm = LATCH_FRAME;
  tap_key("COMPARE"); expect_view(V_CHECK, -1);
  expect("COMPARE of the 20m result goes to 20m, and its first frame says Sweeping..., not 17m's reading",
         dt_band == 5 && kept_says("COMPARE #1") && kept_says("20m") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - "));
  sim.latch_have = 0;
  idle(1);
  check_reading("20m in COMPARE", 14.2e6, 1.20);
  tap_key("CLEAR");
  // Cable Check sweeps the whole HF range on its own, and leaves those readings behind
  tap_key("MENU"); tap_text("Cable Check"); expect_view(V_CABLE, -1);
  attach(DEV_OPEN);
  tap_key("MEASURE");
  expect("Cable Check with the bare OPEN on PORT 1 measures and gives a length", U.view == V_CABLE && (U.cab.flags & DT_CABLE_VALID) && !U.cab_busy);
  antenna(14.2e6, 20, 60);
  tap_key("MENU");
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("Antenna Check's first frame after Cable Check says Sweeping...: those readings were of the whole range",
         dt_band == 5 && kept_says("20m") && kept_says("Sweeping...") && !kept_says("BEST SWR 1"));
  sim.latch_have = 0;
  idle(1);
  check_reading("20m after Cable Check", 14.2e6, 1.20);
  // A calibration of this band begun and left before its first step. Its screen sweeps the range
  // Antenna Check sweeps on 20m, without a calibration, and those sweeps are whole ones.
  tap_key("MENU"); tap_text("Calibrate"); tap_text("This band only"); expect_view(V_CAL_STEP, -1);
  expect("This band only sweeps what Antenna Check sweeps on 20m, 13.825 to 14.525 MHz in 201 points, with no calibration applied",
         frequency0 == 13825000 && frequency1 == 14525000 && sweep_points == 201 && !(cal_status & CALSTAT_APPLY));
  idle(2);
  expect("behind the step's screen the sweeps go on, uncorrected: 0.1 or more from what is on PORT 1", sweep_error() > 0.1);
  tap_key("BACK"); expect_view(V_CAL_SETUP, -1);
  tap_key("MENU"); expect_view(V_MENU, M_CAL);
  sim.latch_arm = LATCH_FRAME;
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  expect("left without measuring: Antenna Check has its calibration again, and its first frame says Sweeping...: no result is made of the uncorrected sweeps",
         dt_band == 5 && dt_cal_ok() && kept_says("CAL OK") && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - "));
  sim.latch_have = 0;
  idle(1);
  check_reading("20m after a calibration begun and left", 14.2e6, 1.20);
}

static void t_no_band(void)
{
  section("26. With no band chosen, Cable Check's sweep is not Antenna Check's result", SAVED_ERASED);
  // With no band chosen Antenna Check sweeps the whole calibrated range, 1.5 to 31 MHz in 201
  // points: the very sweep Cable Check makes for itself, of whatever is on PORT 1 then.
  expect_view(V_MENU, M_CAL);
  hold_right(); expect_view(V_CAL_SETUP, 0);
  calibrate_by_jog(); expect_view(V_CAL_DONE, -1);
  antenna(14.2e6, 20, 60);
  hold_right(); expect_view(V_CHECK, -1);
  idle(1);
  expect("with no band chosen Antenna Check sweeps the calibrated range and shows the dip near 14.2 MHz",
         dt_band < 0 && frequency0 == 1500000 && frequency1 == 31000000 && sweep_points == 201 && U.have && fabs(U.res.f_dip - 14.2e6) <= getFrequencyStep() && says("BEST SWR 1."));
  tap_key("MENU"); tap_text("Cable Check"); expect_view(V_CABLE, -1);
  attach(DEV_OPEN);
  tap_key("MEASURE");
  expect("Cable Check, with the bare OPEN on PORT 1, sweeps that same range in as many points and gives a length",
         (U.cab.flags & DT_CABLE_VALID) && !U.cab_busy && frequency0 == 1500000 && frequency1 == 31000000 && sweep_points == 201 && (cal_status & CALSTAT_APPLY));
  antenna(14.2e6, 20, 60);
  tap_key("MENU"); expect_view(V_MENU, M_CABLE);
  sim.latch_arm = LATCH_FRAME;
  hold_left(); expect_view(V_CHECK, -1);
  expect("Antenna Check's first frame after it says Sweeping...: the unit holds Cable Check's sweep of the OPEN, and the result from before is not drawn over it",
         dt_band < 0 && kept_says("SWR AT TARGET Sweeping... BEST SWR - Z AT TARGET - "));
  sim.latch_have = 0;
  idle(1);
  expect("one sweep later the dip near 14.2 MHz is back", U.have && fabs(U.res.f_dip - 14.2e6) <= getFrequencyStep() && says("BEST SWR 1."));
  hold_left(); expect_view(V_MENU, M_CHECK);
}

// Readings that fail by their place in the sweep, for sim.fail_if
static int fail_always(uint32_t hz) { (void)hz; return 1; }
static int fail_above_14m5(uint32_t hz) { return hz > 14500000; }
static int fail_point(uint32_t hz) { return (int)(((uint64_t)(hz - frequency0) * (sweep_points - 1) + (frequency1 - frequency0) / 2) / (frequency1 - frequency0)); }
static int fail_one_in_eight(uint32_t hz) { return frequency1 > frequency0 && hz >= frequency0 && fail_point(hz) % 8 == 4; }
static int fail_cal_first_n;
static int fail_cal_first(uint32_t hz) { return sim.avg && hz == frequency0 && fail_cal_first_n-- > 0; }   // the first point of a calibration step

static void t_no_reading(void)
{
  static const char nothing[] = "SWR AT TARGET No reading Could not measure. Switch off and on. BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - ";
  section("27. Readings that fail", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  // A reading fails when the signal source cannot be set to its frequency, when the reference
  // clock is lost or when no signal comes back at all (lv_measure_s11() in board.c). sweep() in
  // dipstick.c tries each point three times. A point that still has none takes the nearest good
  // reading; more than three such points in a row, or more than one in ten, and there is no sweep.

  // A calibration step that gets no reading is not taken
  hold_right(); hold_right(); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN);
  sim.fail_if = fail_always;
  uint64_t cal0 = golden_hash(cal_data, sizeof cal_data), flash0 = golden_hash(SIM_FLASH, SIM_FLASH_SIZE);
  hold_right();
  expect("(a failed sweep leaves every point at total reflection: so nothing of it is in the calibration's own readings below)",
         measured[0][0][0] == 1.0f && measured[0][100][0] == 1.0f && measured[0][200][0] == 1.0f);
  expect("a calibration step in which no reading works leaves the calibration's readings and the flash as they were",
         golden_hash(cal_data, sizeof cal_data) == cal0 && golden_hash(SIM_FLASH, SIM_FLASH_SIZE) == flash0);
  expect("a calibration step in which no reading works says No reading and is not done: still step 1, the OPEN not taken",
         U.view == V_CAL_STEP && U.cal_step == 0 && !U.cal_done && U.cal_warn == DT_CAL_NO_READING && !(cal_status & CALSTAT_OPEN) &&
         says("No reading") && says("Nothing was measured, so this step is not done. Press MEASURE AGAIN.") && says("no reading"));
  expect("its keys are BACK and MEASURE AGAIN: there is nothing to IGNORE", says("BACK") && says("MEASURE AGAIN") && !says("IGNORE") && M.keys[2] == NULL);
  shot("cal_no_reading");
  hold_right();
  expect("select measures again, and says the same while the fault lasts", U.view == V_CAL_STEP && U.cal_step == 0 && !U.cal_done && U.cal_warn == DT_CAL_NO_READING);
  sim.fail_if = NULL;
  tap_key("MEASURE AGAIN");
  expect("once readings work, MEASURE AGAIN takes the OPEN: step 2", U.view == V_CAL_STEP && U.cal_step == 1 && U.cal_done == 1 && !U.cal_warn);
  attach(DEV_SHORT);
  fail_cal_first_n = 3; sim.fail_if = fail_cal_first;
  hold_right();
  sim.fail_if = NULL;
  expect("a step whose first point fails three times is taken, that point with the reading of the second, not with zero",
         U.cal_step == 2 && !U.cal_warn && fail_cal_first_n == 0 && cal_data[CAL_SHORT][0][0] == cal_data[CAL_SHORT][1][0] &&
         cal_data[CAL_SHORT][0][1] == cal_data[CAL_SHORT][1][1] && hypotf(cal_data[CAL_SHORT][0][0], cal_data[CAL_SHORT][0][1]) > 0.3f);
  attach(DEV_LOAD); hold_right(); expect_view(V_CAL_DONE, -1);

  antenna(14.2e6, 20, 60);
  hold_right(); tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  // Without noise for these, so that one point's reading can be told from the next one's
  sim.noise_off = 1;
  long r0 = sim.readings;
  sim.fail_after = sim.readings + 200; sim.meas_fail = 3;
  idle(1);
  expect("the last point failing three times takes the reading before it", sim.readings - r0 == 203 && sim.meas_fail == 0 && point_holds(200, 199) && !point_holds(200, 200));
  check_reading_but("20m, the last reading failing three times", 14.2e6, 1.20, 200);
  r0 = sim.readings;
  sim.fail_after = sim.readings + 100; sim.meas_fail = 9;
  idle(1);
  expect("three points in a row failing all take the last good reading, of point 99: 207 readings",
         sim.readings - r0 == 207 && sim.meas_fail == 0 && point_holds(100, 99) && point_holds(101, 99) && point_holds(102, 99) && point_holds(103, 103));
  expect("and the sweep still counts: BEST SWR 1.20 near 14.2 MHz", U.have && fabs(U.res.swr - 1.20) < 0.03 && fabs((double)U.res.f_dip - 14.2e6) < 20000 && says("BEST SWR 1.2"));
  r0 = sim.readings;
  sim.fail_after = sim.readings; sim.meas_fail = 9;
  idle(1);
  expect("the first three points failing all take the reading of the fourth",
         sim.readings - r0 == 207 && sim.meas_fail == 0 && point_holds(0, 3) && point_holds(1, 3) && point_holds(2, 3) && point_holds(3, 3) && !point_holds(0, 0));
  expect("and that sweep counts too", U.have && fabs(U.res.swr - 1.20) < 0.03 && !says("at low edge"));
  sim.noise_off = 0;

  // Four in a row: no sweep. Whatever of it was read is not shown as a result
  r0 = sim.readings;
  sim.fail_after = sim.readings + 100; sim.meas_fail = 12;
  idle(1);
  expect("four points in a row failing end the sweep there, after 112 readings", sim.readings - r0 == 112 && sim.meas_fail == 0);
  expect("the screen says No reading, with no figure and no curve", says(nothing) && !U.have && M.curve_n == 0 && M.stars == 0);
  int total = 0;
  for (int i = 0; i < sweep_points; i++) total += measured[0][i][0] == 1.0f && measured[0][i][1] == 0.0f;
  expect("and every point the unit holds of that sweep, the 99 that were read too, is set to total reflection: none can be taken for a match", total == sweep_points);
  shot("check_no_reading");
  idle(1);
  check_reading("20m, the sweep after that", 14.2e6, 1.20);
  sim.fail_if = fail_one_in_eight;
  idle(1);
  expect("one point in eight failing, each alone, is more than one in ten: No reading", says(nothing) && !U.have);
  sim.fail_if = fail_above_14m5;
  idle(1);
  expect("a stretch of the band that cannot be read (all above 14.5 MHz): No reading, not a result made of the rest", says(nothing) && !U.have);
  sim.fail_if = NULL;
  idle(1);
  check_reading("20m, once every reading works again", 14.2e6, 1.20);

  // Every reading failing, for as long as it lasts
  sim.fail_if = fail_always;
  r0 = sim.readings;
  idle(5);
  expect("with every reading failing: No reading, each try at a sweep given up after 4 points of 3 tries", says(nothing) && !U.have && sim.readings - r0 == 5 * 12);
  click_right();
  expect("the jog and the screens go on working: a click right still moves the target", U.view == V_CHECK && dt_target_freq > 14175000 && says(nothing));
  tap_key("MENU"); expect_view(V_MENU, M_CHECK);
  tap_text("Tune Mode"); expect_view(V_TUNE, -1);
  idle(2);
  expect("Tune Mode says No reading too, with what to do, and gives no impedance",
         says("SWR No reading Could not measure. Switch off and on.") && says("IMPEDANCE - ") && !U.tune_have && !sim.txt_bad);
  shot("tune_no_reading");
  // A reading that is on the screen does not stay there when the readings after it fail
  sim.fail_if = NULL;
  idle(2);
  expect("once readings work, Tune Mode shows the SWR again, 1.20 near the dip", U.tune_have && fabs(U.tune_swr - 1.20) < 0.03 && !says("No reading"));
  sim.fail_if = fail_always;
  idle(3);
  expect("and when they fail again that SWR does not stay on the screen: No reading, and no impedance", says("SWR No reading") && says("IMPEDANCE - ") && !U.tune_have);
  tap_key("MENU"); tap_text("SWR Chart"); expect_view(V_CHART, -1);
  idle(2);
  expect("and so does the chart, with what to do and no curve", says("MARKER No reading Could not measure. Switch off and on.") && M.chart_n == 0 && !sim.txt_bad);
  shot("chart_no_reading");
  sim.fail_if = NULL;
  idle(2);
  expect("once readings work the chart has its curve, with the marker on the dip", M.chart_n > 0 && fabs(M.mk_f - 14.2e6) < 50000 && !says("No reading"));
  sim.fail_if = fail_always;
  idle(3);
  expect("and when they fail again the curve does not stay: No reading", says("MARKER No reading") && M.chart_n == 0);
  tap_key("MENU"); tap_text("Multi-band Scan"); expect_view(V_MULTI, -1);
  int none = 0;
  for (int i = 0; i < M.n_items; i++) none += M.items[i].value && !strcmp(M.items[i].value, "no reading") && M.items[i].value_warn && !M.items[i].stars;
  expect("Multi-band Scan lists all ten HF bands as no reading, none as HIGH or with an SWR", M.n_items == 10 && none == 10 && !says("HIGH"));
  shot("multi_no_reading");
  sim.fail_if = NULL;
  tap_key("SCAN");
  expect("once readings work, SCAN gives 20m as 1.20 near 14.200 again", U.multi_state[5] == 1 && fabs(U.multi_swr[5] - 1.20) < 0.03 && says("1.20 \x80 14."));
  tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m opened from the scan", 14.2e6, 1.20);

  // Cable Check and Coax Test make their own sweeps. One that gives nothing is no open end at no distance
  attach(DEV_OPEN);
  tap_key("MENU"); tap_text("Cable Check"); expect_view(V_CABLE, -1);
  sim.fail_if = fail_always;
  tap_key("MEASURE");
  expect("Cable Check with every reading failing gives no length and no loss, and says No reading",
         U.view == V_CABLE && !U.cab_busy && !U.cab.flags && U.cab_loss_hf < 0 && says("LENGTH - ") && !says("OPEN END") &&
         says("No reading: nothing was measured. Switch off and on, then press MEASURE again."));
  shot("cable_no_reading");
  sim.fail_if = NULL;
  tap_key("MEASURE");
  expect("once readings work, MEASURE gives the bare OPEN its length, and the note is gone", (U.cab.flags & DT_CABLE_VALID) && says("OPEN END") && !says("No reading"));
  tap_key("MENU"); tap_text("Advanced"); tap_text("Coax Test"); expect_view(V_COAXT, -1);
  hold_right();
  expect("Coax Test: step 1 of 2, the far end open", U.cx_step == 1 && says("STEP 1 OF 2"));
  sim.fail_if = fail_always;
  hold_right();
  expect("with every reading failing the open end is not taken: still step 1, and it says No reading",
         U.cx_step == 1 && !U.cx_busy && says("STEP 1 OF 2") && says("No reading: nothing was measured. Switch off and on, then press MEASURE again."));
  shot("coax_test_no_reading");
  sim.fail_if = NULL;
  hold_right();
  expect("once readings work, MEASURE takes the open end: step 2 of 2", U.cx_step == 2 && says("STEP 2 OF 2") && !says("No reading"));
  sim.fail_if = fail_always;
  hold_right();
  expect("the short's step with every reading failing says No reading too, not that the short is missing", U.cx_step == 2 && says("No reading: nothing was measured.") && !says("doesn't read as a short"));
  sim.fail_if = NULL;

  // No reading is said of the band whose sweep failed, and not of the band after it
  antenna(14.2e6, 20, 60);
  for (int i = 0; i < 6 && U.view != V_MENU; i++) hold_left();
  expect_view(V_MENU, -1);
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  sim.fail_if = fail_always;
  idle(2);
  expect("back in Antenna Check on 20m with every reading failing: No reading", dt_band == 5 && says(nothing));
  sim.fail_if = NULL;
  tap_key(DT_KEY_UP);
  expect("one band up, on 17m, the first frame says Sweeping..., not No reading: it was 20m's sweep that failed", dt_band == 6 && says("17m") && says("Sweeping...") && !says("No reading"));
  click_right();
  expect("and it still does when a click cuts 17m's first sweep short and the screen is drawn again", dt_band == 6 && says("Sweeping...") && !says("No reading"));
  tap_key(DT_KEY_DOWN);
  idle(1);
  check_reading("20m, with readings working again", 14.2e6, 1.20);
}

// The row of an Antenna Check or Tune Mode screen: the value drawn right after this label
static const char *row_value(const char *label)
{
  for (int i = 0; i + 1 < sim.n_txt; i++) if (!strcmp(sim.txt[i].s, label)) return sim.txt[i + 1].s;
  return "";
}

static void t_long_lines(void)
{
  char b[240];
  section("28. Figures too long for their line", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  // Figures too long for their line. The rows of Antenna Check and Tune Mode were built in 24
  // bytes, with nothing to stop a longer line (build_check() and build_tune() in dt_screens.c).
  // The readings that make such lines cannot be had from a part on PORT 1 at will, so they are
  // put where the sweep leaves its own: a reflection a hundred-thousandth short of total, which
  // is 5 megohms of R and of X, at every point, under the result of the sweep just made.
  for (int i = 0; i < sweep_points; i++) { measured[0][i][0] = 0.99999f; measured[0][i][1] = 0.00001f; }
  dt_render();
  const char *z = row_value("Z AT TARGET");
  snprintf(b, sizeof b, "Antenna Check with millions of ohms at the target: the Z AT TARGET row reads \"%s\", %d characters, whole and on the screen", z, (int)strlen(z));
  expect(b, U.view == V_CHECK && strlen(z) >= 24 && strlen(z) <= 31 && strstr(z, " + j") && z[strlen(z) - 1] == '\x7f' && M.t_r > 1e6f && M.t_x > 1e6f && !sim.txt_bad);
  // Past total reflection an SWR is infinite. On the unit's processor that became the largest
  // 32-bit number, 11 characters for each band edge
  expect("and with no SWR to give at either band edge, the BAND EDGES row says HI for both", !strcmp(row_value("BAND EDGES"), "HI  \x80  HI"));
  idle(1);
  check_reading("20m, the sweep after that", 14.2e6, 1.20);

  // Tune Mode: |Z|, phase and Q. 9.95 - j99.47 ohm is SWR 25, a reading the screen shows in full,
  // and makes the longest line a real reading can: 24 characters, one more than there was room for
  tap_key("MENU"); tap_text("Tune Mode"); expect_view(V_TUNE, -1);
  idle(1);
  expect("Tune Mode on the dip reads 1.20", U.tune_have && fabs(U.tune_swr - 1.20) < 0.03);
  U.tune_swr = 25.0f; U.tune_r = 9.95f; U.tune_x = -99.47f;
  dt_render();
  z = row_value("|Z|  PHASE  Q");
  snprintf(b, sizeof b, "Tune Mode at 9.95 - j99.47 ohm: the |Z| PHASE Q row reads \"%s\", %d characters", z, (int)strlen(z));
  expect(b, !strcmp(z, "100.0 \x7f  \x81" "84.3\x82  Q 10.00") && strlen(z) == 24 && !sim.txt_bad);
  expect("and the IMPEDANCE row 9.9 or 10.0 - j99.5 ohm", strstr(row_value("IMPEDANCE"), " \x81 j99.5 \x7f") != NULL);
  // The same with figures no reading gives but nothing rules out: tenths of an ohm past what 32
  // bits hold. dt_fmt_fixed() shows such a number as the largest there is, 4294967295 tenths, on
  // every processor. (Converted without that rule the result is undefined in C: the units'
  // processors give the same, a PC gives something else.)
  U.tune_swr = 40.0f; U.tune_r = -3.0e9f; U.tune_x = -4.0e9f;
  dt_render();
  z = row_value("IMPEDANCE");
  snprintf(b, sizeof b, "with R and X of thousands of megohms the IMPEDANCE row shows each as the largest number there is: \"%s\"", z);
  expect(b, !strcmp(z, "-429496729.5 \x81 j429496729.5 \x7f"));
  // (No reading makes a line longer than these: the limit the lines are written with is never reached)
  expect("that row, the |Z| PHASE Q row and the SERIES C row are each within the 31 characters their buffer holds, and on the screen",
         strlen(z) <= 31 && strlen(row_value("|Z|  PHASE  Q")) <= 31 && strlen(row_value("SERIES C")) <= 31 && !sim.txt_bad);
  idle(1);
  expect("the next reading puts Tune Mode right again", U.tune_have && fabs(U.tune_swr - 1.20) < 0.03);
  hold_left(); expect_view(V_MENU, M_TUNE);
}

//------------------------------------------------------------------------------
// Holding the jog (plan, section 3, rule 1). A fault while an action runs restarts
// the chip, and a restart with the jog held starts the processor's ROM loader. So
// the port acts on a hold only when the jog has been let go: at 0.6 s it draws
// LET GO over the row of keys, and the jog then has 2 s to read released.
//------------------------------------------------------------------------------
// Is the LET GO cue on the picture now? (The row of keys is as it was when the cue was drawn.)
static int cue_showing(void) { return sim.cue_n && !memcmp(sim.fb[DT_KEYS_Y], sim.cue_px, sizeof sim.cue_px); }
// How many pixels of exactly this colour a picture has in rows y0 to y1 - 1
static int pixels_in(uint16_t px[LV_H][LV_W], dt_color_t c, int y0, int y1)
{
  int n = 0;
  for (int y = y0; y < y1; y++) for (int x = 0; x < LV_W; x++) n += px[y][x] == c;
  return n;
}
// The picture kept as the cue came up: is the row of keys one bar of this theme's main-key colour,
// corner to corner, with writing on it in the colour of that key's text?
static int kept_cue(int theme)
{
  const dt_theme_t *t = &dt_themes[theme];
  return sim.latch_have && sim.latch[DT_KEYS_Y][0] == t->accent && sim.latch[DT_KEYS_Y][LV_W - 1] == t->accent &&
         sim.latch[LV_H - 1][0] == t->accent && sim.latch[LV_H - 1][LV_W - 1] == t->accent &&
         pixels_in(sim.latch, t->on_accent, DT_KEYS_Y, LV_H) > 200 &&
         pixels_in(sim.latch, t->accent, DT_KEYS_Y, LV_H) + pixels_in(sim.latch, t->on_accent, DT_KEYS_Y, LV_H) == LV_W * DT_KEYS_H;
}

// One hold in direction `mask`, let go after `ms`, while LET GO shows. It begins as the unit next
// reads its inputs, or `at_ms` from now if that is not negative. Claims:
//  - LET GO came up 0.62 to 0.70 s after the jog went down, with the screen still as it was;
//  - the unit did nothing until the jog had been let go, and then only after reading it released
//    for 20 ms on end (19 on the clock: the port counts whole milliseconds). That is 0.02 s after
//    it was let go, or a redraw more where the action begins by drawing (a calibration step);
//  - a frame that went out after the jog was let go took the cue off the picture.
static void hold_let_go(int at_ms, int mask, int ms, const char *what)
{
  char b[240];
  int view = sim_view(), sel = U.sel, cues = sim.cue_n;
  sim.acted_first_us = 0;
  if (at_ms < 0) press(mask, ms);
  else { jog_at(at_ms, mask, ms); run(); }
  uint64_t down = sim.keys_down_us, up = sim.keys_up_us, cue = sim.cue_us, did = sim.acted_first_us;
  snprintf(b, sizeof b, "%s: LET GO came up %.3f s after the jog went down, with the screen as it was", what, (cue - down) / 1e6);
  expect(b, sim.cue_n == cues + 1 && cue >= down + 620 * MS && cue <= down + 700 * MS && sim.cue_view == view && sim.cue_sel == sel);
  snprintf(b, sizeof b, "%s: the unit did nothing until %.3f s after the jog was let go, having read it released %.3f s before that",
           what, (did - up) / 1e6, (did - sim.key_up_read_us) / 1e6);
  expect(b, did > up && did < up + 400 * MS && sim.key_up_read_us >= up && sim.key_up_read_us < up + 10 * MS && did >= sim.key_up_read_us + 19 * MS);
  snprintf(b, sizeof b, "%s: a frame that went out after the jog was let go took the cue off the picture", what);
  expect(b, !sim.cue_up && !cue_showing() && sim.cue_gone_us > up);
}
// One hold kept up for `ms`, well past the 2 s the unit waits. Claims:
//  - LET GO came up, and a frame took it off the picture 2.0 to 2.4 s later, the jog still held;
//  - nothing that an action changes was changed, from before the press until all of it was over.
static void hold_kept(int mask, int ms, const char *what)
{
  char b[240];
  int view = sim_view(), sel = U.sel, cues = sim.cue_n, acts = sim.acted_n;
  press(mask, ms);
  uint64_t cue = sim.cue_us, gone = sim.cue_gone_us;
  snprintf(b, sizeof b, "%s, kept held for %.1f s: LET GO came up and went off the picture %.2f s later, the jog still held; the unit did nothing",
           what, ms / 1000.0, (gone - cue) / 1e6);
  expect(b, sim.cue_n == cues + 1 && !sim.cue_up && !cue_showing() && gone >= cue + 2000 * MS && gone <= cue + 2400 * MS && gone < sim.keys_up_us &&
         sim.acted_n == acts && sim_view() == view && U.sel == sel);
}

static void t_let_go(void)
{
  char b[240];
  section("29. A hold is acted on when the jog is let go", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  idle(1);
  check_reading("20m", 14.2e6, 1.20);

  // A running check: select steps MODE, back is the menu
  sim.latch_arm = LATCH_CUE;
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "Antenna Check, hold right");
  expect("that hold stepped MODE to CW", U.view == V_CHECK && dt_mode == DT_MODE_CW);
  expect("the picture kept as the cue came up: Antenna Check as it was, its result still on it, and one bar where the keys were",
         kept_says("ANTENNA CHECK") && kept_says("BEST SWR 1.2") && kept_cue(DT_THEME_IDX));
  shot_latch("let_go_check");
  // A hold that begins in the middle of a sweep: the sweep is cut short at its next reading
  idle(1);
  long r0 = sim.readings;
  hold_let_go(1000, LV_KEY_RIGHT, T_HOLD, "Antenna Check, a hold begun 1 s into a sweep");
  snprintf(b, sizeof b, "that hold stepped MODE to DIGITAL; the sweep it cut into had made %ld of its 201 readings when LET GO came up", sim.cue_readings - r0);
  expect(b, dt_mode == DT_MODE_DIGI && sim.cue_readings - r0 > 60 && sim.cue_readings - r0 < 100);
  idle(1);
  check_reading("20m, the sweep after that", 14.2e6, 1.20);
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "Antenna Check, hold left");
  expect_view(V_MENU, M_CHECK);

  // The main menu
  click_left(); click_left(); click_left();
  expect_view(V_MENU, M_CAL);
  sim.latch_arm = LATCH_CUE;
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "main menu, Calibrate, hold right");
  expect_view(V_CAL_SETUP, 0);
  expect("the picture kept as the cue came up is the main menu, with one bar where the keys were", kept_says("MAIN MENU") && kept_says("Calibrate") && kept_cue(0));
  shot_latch("let_go_menu");
  // A list
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "list of ranges, hold left");
  expect_view(V_MENU, M_CAL);
  hold_let_go(-1, LV_KEY_RIGHT, 700, "main menu, hold right for 0.7 s");
  expect_view(V_CAL_SETUP, 0);
  hold_let_go(-1, LV_KEY_RIGHT, 2500, "list of ranges, hold right for 2.5 s");
  expect_view(V_CAL_STEP, -1);

  // A calibration step: the measurement begins after the jog is let go
  attach(DEV_OPEN);
  sim.latch_arm = LATCH_CUE;
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "calibration step 1, hold right");
  expect("the OPEN was measured, and its first reading came after the jog was let go", U.view == V_CAL_STEP && U.cal_step == 1 && !U.cal_warn &&
         sim.avg_on_us > sim.keys_up_us && about(sim.avg_took_us, 201 * 2 * 0.0123));
  expect("the picture kept as the cue came up is step 1, not yet measuring", kept_says("STEP 1 OF 3") && !kept_says("measuring...") && kept_cue(0));
  shot_latch("let_go_cal_step");
  // A hold that begins while a step measures. Nothing reads the jog then; when the step is done the
  // jog is found held, and that is where its 0.6 s begin.
  attach(DEV_SHORT);
  int cues = sim.cue_n;
  jog_at(2000, LV_KEY_LEFT, 5500);
  tap_key("MEASURE");
  uint64_t step_end = sim.avg_on_us + sim.avg_took_us;
  snprintf(b, sizeof b, "a hold to the left begun while step 2 measures and kept up: the step is taken whole, LET GO comes up %.2f s after its last reading, "
           "and the step is left %.3f s after the jog is let go", (sim.cue_us - step_end) / 1e6, (sim.acted_us - sim.keys_up_us) / 1e6);
  expect(b, U.view == V_CAL_SETUP && (U.cal_done & 2) && about(sim.avg_took_us, 201 * 2 * 0.0123) && sim.keys_down_us < step_end &&
         sim.cue_n == cues + 1 && sim.cue_us > step_end + 620 * MS && sim.cue_us < step_end + 1200 * MS &&
         sim.acted_us > sim.keys_up_us && sim.acted_us < sim.keys_up_us + 50 * MS);
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "list of ranges again, hold left");
  expect_view(V_MENU, M_CAL);

  // A setting: changed, and saved, after the jog is let go. The cue takes the colours each theme
  // gives its main key.
  click_right(); click_right();
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "main menu, Settings, hold right");
  expect_view(V_SETTINGS, S_THEME);
  static const char *const cue_shot[DT_THEME_COUNT] = {"let_go_theme_dt", "let_go_theme_night", "let_go_theme_day", "let_go_theme_phosphor", "let_go_theme_cb_safe"};
  for (int i = 0; i < DT_THEME_COUNT; i++) {
    int theme = DT_THEME_IDX;
    long calls = sim.flash_calls;
    sim.latch_arm = LATCH_CUE;
    snprintf(b, sizeof b, "Settings, Theme %s, hold right", dt_themes[theme].name);
    hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, b);
    snprintf(b, sizeof b, "that hold changed the theme to %s and saved it; the cue was a bar in the colour of %s's main key, with LET GO in the colour of that key's text",
             dt_themes[DT_THEME_IDX].name, dt_themes[theme].name);
    expect(b, DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT && sim.flash_calls == calls + 2 && (((const config_t *)CONFIG_ADDR)->_reserved[0] & 15) == DT_THEME_IDX &&
           kept_cue(theme));
    shot_latch(cue_shot[theme]);
  }
  expect("five holds, and the theme is the first again", DT_THEME_IDX == 0);
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "Settings, hold left");
  expect_view(V_MENU, M_SETTINGS);

  // A jog that bounces as LET GO comes up: 8 ms of "released" is not a release. The hold is acted
  // on when the jog is let go for good.
  cues = sim.cue_n;
  sim.acted_first_us = 0;
  jog_at(300, LV_KEY_RIGHT, 700);
  jog_at(1008, LV_KEY_RIGHT, 500);
  run();
  expect("a hold with 8 ms of no contact just after LET GO came up: Settings opens once, and only after the jog is let go for good",
         U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0 && sim.cue_n == cues + 1 &&
         sim.acted_first_us > sim.keys_up_us && sim.acted_first_us < sim.keys_up_us + 50 * MS);
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "Settings, hold left once more");
  expect_view(V_MENU, M_SETTINGS);
  // 8 ms of no contact before the 0.6 s are up do not end the press either: it is one press of
  // 0.8 s, a hold. (Until this was changed the first 0.3 s were taken for a click and the rest for
  // a second press: under a steady hold the highlight moved, and the hold then chose another row.)
  cues = sim.cue_n;
  int acts = sim.acted_n;
  sim.acted_first_us = 0;
  jog_at(300, LV_KEY_LEFT, 300);
  jog_at(608, LV_KEY_LEFT, 500);
  uint64_t went_down = sim.us + 300 * MS;
  run();
  snprintf(b, sizeof b, "0.3 s to the left, 8 ms of no contact, 0.5 s more: one hold. Nothing moves, LET GO comes up once, %.3f s after the jog first went down, "
           "and the menu is left (for Antenna Check) only when the jog is let go", (sim.cue_us - went_down) / 1e6);
  expect(b, U.view == V_CHECK && sim.cue_n == cues + 1 && sim.cue_view == V_MENU && sim.cue_sel == M_SETTINGS &&
         sim.cue_us >= went_down + 620 * MS && sim.cue_us <= went_down + 700 * MS && sim.acted_n == acts + 1 && sim.acted_first_us > sim.keys_up_us);
  hold_let_go(-1, LV_KEY_LEFT, T_HOLD, "Antenna Check, hold left, back to the menu");
  expect_view(V_MENU, M_CHECK);
  click_left(); click_left();
  expect_view(V_MENU, M_SETTINGS - 1);
  // The longest click there is shows no cue
  cues = sim.cue_n;
  press(LV_KEY_RIGHT, 550);
  expect("a click of 0.55 s moves, and LET GO does not come up", U.view == V_MENU && U.sel == M_SETTINGS && sim.cue_n == cues);
  // Taps are as they were
  tap_text("Settings");
  expect("a tap opens Settings as before, and shows no cue", U.view == V_SETTINGS && U.sel == 0 && sim.cue_n == cues);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
  antenna(14.2e6, 20, 60);                            // PORT 1 as this section found it
}

static void t_kept_held(void)
{
  char b[240];
  section("30. A hold that is not let go does nothing", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  // A running check. Sweeps go on behind a jog that is kept held; nothing else does.
  long r0 = sim.readings;
  hold_kept(LV_KEY_RIGHT, 4000, "Antenna Check, right");
  expect("MODE was not stepped, and the sweeps went on meanwhile", dt_mode == DT_MODE_BAND && sim.readings - r0 > 100);
  hold_kept(LV_KEY_LEFT, 4000, "Antenna Check, left");
  idle(1);
  check_reading("20m after both", 14.2e6, 1.20);

  // The erase confirmation there is in these screens: Saved Results asks DELETE? before it deletes.
  // (It is a key on the panel. The jog's select on that screen is COMPARE.)
  tap_key("SAVE"); expect_view(V_SAVED, -1);
  int saved = dt_saved_count();
  tap_key("DELETE");
  expect("a result saved, and DELETE tapped once: the key asks DELETE?", saved >= 1 && U.del_armed && says("DELETE?"));
  hold_kept(LV_KEY_RIGHT, 4000, "Saved Results asking DELETE?, right");
  hold_kept(LV_KEY_LEFT, 4000, "Saved Results asking DELETE?, left");
  expect("nothing was deleted, nothing compared, and the key still asks", dt_saved_count() == saved && U.del_armed && !U.cmp_seq && says("DELETE?"));
  tap_key("DELETE?");
  expect("the tap that confirms still deletes", dt_saved_count() == saved - 1);
  tap_key("MENU"); expect_view(V_MENU, M_SAVED);

  // The main menu: a screen that does not change by itself, so the picture can be compared whole
  click_right();
  expect_view(V_MENU, M_CAL);
  uint64_t before = golden_hash(sim.fb, sizeof sim.fb);
  hold_kept(LV_KEY_RIGHT, 4000, "main menu, Calibrate, right");
  expect("and the picture is, pixel for pixel, what it was before the press", golden_hash(sim.fb, sizeof sim.fb) == before);
  hold_kept(LV_KEY_LEFT, 4000, "main menu, Calibrate, left");
  expect("the same after that one", golden_hash(sim.fb, sizeof sim.fb) == before);
  hold_kept(LV_KEY_RIGHT, 60000, "main menu, Calibrate, right, a jog that sticks for a minute");
  expect("and after that one", golden_hash(sim.fb, sizeof sim.fb) == before);
  // Let go while the frame that takes the cue away is going out: too late all the same
  int cues = sim.cue_n, acts = sim.acted_n;
  press(LV_KEY_RIGHT, 2760);
  snprintf(b, sizeof b, "let go %.2f s after LET GO came up, while the frame that takes it away is going out: too late, nothing is done",
           (sim.keys_up_us - sim.cue_us) / 1e6);
  expect(b, sim.cue_n == cues + 1 && sim.keys_up_us > sim.cue_us + 2000 * MS && sim.keys_up_us < sim.cue_gone_us && sim.acted_n == acts &&
         golden_hash(sim.fb, sizeof sim.fb) == before);
  // After each of those the jog works as usual
  click_right(); expect_view(V_MENU, M_ADV);
  click_left(); expect_view(V_MENU, M_CAL);

  // Both directions at once tell nothing. (Whether this board can read so is not known.)
  cues = sim.cue_n; acts = sim.acted_n;
  sim_event(sim.us + 300 * MS, EV_KEYS, LV_KEY_LEFT | LV_KEY_RIGHT, 0);
  sim_event(sim.us + 1500 * MS, EV_KEYS, 0, 0);
  run();
  expect("both directions held together for 1.2 s: no cue, and nothing is done", sim.cue_n == cues && sim.acted_n == acts && golden_hash(sim.fb, sizeof sim.fb) == before);
  sim_event(sim.us + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
  sim_event(sim.us + 1200 * MS, EV_KEYS, LV_KEY_LEFT | LV_KEY_RIGHT, 0);
  sim_event(sim.us + 1700 * MS, EV_KEYS, 0, 0);
  uint64_t both = sim.us + 1200 * MS;
  run();
  snprintf(b, sizeof b, "held right, then left as well while LET GO shows: the hold is given up, the cue goes %.2f s later, and nothing is done",
           (sim.cue_gone_us - both) / 1e6);
  expect(b, sim.cue_n == cues + 1 && sim.cue_gone_us > both && sim.cue_gone_us < both + 400 * MS && sim.acted_n == acts &&
         golden_hash(sim.fb, sizeof sim.fb) == before);
  // A jog that bounces and is then kept held: the 8 ms is no release, and nothing is done
  acts = sim.acted_n;
  jog_at(300, LV_KEY_RIGHT, 700);
  jog_at(1008, LV_KEY_RIGHT, 3500);
  run();
  expect("held, 8 ms of no contact just after LET GO came up, held on for 3.5 s: nothing is done", sim.acted_n == acts && golden_hash(sim.fb, sizeof sim.fb) == before);

  // A list, a calibration step and a setting
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "main menu, Calibrate, let go in time");
  expect_view(V_CAL_SETUP, 0);
  hold_kept(LV_KEY_RIGHT, 3500, "list of ranges, right");
  hold_kept(LV_KEY_LEFT, 3500, "list of ranges, left");
  hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "list of ranges, let go in time");
  expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN);
  uint64_t avg_on = sim.avg_on_us;
  hold_kept(LV_KEY_RIGHT, 4000, "calibration step 1, right");
  hold_kept(LV_KEY_LEFT, 4000, "calibration step 1, left");
  expect("no step was measured, and the wizard is where it was", U.view == V_CAL_STEP && U.cal_step == 0 && sim.avg_on_us == avg_on && !sim.avg);
  antenna(14.2e6, 20, 60);
  hold_left(); hold_left(); expect_view(V_MENU, M_CAL);
  tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
  long calls = sim.flash_calls;
  hold_kept(LV_KEY_RIGHT, 4000, "Settings, Theme, right");
  hold_kept(LV_KEY_LEFT, 4000, "Settings, Theme, left");
  expect("the theme is the same and nothing was written to flash", DT_THEME_IDX == 0 && sim.flash_calls == calls);
  tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);

  // The jog held as the unit is switched on is not a press. (A real unit switched on with the jog
  // held to one side may never reach this firmware at all: the ROM loader starts instead.)
  static const int way[2] = {LV_KEY_RIGHT, LV_KEY_LEFT};
  for (int k = 0; k < 2; k++) {
    power_on();
    cues = sim.cue_n;
    jog_at(0, way[k], 5000);
    run();
    snprintf(b, sizeof b, "switched on with the jog held %s, and held for 5 s: it starts as usual, in Antenna Check on 20m, shows no cue and does nothing more",
             k ? "left" : "right");
    expect(b, U.active && U.view == V_CHECK && dt_band == 5 && dt_mode == DT_MODE_BAND && sim.cue_n == cues && sim.keys_up_us == 5000 * MS);
    hold_let_go(-1, LV_KEY_RIGHT, T_HOLD, "after that, let go and held right again");
    expect("and that hold steps MODE to CW", U.view == V_CHECK && dt_mode == DT_MODE_CW);
  }
}

//------------------------------------------------------------------------------
// A tap starts things as a hold does, and the rule is the same for it: not with
// the jog held. The port takes no new touch until the jog has read released for
// 20 ms on end (touch_check() in lv_input.c).
//------------------------------------------------------------------------------
// The jog held for 4.5 s, well past the 2 s of LET GO, and (x, y) tapped from `tap_ms` to `lift_ms`
// after the jog went down: all of it over before the jog is let go
static void tap_while_held(int mask, int x, int y, int tap_ms, int lift_ms)
{
  jog_at(300, mask, 4500);
  touch_at(300 + tap_ms, x, y, lift_ms - tap_ms);
  run();
}
// The band the unit starts on next time, as it is in flash
static int saved_band(void) { return (int)(((const config_t *)CONFIG_ADDR)->_reserved[2] & DT_BAND_MASK) - 1; }
static void t_tap_held(void)
{
  char b[240];
  int x = 0, y = 0;
  section("31. A tap is not taken while the jog is held", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  tap_key("MENU"); expect_view(V_MENU, M_CHECK);
  idle(1);

  // The main menu
  uint64_t before = golden_hash(sim.fb, sizeof sim.fb);
  int acts = sim.acted_n, cues = sim.cue_n;
  if (!find_text("Advanced", 0, &x, &y)) nothing_says("Advanced");
  tap_while_held(LV_KEY_RIGHT, x, y, 3500, 3900);
  expect("main menu, the jog held right for 4.5 s and Advanced tapped in the fourth second, LET GO long gone: nothing opens, and the picture is as it was",
         sim.cue_n == cues + 1 && sim.acted_n == acts && U.view == V_MENU && U.sel == M_CHECK && golden_hash(sim.fb, sizeof sim.fb) == before);
  tap_while_held(LV_KEY_LEFT, x, y, 3500, 3900);
  expect("the same with the jog held left", sim.cue_n == cues + 2 && sim.acted_n == acts && U.view == V_MENU && golden_hash(sim.fb, sizeof sim.fb) == before);
  tap_while_held(LV_KEY_RIGHT, x, y, 1200, 3900);
  expect("and with the finger put down while LET GO shows", sim.cue_n == cues + 3 && sim.acted_n == acts && U.view == V_MENU && golden_hash(sim.fb, sizeof sim.fb) == before);
  tap_text("Advanced");
  expect("the same tap with the jog let go opens Advanced", U.view == V_ADV && U.sel == 0);
  tap_key("MENU"); expect_view(V_MENU, M_ADV);
  // A tap that comes and goes while LET GO shows is not seen at all; the hold is what it was
  if (!find_text("Settings", 0, &x, &y)) nothing_says("Settings");
  jog_at(300, LV_KEY_RIGHT, T_HOLD); touch_at(1000, x, y, 300);
  run();
  expect("held right on Advanced and let go in time, with Settings tapped while LET GO shows: Advanced opens, Settings does not", U.view == V_ADV && U.sel == 0);
  tap_key("MENU"); expect_view(V_MENU, M_ADV);

  // A held jog that loses contact for a moment has not been let go: no tap is taken in that moment
  static const int gap_ms[] = {3, 6, 8, 11, 13, 16};
  acts = sim.acted_n;
  for (unsigned i = 0; i < sizeof gap_ms / sizeof gap_ms[0]; i++) {
    uint64_t t = sim.us, gap = t + (3800 + 7 * i) * MS;
    sim_event(t + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(t + 3300 * MS, EV_TOUCH, x, y);
    sim_event(gap, EV_KEYS, 0, 0);
    sim_event(gap + gap_ms[i] * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(t + 4600 * MS, EV_LIFT, 0, 0);
    sim_event(t + 5000 * MS, EV_KEYS, 0, 0);
    run();
  }
  expect("the jog held right, a finger put down on Settings, 3 to 16 ms of no contact in the jog, the finger lifted, the jog let go, six times over: nothing opens",
         sim.acted_n == acts && U.view == V_MENU && U.sel == M_ADV);

  // The finger first, and the jog pushed 1 or 2 ms after it, before the tap has been taken: it is
  // not taken then either. In the last four the jog bounces as it goes down: 1 ms of contact, none
  // for 3 to 12 ms, then held. The finger stays for 4 s and the jog for 3 s, past LET GO's wait,
  // so the one thing done is the tap: 20 ms after the jog was let go, or later.
  static const int bounce_ms[] = {0, 0, 3, 6, 9, 12};
  int waited = 0;
  cues = sim.cue_n;
  for (unsigned i = 0; i < sizeof bounce_ms / sizeof bounce_ms[0]; i++) {
    uint64_t d = (i == 1 ? 2 : 1) * MS;
    jog_then(d, LV_KEY_RIGHT);
    if (bounce_ms[i]) { jog_then(d + 1 * MS, 0); jog_then(d + (1 + bounce_ms[i]) * MS, LV_KEY_RIGHT); }
    jog_then(d + 3000 * MS, 0);
    sim.acted_first_us = 0;
    acts = sim.acted_n;
    tap_for(x, y, 4000);
    if (U.view == V_SETTINGS && sim.acted_first_us >= sim.keys_up_us + 19 * MS && sim.keys_down_us < sim.touch_since + 20 * MS) waited++;
    tap_key("MENU");
  }
  expect("a finger put down on Settings and the jog pushed 1 or 2 ms after it and held for 3 s, six times, four of them with a jog that bounces as it goes down: "
         "each time LET GO shows, and Settings opens only when the jog has been let go for 20 ms", waited == 6 && sim.cue_n == cues + 6 && U.view == V_MENU);

  // A finger that comes down while the jog is held and is still there when the jog is let go: the
  // tap is taken then. Until then nothing is done, and the sweeps go on behind the two.
  acts = sim.acted_n;
  uint64_t t0 = sim.us;
  sim_event(t0 + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
  sim_event(t0 + 3500 * MS, EV_TOUCH, x, y);
  run_until(t0 + 3800 * MS);
  long sweeps = sim.sweeps, readings = sim.readings;
  run_until(t0 + 6800 * MS);
  snprintf(b, sizeof b, "the jog held right and a finger put down on Settings 3.2 s later, both kept there for 3 s more: nothing is done, and the sweeps go on "
           "(%ld readings, %ld sweeps begun)", sim.readings - readings, sim.sweeps - sweeps);
  expect(b, sim.acted_n == acts && U.view == V_MENU && U.sel == M_SETTINGS && sim.readings - readings > 120 && sim.sweeps - sweeps <= 4);
  sim.acted_first_us = 0;
  sim_event(sim.us + 200 * MS, EV_KEYS, 0, 0);
  sim_event(sim.us + 1200 * MS, EV_LIFT, 0, 0);
  run();
  snprintf(b, sizeof b, "the jog let go, the finger still down: the tap is taken, and Settings opens %.3f s after the jog first reads released",
           (sim.acted_first_us - sim.key_up_read_us) / 1e6);
  expect(b, U.view == V_SETTINGS && U.sel == S_THEME && sim.acted_first_us >= sim.key_up_read_us + 19 * MS && sim.acted_first_us < sim.keys_up_us + 100 * MS);

  // A finger that rests on the panel through a hold is the tap it was when it came down, and no other
  if (!find_text("Theme", 0, &x, &y)) nothing_says("Theme");
  long calls = sim.flash_calls;
  touch_at(300, x, y, 6000); jog_at(3300, LV_KEY_RIGHT, T_HOLD);
  run();
  expect("a finger put down on Theme and left there for 6 s, the jog held right and let go meanwhile: the theme changed twice, once for the tap and once for the hold",
         U.view == V_SETTINGS && U.sel == S_THEME && DT_THEME_IDX == 2 && sim.flash_calls == calls + 4);
  hold_right(); hold_right(); hold_right();
  expect("three holds more, and the theme is the first again", DT_THEME_IDX == 0);
  // Touch calibration ends by writing the new touch map to flash (section 16). The jog, pushed at
  // any moment of it, leaves the map as it was: also as the finger lifts from the third cross.
  for (int i = 0; i < S_COUNT && U.sel != S_TOUCH; i++) click_right();
  expect_view(V_SETTINGS, S_TOUCH);
  uint64_t map = golden_hash(&config, sizeof config);
  calls = sim.flash_calls;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD);
  touch_three_crosses(2500);
  jog_at(2500 + 3000 + 400, LV_KEY_LEFT, 1500);
  run();
  expect("touch calibration, the three crosses touched and the jog pushed while the finger is still on the third: nothing is written, and the map is as it was",
         U.view == V_SETTINGS && U.sel == S_TOUCH && sim.flash_calls == calls && golden_hash(&config, sizeof config) == map &&
         port_said("Touch calibration") && sim.keys_down_us > sim.touch_since && sim.keys_down_us < sim.touch_since + 500 * MS);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // One thing is written to flash with no press of its own: the band picked with the arrows, 5 s
  // later, by the sweep that ends after that. Not while the jog is held: it waits for the jog.
  tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  idle(1);
  int band = dt_band;
  calls = sim.flash_calls;
  tap_key(DT_KEY_UP);
  expect("Antenna Check, the arrow steps from 20m to 17m; that is not saved at once", band == 5 && dt_band == 6 && sim.flash_calls == calls && saved_band() == 5);
  t0 = sim.us; sweeps = sim.sweeps;
  sim_event(t0 + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
  run_until(t0 + 12300 * MS);
  snprintf(b, sizeof b, "the jog held right from then on, for 12 s: %ld sweeps were begun behind it, and the band was not saved", sim.sweeps - sweeps);
  expect(b, sim.sweeps - sweeps >= 4 && dt_band == 6 && dt_mode == DT_MODE_BAND && sim.flash_calls == calls && saved_band() == 5);
  sim_event(sim.us + 100 * MS, EV_KEYS, 0, 0);
  run(); idle(2);
  expect("the jog let go: the band is saved after the next sweep", sim.flash_calls == calls + 2 && saved_band() == 6 && sim.flash_bad == 0);
  tap_key(DT_KEY_DOWN);
  run_until(sim.us + 8000 * MS);
  expect("back to 20m with the other arrow, and that is saved 5 s later as usual", dt_band == 5 && sim.flash_calls == calls + 4 && saved_band() == 5);

  // The erase confirmation (section 30): the tap that confirms it
  tap_key("SAVE"); expect_view(V_SAVED, -1);
  int saved = dt_saved_count();
  tap_key("DELETE");
  expect("a result saved, and DELETE tapped once: the key asks DELETE?", saved >= 1 && U.del_armed && find_key("DELETE?", &x, &y));
  acts = sim.acted_n;
  tap_while_held(LV_KEY_RIGHT, x, y, 3500, 3900);
  tap_while_held(LV_KEY_LEFT, x, y, 3500, 3900);
  expect("DELETE? tapped with the jog held right, then with it held left: nothing is deleted, and the key still asks",
         sim.acted_n == acts && dt_saved_count() == saved && U.del_armed && says("DELETE?"));
  tap_key("DELETE?");
  expect("the same tap with the jog let go deletes", dt_saved_count() == saved - 1);
  tap_key("MENU"); expect_view(V_MENU, M_SAVED);

  // A calibration step: MEASURE
  click_right(); hold_right(); expect_view(V_CAL_SETUP, 0);
  hold_right(); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN);
  if (!find_key("MEASURE", &x, &y)) nothing_says("MEASURE");
  uint64_t avg_on = sim.avg_on_us;
  acts = sim.acted_n;
  tap_while_held(LV_KEY_RIGHT, x, y, 3500, 3900);
  tap_while_held(LV_KEY_LEFT, x, y, 3500, 3900);
  expect("calibration step 1, MEASURE tapped with the jog held right, then left: no step is measured, and the wizard is where it was",
         sim.acted_n == acts && U.view == V_CAL_STEP && U.cal_step == 0 && sim.avg_on_us == avg_on && !sim.avg);
  tap_key("MEASURE");
  expect("the same tap with the jog let go measures the OPEN", U.view == V_CAL_STEP && U.cal_step == 1 && sim.avg_on_us > sim.keys_up_us && about(sim.avg_took_us, 201 * 2 * 0.0123));
  antenna(14.2e6, 20, 60);                            // PORT 1 as this section found it
  hold_left(); hold_left(); expect_view(V_MENU, M_CAL);
}

//------------------------------------------------------------------------------
// The edges of a hold, on Settings > Theme: there the hold that selects changes
// the theme and saves it, and the one that goes back leaves for the main menu.
//------------------------------------------------------------------------------
static void t_hold_edges(void)
{
  char b[400];
  section("32. The edges of a hold", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  tap_key("MENU"); tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
  uint64_t cfg = golden_hash(&config, sizeof config);

  // A jog that was held past the 2 s has not been let go by losing contact for a moment. When it
  // is let go for good, nothing is done. (The gap falls differently between two readings each time.)
  static const int gap_ms[] = {3, 6, 8, 11, 13, 16};
  int cues = sim.cue_n, acts = sim.acted_n;
  for (unsigned i = 0; i < sizeof gap_ms / sizeof gap_ms[0]; i++) {
    int first = 3200 + 7 * (int)i;
    jog_at(300, LV_KEY_RIGHT, first);
    jog_at(300 + first + gap_ms[i], LV_KEY_RIGHT, 900);
    run();
  }
  expect("held right for 3.2 s, 3 to 16 ms of no contact, held 0.9 s more and let go, six times over: LET GO came up once each time, and nothing was done",
         sim.cue_n == cues + 6 && sim.acted_n == acts && U.view == V_SETTINGS && U.sel == S_THEME && golden_hash(&config, sizeof config) == cfg);

  // A press that begins one way and goes over to the other with no "released" between is neither
  // hold. Let go before the 0.6 s are up it is a click, as it always was; after, it is nothing.
  int other = 0;
  cues = sim.cue_n;
  for (int ms = 600; ms <= 700; ms += 10) {
    uint64_t t = sim.us + 300 * MS;
    sim_event(t, EV_KEYS, LV_KEY_LEFT, 0);
    sim_event(t + 100 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(t + ms * MS, EV_KEYS, 0, 0);
    run();
    other += U.view != V_SETTINGS || golden_hash(&config, sizeof config) != cfg;
    if (U.view != V_SETTINGS) { tap_text("Settings"); }
  }
  expect("left for 0.1 s, then right, let go 0.60 to 0.70 s after it began, eleven times: never back, never select, and LET GO never comes up",
         !other && sim.cue_n == cues && U.view == V_SETTINGS);
  acts = sim.acted_n;
  sim_event(sim.us + 300 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
  sim_event(sim.us + 600 * MS, EV_KEYS, LV_KEY_LEFT, 0);
  sim_event(sim.us + 1800 * MS, EV_KEYS, 0, 0);
  run();
  expect("right for 0.3 s, then left for 1.2 s: no cue, and nothing is done", sim.cue_n == cues && sim.acted_n == acts && U.view == V_SETTINGS);
  for (int i = 0; i < S_COUNT && U.sel != S_THEME; i++) click_right();
  expect_view(V_SETTINGS, S_THEME);

  // Let go as the 2 s run out: one press for every millisecond from 2.59 to 2.67 s. Each either
  // selects, and then only after the jog has read released for 20 ms on end, the first of those
  // readings no later than 1.985 s after LET GO came up; or it does nothing at all.
  int chose = 0, nothing = 0, wrong = 0, longest = 0, shortest = 0;
  for (int ms = 2590; ms <= 2670; ms++) {
    int theme = DT_THEME_IDX;
    long calls = sim.flash_calls;
    cues = sim.cue_n; acts = sim.acted_n;
    sim.acted_first_us = 0;
    jog_at(300, LV_KEY_RIGHT, ms);
    run();
    uint64_t did = sim.acted_first_us;
    if (sim.cue_n == cues + 1 && sim.acted_n == acts && U.view == V_SETTINGS && DT_THEME_IDX == theme && sim.flash_calls == calls) {
      if (!nothing++) shortest = ms;
    } else if (sim.cue_n == cues + 1 && U.view == V_SETTINGS && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT && sim.flash_calls == calls + 2 &&
               did > sim.keys_up_us && did >= sim.key_up_read_us + 19 * MS && sim.key_up_read_us <= sim.cue_us + 1985 * MS) {
      chose++; longest = ms;
    } else if (!wrong++) printf("       a press of %d ms: neither of the two\n", ms);
  }
  snprintf(b, sizeof b, "held right for 2.590 to 2.670 s, 81 presses a millisecond apart: %d selected, each 19 ms or more after the jog first read released "
           "and that within 1.985 s of LET GO (the longest %.3f s); %d did nothing at all (the shortest %.3f s); %d did anything else",
           chose, longest / 1e3, nothing, shortest / 1e3, wrong);
  expect(b, chose >= 10 && nothing >= 10 && !wrong && chose + nothing == 81);
  for (int i = 0; i < DT_THEME_COUNT && DT_THEME_IDX; i++) hold_right();
  expect("the theme is the first again", DT_THEME_IDX == 0);

  // A jog that bounces as it is let go: held for 0.9 s, let go while LET GO shows, down again 3 to
  // 18 ms later for 4 to 16 ms. Whether a reading falls into the bounce or between two is for the
  // clock to decide. Either way the hold selects once, when the jog has been let go for the last
  // time, and not while it reads held or has read released for less than 20 ms (sim_watch counts).
  static const int again_ms[] = {3, 6, 9, 12, 15, 18}, for_ms[] = {4, 8, 12, 16};
  int once = 0, in_bounce = 0, combos = 0, held0 = sim.acted_held, early0 = sim.acted_early;
  for (unsigned i = 0; i < sizeof again_ms / sizeof again_ms[0]; i++)
    for (unsigned k = 0; k < sizeof for_ms / sizeof for_ms[0]; k++, combos++) {
      int theme = DT_THEME_IDX;
      cues = sim.cue_n;
      sim.acted_first_us = 0;
      jog_at(300, LV_KEY_RIGHT, 900);
      jog_at(300 + 900 + again_ms[i], LV_KEY_RIGHT, for_ms[k]);
      uint64_t last_up = sim.us + (uint64_t)(300 + 900 + again_ms[i] + for_ms[k]) * MS;
      run();
      once += sim.cue_n == cues + 1 && U.view == V_SETTINGS && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT;
      in_bounce += sim.acted_first_us <= last_up;
    }
  snprintf(b, sizeof b, "held right for 0.9 s, let go, and down again 3 to 18 ms later for 4 to 16 ms, %d ways: %d times the theme changed once; %d times "
           "anything was done before the jog was let go for the last time; %d times with the jog read as held, %d times before it had read released for 19 ms",
           combos, once, in_bounce, sim.acted_held - held0, sim.acted_early - early0);
  expect(b, combos == 24 && once == 24 && !in_bounce && sim.acted_held == held0 && sim.acted_early == early0);
  for (int i = 0; i < DT_THEME_COUNT && DT_THEME_IDX; i++) hold_right();
  expect("the theme is the first again", DT_THEME_IDX == 0);

  // Both directions read together for the length of a click. It is taken as a click to the right,
  // as it always was. (Whether this board can read so is not known. Held on, it is nothing: section 30.)
  cues = sim.cue_n; acts = sim.acted_n;
  sim_event(sim.us + 300 * MS, EV_KEYS, LV_KEY_LEFT | LV_KEY_RIGHT, 0);
  sim_event(sim.us + 420 * MS, EV_KEYS, 0, 0);
  run();
  expect("both directions together for 0.12 s: one click to the right, one row down, and no cue",
         U.view == V_SETTINGS && U.sel == S_THEME + 1 && sim.cue_n == cues && sim.acted_n == acts + 1 && golden_hash(&config, sizeof config) == cfg);
  click_left(); expect_view(V_SETTINGS, S_THEME);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // Cable Check, where a click of the jog steps the cable type and saves it. A steady hold that
  // loses contact for 6 ms is still that hold: no click is made of its first part, so the cable
  // type stays and nothing is written to flash, and MEASURE runs when the jog is let go.
  tap_text("Cable Check"); expect_view(V_CABLE, -1);
  attach(DEV_OPEN);
  static const int lost_ms[] = {150, 300, 450};
  for (unsigned i = 0; i < sizeof lost_ms / sizeof lost_ms[0]; i++) {
    int coax = DT_COAX_IDX;
    long calls = sim.flash_calls, caps = sim.captures, sweeps = sim.sweeps;
    cues = sim.cue_n;
    sim.acted_first_us = 0;
    jog_at(300, LV_KEY_RIGHT, lost_ms[i]);
    jog_at(300 + lost_ms[i] + 6, LV_KEY_RIGHT, 1500 - lost_ms[i] - 6);
    run();
    snprintf(b, sizeof b, "Cable Check, held right for 1.5 s with 6 ms of no contact %d ms in: the cable type stays %s, nothing is written to flash, LET GO "
             "comes up once, and the cable is measured after the jog is let go", lost_ms[i], dt_coax[coax].name);
    expect(b, U.view == V_CABLE && DT_COAX_IDX == coax && sim.flash_calls == calls && sim.cue_n == cues + 1 && sim.acted_first_us > sim.keys_up_us &&
           sim.captures - caps >= 201 && (U.cab.flags & DT_CABLE_VALID));
    (void)sweeps;
  }
  antenna(14.2e6, 20, 60);                            // PORT 1 as this section found it
  tap_key("MENU"); expect_view(V_MENU, M_CABLE);
}

static void t_jog_wording(void)
{
  char b[240];
  section("33. What the screens say about the jog", SAVED_KEPT);
  antenna(14.2e6, 20, 60);
  expect("it starts in Antenna Check on 20m, calibrated", U.view == V_CHECK && dt_band == 5 && dt_cal_ok());
  idle(1);
  // (Until V0.2 these were the H4's words: MODE (TAP OR PUSH), "Push the jog", "Roll the jog", "Hold the push")
  expect("Antenna Check's MODE row says how it is stepped on this unit: tap, or hold right", says("MODE (TAP OR HOLD RIGHT)") && !sim.txt_bad);
  tap(40, 8); expect_view(V_HELP, -1);
  expect("its help page: hold the jog right or tap MODE; click the jog to nudge the TARGET",
         says("Hold the jog right or tap MODE for the next mode. Click the jog to nudge the TARGET, or tap it to type a frequency; RESET there puts it back."));
  expect("all of that page shows", !dt_help_clipped && !sim.txt_bad);
  shot("help_check");
  tap_key("BACK"); expect_view(V_CHECK, -1);
  tap_key("MENU"); tap_text("SWR Chart"); expect_view(V_CHART, -1);
  idle(1);
  expect("the chart's note: Jog moves the marker. Hold right: next chart", says("Jog moves the marker. Hold right: next chart") && !sim.txt_bad);
  shot("chart_note");
  hold_right();
  expect("and holding right is the next chart, Smith", U.view == V_CHART && U.chart == DT_CHART_SMITH);
  tap(40, 8); expect_view(V_HELP, -1);
  expect("the charts' help page: click the jog to move the marker, hold it right for the next chart",
         says("Click the jog to move the marker or tap the chart; its readings are at the top.") && says("Hold the jog right or press CHART for the next chart."));
  expect("all of that page shows", !dt_help_clipped && !sim.txt_bad);
  shot("help_chart");
  tap_key("BACK"); tap_key("MENU"); tap_text("Advanced"); expect_view(V_ADV, 0);
  tap(40, 8); expect_view(V_HELP, -1);
  expect("the Advanced help page: hold the jog left, or press MENU, to return", says("Hold the jog left, or press MENU, to return to the main menu."));
  expect("all of that page shows", !dt_help_clipped && !sim.txt_bad);
  shot("help_advanced");
  hold_left(); expect_view(V_ADV, 0);                 // as it says
  hold_left(); expect_view(V_MENU, M_ADV);
  // Every help page there is, whether or not this script opens it
  int pages = 0;
  const char *found = NULL, *in = NULL;
  for (int v = 0; v < 256; v++) {
    const char *page = dt_help_text((uint8_t)v);
    if (!page) continue;
    pages++;
    if (!found && (found = jog_wording(page)) != NULL) in = page;
  }
  for (unsigned i = 0; i < sizeof dt_menu_notes / sizeof dt_menu_notes[0]; i++) if (!found && (found = jog_wording(dt_menu_notes[i])) != NULL) in = dt_menu_notes[i];
  for (unsigned i = 0; i < sizeof dt_adv_notes / sizeof dt_adv_notes[0]; i++) if (!found && (found = jog_wording(dt_adv_notes[i])) != NULL) in = dt_adv_notes[i];
  snprintf(b, sizeof b, "none of the %d help pages and none of the menus' notes tells of a push, a roll or a jog that keeps going%s%s%s%.60s",
           pages, found ? ": \"" : "", found ? found : "", found ? "\" in: " : "", found ? in : "");
  expect(b, pages >= 10 && !found);
  // Nor do they tell of things other units have and this one does not: a brightness setting, an
  // SD card, ports marked CH0 and CH1
  static const char *const not_here[] = {"brightness", "SD ", "SD.", "CH0", "CH1"};
  const char *other = NULL;
  for (unsigned i = 0; i < sizeof dt_menu_notes / sizeof dt_menu_notes[0]; i++)
    for (unsigned k = 0; k < sizeof not_here / sizeof not_here[0]; k++) if (strstr(dt_menu_notes[i], not_here[k])) other = not_here[k];
  expect("the note under the main menu's Settings row names what Settings has on this unit",
         !strcmp(dt_menu_notes[M_SETTINGS], "Theme, which way up the screen is, jog direction, touch calibration, reference and ITU region."));
  snprintf(b, sizeof b, "none of the menu's notes tells of a brightness setting, an SD card or a port called CH0%s%s", other ? ": " : "", other ? other : "");
  expect(b, !other);
  click_right(); expect_view(V_MENU, M_SETTINGS);
  expect("that note is on the screen with the highlight on Settings, all of it on the panel", says(dt_menu_notes[M_SETTINGS]) && !sim.txt_bad);
  shot("menu_settings_note");
  click_left(); expect_view(V_MENU, M_ADV);
  tap_text("Advanced"); tap_text("Coax Test"); expect_view(V_COAXT, -1);
  hold_right();
  expect("Coax Test's first step names the port as the case does: PORT 1, not CH0",
         U.cx_step == 1 && says("Connect the cable to PORT 1 and leave the far end open, with nothing on it. Then press MEASURE.") && !says("CH0") && !sim.txt_bad);
  shot("coax_test_open");
  hold_left(); hold_left(); hold_left(); expect_view(V_MENU, M_ADV);
  // And every screen this script has saved a picture of (shot() looks at each as it is saved)
  snprintf(b, sizeof b, "nor does any of the %d screens saved so far%s%.60s", golden_n, sim.jog_words ? ": first " : "", sim.jog_words ? sim.jog_words_s : "");
  expect(b, golden_n > 70 && !sim.jog_words);
}

// With the picture turned half a turn (Settings > Screen) the jog's two directions change places,
// so that each still does what the picture shows on that side. dt_ui.c turns the clicks; the port
// turns the holds (key_let_go() in lv_input.c). Settings > Jog direction is something else: it
// swaps the two clicks and leaves the holds alone.
static int click_went(void (*click)(void))            // +1: the highlight went one row down the list; -1: one row up
{
  int from = U.sel;
  click();
  int by = (U.sel - from + S_COUNT) % S_COUNT;
  return by == 1 ? 1 : by == S_COUNT - 1 ? -1 : 0;
}
static const char *hold_did(void (*hold)(void))       // on the Theme row of Settings
{
  int theme = DT_THEME_IDX;
  hold();
  return U.view == V_SETTINGS && DT_THEME_IDX != theme ? "select" : U.view == V_MENU && DT_THEME_IDX == theme ? "back" : "?";
}
static void t_jog_turned(void)
{
  section("34. The jog with the picture turned, and with its direction reversed", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  printf("       what each does:           click right  click left   hold right   hold left\n");
  for (int turned = 0; turned < 2; turned++)
    for (int reversed = 0; reversed < 2; reversed++) {
      char b[240];
      const char *is = turned ? "turned" : "upright", *jog = reversed ? "reversed" : "normal";
      // Into Settings and through its rows by touch, which follows the picture whichever way up it is
      tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
      if (((DT_CFG_FLAGS & DT_FLAG_ROT_ALT) != 0) != turned) tap_text("Screen");
      if (((DT_CFG_FLAGS & DT_FLAG_JOG_REV) != 0) != reversed) tap_text("Jog direction");
      snprintf(b, sizeof b, "picture %s, jog direction %s", is, jog);
      expect(b, U.view == V_SETTINGS && sim.rot_alt == turned && ((DT_CFG_FLAGS & DT_FLAG_ROT_ALT) != 0) == turned &&
             ((DT_CFG_FLAGS & DT_FLAG_JOG_REV) != 0) == reversed);
      int right = click_went(click_right), left = click_went(click_left);
      for (int i = 0; i < S_COUNT && U.sel != S_THEME; i++) { if (right < 0) click_right(); else click_left(); }
      expect_view(V_SETTINGS, S_THEME);
      const char *hold_r = hold_did(hold_right);
      if (U.view == V_MENU) tap_text("Settings");
      const char *hold_l = hold_did(hold_left);
      if (U.view != V_MENU) tap_key("MENU");
      expect_view(V_MENU, M_SETTINGS);
      printf("       %-8s jog %-12s  %-12s %-12s %-12s %s\n", is, jog, right > 0 ? "down" : right < 0 ? "up" : "?", left > 0 ? "down" : left < 0 ? "up" : "?", hold_r, hold_l);
      // The side of the picture a physical direction is on: its own when upright, the other when turned
      snprintf(b, sizeof b, "%s, jog %s: a click %s moves down the list and a click %s up", is, jog, turned != reversed ? "left" : "right", turned != reversed ? "right" : "left");
      expect(b, right == (turned != reversed ? -1 : 1) && left == -right);
      snprintf(b, sizeof b, "%s, jog %s: holding %s selects and holding %s goes back: right and left as the picture shows them", is, jog,
               turned ? "left" : "right", turned ? "right" : "left");
      expect(b, !strcmp(turned ? hold_l : hold_r, "select") && !strcmp(turned ? hold_r : hold_l, "back"));
    }
}

// The eraser file (sh compile.sh eraser) is these same sources built with LV_ERASE_ONLY. check_lv.sh
// builds the simulator a second time with that flag, and main() then runs this in place of the script.
// The HF range calibrated from the main menu, by taps. PORT 1 is left with the LOAD on.
static void calibrate_hf_by_taps(void)
{
  tap_text("Calibrate"); tap_text("HF all bands"); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD); tap_key("MEASURE");
}

//------------------------------------------------------------------------------
// No save to flash is begun with the jog held (plan, section 3, rule 1). Most
// saves follow a press that was let go. Two do not: the settings written at the
// very first start, and the calibration written after its last step, which
// measures for 5 s without reading the jog.
//------------------------------------------------------------------------------
static void t_save_held(void)
{
  char b[400];
  int kx = 0, ky = 0;
  section("35. Nothing is saved with the jog held", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  // A new unit switched on with the jog held (a section starts with the unit switched on, jog let
  // go: so once more, erased again)
  static const int way[2] = {LV_KEY_RIGHT, LV_KEY_LEFT};
  for (int k = 0; k < 2; k++) {
    sim_flash_writable(1);
    memset(SIM_FLASH, 0xFF, SIM_FLASH_SIZE);
    sim_flash_writable(0);
    long calls = sim.flash_calls;
    power_on();
    jog_at(0, way[k], 6000);
    run_until(5000 * MS);
    snprintf(b, sizeof b, "a new unit switched on with the jog held %s: 5 s on it shows the main menu, and has written nothing to flash", k ? "left" : "right");
    expect(b, U.active && U.view == V_MENU && U.sel == M_CAL && sim.flash_calls == calls && flash_blank(LV_FLASH_BASE, STORE_SIZE));
    run();
    idle(2);
    expect("nor when the jog is let go: the settings wait for the next save", sim.flash_calls == calls && flash_blank(LV_FLASH_BASE, STORE_SIZE));
    tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
    hold_right();
    expect("a setting changed after that: it is saved, and what the first start would have saved with it",
           DT_THEME_IDX == 1 && sim.flash_calls == calls + 2 && !memcmp((const void *)CONFIG_ADDR, &config, sizeof config) && (DT_CFG_FLAGS & DT_FLAG_IMPORTED));
    off_on();
    expect("off and on: the main menu in that theme, and nothing more is written", U.view == V_MENU && DT_THEME_IDX == 1 && sim.flash_calls == calls + 2);
  }

  // A setting. The hold that changes it is acted on with the jog let go, and its save asks the jog
  // once more, 20 ms long (config_save). The jog is pushed again 21 to 68 ms after it was let go,
  // for 0.1 s. Soon enough, that push is still part of the hold, which then acts when it ends, and
  // saves. Later, it comes in the 20 ms before the save: the setting changes and is not saved.
  // Later still, the save had begun before it. No save is begun with the jog down. (The push itself
  // is not read as a click: it is over before the screen has been drawn in its new colours.)
  tap_text("Settings"); expect_view(V_SETTINGS, S_THEME);
  int theme0 = DT_THEME_IDX, changed = 0, kept = 0, written = 0, ways = 0, jog0 = sim.flash_jog;
  int first_kept = 0, last_kept = 0;
  for (int again = 21; again <= 68; again++, ways++) {
    int theme = DT_THEME_IDX;
    long calls = sim.flash_calls;
    jog_at(300, LV_KEY_RIGHT, 900);
    jog_at(300 + 900 + again, LV_KEY_RIGHT, 100);
    run();
    changed += U.view == V_SETTINGS && U.sel == S_THEME && DT_THEME_IDX == (theme + 1) % DT_THEME_COUNT;
    written += sim.flash_calls == calls + 2 && !memcmp((const void *)CONFIG_ADDR, &config, sizeof config);
    if (sim.flash_calls == calls) { kept++; last_kept = again; if (!first_kept) first_kept = again; }
  }
  snprintf(b, sizeof b, "Theme changed by a hold, and the jog pushed again 21 to 68 ms after it was let go, %d ways: %d times the theme changed once; "
           "%d times it was saved; %d times not, the jog having gone down in the 20 ms before the save (pushed %d to %d ms after it was let go)",
           ways, changed, written, kept, first_kept, last_kept);
  expect(b, ways == 48 && changed == 48 && written + kept == 48 && kept >= 10 && written >= 10 && kept == last_kept - first_kept + 1);
  expect("no erase and no write was begun with the jog down", sim.flash_jog == jog0);
  while (DT_THEME_IDX != theme0) hold_right();
  expect("the next change of the setting is saved, and what was not saved before with it", !memcmp((const void *)CONFIG_ADDR, &config, sizeof config));
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);

  // A calibration. The jog goes down 2.5 s after MEASURE is tapped for the last part, while that
  // part is being measured, and stays down. The step is measured whole (nothing reads the jog
  // then); LET GO comes up as it ends; 2 s later the jog is still held, and nothing is saved.
  tap_text("Calibrate"); expect_view(V_CAL_SETUP, 0);
  tap_text("HF all bands"); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD);
  expect("OPEN and SHORT measured: step 3 of 3", U.view == V_CAL_STEP && U.cal_step == 2);
  long calls = sim.flash_calls;
  int cues = sim.cue_n, saves = sim.cue_saves;
  uint64_t t0 = sim.us;
  jog_at(2500, LV_KEY_RIGHT, 9000);
  sim.latch_arm = LATCH_CUE;
  tap_key("MEASURE");
  uint64_t step_end = sim.avg_on_us + sim.avg_took_us;
  snprintf(b, sizeof b, "the jog pushed right %.1f s into the measuring of the LOAD and kept there: the step is measured whole, LET GO comes up %.3f s after its "
           "last reading, and %.2f s after that, the jog still held, the screen says Not saved",
           (t0 + 2500 * MS - sim.avg_on_us) / 1e6, (sim.cue_us - step_end) / 1e6, (sim.cue_gone_us - sim.cue_us) / 1e6);
  expect(b, U.view == V_CAL_DONE && about(sim.avg_took_us, 201 * 2 * 0.0123) && t0 + 2500 * MS > sim.avg_on_us && t0 + 2500 * MS < step_end &&
         sim.cue_n == cues + 1 && sim.cue_saves == saves + 1 && sim.cue_us >= step_end && sim.cue_us < step_end + 100 * MS &&
         sim.cue_gone_us >= sim.cue_us + 2000 * MS && sim.cue_gone_us <= sim.cue_us + 2400 * MS && sim.cue_gone_us < sim.keys_up_us);
  expect("nothing was written to flash: there is no calibration in the slot", sim.flash_calls == calls && !get_properties(0) && sim.flash_jog == 0);
  expect("the screen says why, and what to do", U.cal_save_bad == DT_CAL_SAVE_HELD && says("Not saved") && says("Measured, but the jog was held") &&
         says("Nothing is saved while the jog is held. The calibration works until you switch off. "
              "To save it, let go of the jog, press REDO and measure the three parts again.") && !says("GitHub") && find_key("REDO", &kx, &ky));
  expect("the picture kept as the cue came up is step 3, the measuring over, with one bar where the keys were", kept_says("STEP 3 OF 3") && kept_cue(DT_THEME_IDX));
  shot_latch("let_go_cal_save");
  shot("cal_not_saved_jog_held");
  expect("the calibration is in use until the unit is switched off", dt_cal_ok() && cal_frequency0 == 1500000 && cal_frequency1 == 31000000);
  int acts = sim.acted_n;
  idle(3);
  expect("the jog let go at last: that does nothing", U.view == V_CAL_DONE && sim.acted_n == acts && !key_wait_up);

  // REDO, and the same again, the jog let go about a second after LET GO comes up: saved then
  tap_key("REDO"); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD);
  cues = sim.cue_n; saves = sim.cue_saves;
  for (int ms = 6900; ms <= 7000; ms += 100) {      // (twice: REDO from the Calibrated screen for the second)
    calls = sim.flash_calls;
    t0 = sim.us;
    jog_at(2500, way[ms == 7000], ms - 2500);
    tap_key("MEASURE");
    step_end = sim.avg_on_us + sim.avg_took_us;
    snprintf(b, sizeof b, "the jog pushed while the LOAD is measured and let go %.2f s after LET GO came up: the calibration is saved, beginning %.3f s after "
             "the jog was let go", (sim.keys_up_us - sim.cue_us) / 1e6, (sim.flash_begin_us - sim.keys_up_us) / 1e6);
    expect(b, U.view == V_CAL_DONE && !U.cal_save_bad && says("Calibrated") && sim.flash_calls == calls + 2 && get_properties(0) &&
           sim.cue_us >= step_end && sim.keys_up_us > sim.cue_us + 300 * MS && sim.keys_up_us < sim.cue_us + 1900 * MS &&
           sim.flash_begin_us >= sim.keys_up_us + 19 * MS && sim.flash_begin_us < sim.keys_up_us + 40 * MS && sim.flash_jog == 0 && !sim.cue_up && !cue_showing());
    if (ms == 7000) break;
    tap_key("REDO"); expect_view(V_CAL_STEP, -1);
    attach(DEV_OPEN); tap_key("MEASURE");
    attach(DEV_SHORT); tap_key("MEASURE");
    attach(DEV_LOAD);
  }
  expect("LET GO came up for each of the two, and for nothing else", sim.cue_n == cues + 2 && sim.cue_saves == saves + 2);
  expect("the jog is listened to after that: a hold right is the main key of the Calibrated screen", !key_wait_up);
  antenna(14.2e6, 20, 60);
  hold_right(); expect_view(V_CHECK, -1);
  idle(2);
  check_reading("the whole range of that calibration", 14.2e6, 1.20);

  // A saved result is one write of the results sector. SAVE is taken with the jog let go, as every
  // action is; a jog that goes down in the 20 ms after that stops the write.
  tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(2);
  tap_key("SAVE"); expect_view(V_SAVED, 0);
  expect("20m, SAVE: one result saved", dt_saved_count() == 1);
  calls = sim.flash_calls;
  uint64_t results = golden_hash((const void *)RESULTS_ADDR, DT_RESULTS_SIZE);
  sim_event(sim.us + 1 * MS, EV_KEYS, LV_KEY_RIGHT, 0);
  int at = dt_saved_add();                            // what the SAVE key does
  expect("a second one asked for as the jog goes down, read released once and held 5 ms later: nothing is written, and the one result is as it was",
         at == 1 && dt_saved_count() == 1 && sim.flash_calls == calls && sim.key_read == LV_KEY_RIGHT &&
         golden_hash((const void *)RESULTS_ADDR, DT_RESULTS_SIZE) == results);
  sim_event(sim.us + 300 * MS, EV_KEYS, 0, 0);
  run();
  expect_view(V_SAVED, 0);

  // After the console's `erase` nothing is saved until the unit is switched off (section 21). A
  // calibration made then says so, and not that flash did not keep it
  tap_key("MENU"); tap_text("Calibrate"); tap_text("HF all bands"); expect_view(V_CAL_STEP, -1);
  int done = console_erase();
  calls = sim.flash_calls;
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD); tap_key("MEASURE");
  expect("erase, then a calibration: Not saved, with the reason, and nothing was written",
         done == 1 && U.view == V_CAL_DONE && U.cal_save_bad == DT_CAL_SAVE_OFF && says("Not saved") && says("Measured, but saving is off") &&
         says("The erase command cleared the saved data, and nothing is saved until you switch off and on. The calibration works until then.") &&
         sim.flash_calls == calls && flash_blank(LV_FLASH_BASE, STORE_SIZE));
  shot("cal_not_saved_erased");
  antenna(14.2e6, 20, 60);
  off_on();
  expect("off and on: a new unit", U.view == V_MENU && U.sel == M_CAL && says("START HERE"));
}

//------------------------------------------------------------------------------
// Hold left on the main menu is Antenna Check. What the unit sweeps by then need
// not be the band it names: a band with no calibration may have been picked, a
// calibration begun and left, or one finished. Antenna Check must not show any
// of those under the band's name.
//------------------------------------------------------------------------------
// Is the sweep the one Antenna Check makes of band `b`: its range with half a band each side?
static int sweeps_band(int b)
{
  freq_t lo, hi;
  dt_view_range(b, &lo, &hi);
  return dt_band == b && frequency0 == lo && frequency1 == hi;
}
static void t_back_to_check(void)
{
  section("36. Back from the menu is the band's own Antenna Check", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  antenna(14.2e6, 20, 60);
  calibrate_hf_by_taps();
  antenna(14.2e6, 20, 60);
  expect("a new unit, calibrated for HF, no band chosen yet", U.view == V_CAL_DONE && !U.cal_save_bad && dt_band < 0 && get_properties(0));
  hold_left(); expect_view(V_MENU, M_CHECK);

  // No band: a calibration begun for another range, and left
  tap_text("Calibrate"); tap_text("VHF / UHF"); expect_view(V_CAL_STEP, -1);
  expect("Calibrate, VHF / UHF: the sweep is 45 to 475 MHz, with no calibration on", frequency0 == 45000000 && frequency1 == 475000000 && !dt_cal_ok());
  hold_left(); expect_view(V_CAL_SETUP, 1);
  expect("left with hold left: the HF calibration and its range are back", dt_cal_ok() && frequency0 == 1500000 && frequency1 == 31000000 && sweep_points == 201);
  hold_left(); expect_view(V_MENU, M_CAL);
  expect("the menu does not say NO CAL, nor that Calibrate is needed", !says("NO CAL") && !says("NEEDED") && !says("START HERE") && says("CAL OK"));
  hold_left(); expect_view(V_CHECK, -1);
  idle(2);
  check_reading("hold left on the menu: Antenna Check, the whole calibrated range", 14.2e6, 1.20);

  // A band
  tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  expect("20m: 13.825 to 14.525 MHz", sweeps_band(5) && frequency0 == 13825000 && frequency1 == 14525000);

  // 1. A band with no calibration is picked, and Calibrate left by hold left, twice
  tap_key("BAND"); tap_text("VHF / UHF"); tap_text("2m");
  expect("2m has no calibration: Calibrate opens, with VHF / UHF picked. The status bar says NO CAL, and the sweep is 2m's", U.view == V_CAL_SETUP && U.sel == 1 &&
         says("NO CAL") && !dt_cal_ok() && sweeps_band(11));
  hold_left(); expect_view(V_MENU, M_CAL);
  expect("the menu names 2m, and says NO CAL", says("2m") && says("NO CAL") && sweeps_band(11));
  hold_left(); expect_view(V_CHECK, -1);
  idle(1);
  expect("hold left on the menu: Antenna Check on 2m, sweeping 2m, and saying it is not calibrated",
         sweeps_band(11) && !dt_cal_ok() && says("2m") && says("NO CAL") && says("BAND NOT CALIBRATED") && !says("CAL OK"));
  tap_key("BAND"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m again", 14.2e6, 1.20);

  // 2. A calibration begun and left
  tap_key("MENU"); tap_text("Calibrate"); tap_text("VHF / UHF"); expect_view(V_CAL_STEP, -1);
  expect("Calibrate, VHF / UHF, with 20m in use: the sweep is 45 to 475 MHz", frequency0 == 45000000 && frequency1 == 475000000 && !dt_cal_ok() && dt_band == 5);
  attach(DEV_OPEN); tap_key("MEASURE");
  expect("the OPEN measured: step 2 of 3", U.view == V_CAL_STEP && U.cal_step == 1);
  antenna(14.2e6, 20, 60);
  hold_left(); expect_view(V_CAL_SETUP, 1);
  expect("left with hold left: 20m's range and calibration are back", sweeps_band(5) && dt_cal_ok());
  hold_left(); expect_view(V_MENU, M_CAL);
  idle(1);
  expect("the menu says CAL OK, and not that Calibrate is needed", says("CAL OK") && !says("NO CAL") && !says("NEEDED") && says("20m"));
  hold_left(); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("hold left on the menu after that: 20m", 14.2e6, 1.20);
  expect("and it is 20m that is swept", sweeps_band(5));

  // 3. A calibration finished, and its last screen left by hold left
  tap_key("MENU");
  calibrate_hf_by_taps();
  antenna(14.2e6, 20, 60);
  expect("HF calibrated again, with 20m in use: the sweep is still the calibration's, 1.5 to 31 MHz",
         U.view == V_CAL_DONE && !U.cal_save_bad && dt_band == 5 && frequency0 == 1500000 && frequency1 == 31000000);
  hold_left(); expect_view(V_MENU, M_CHECK);
  hold_left(); expect_view(V_CHECK, -1);
  idle(1);
  expect("hold left on the Calibrated screen, and on the menu: Antenna Check sweeps 20m, not the range just calibrated", sweeps_band(5) && dt_cal_ok());
  check_reading("20m after a calibration", 14.2e6, 1.20);
}

//------------------------------------------------------------------------------
// More of section 27: sweeps of which a part fails, and readings that come with
// a warning.
//------------------------------------------------------------------------------
static int fail_every_16th(uint32_t hz) { return frequency1 > frequency0 && fail_point(hz) % 16 == 8; }    // 13 of 201
static int fail_20_of_201(uint32_t hz) { return frequency1 > frequency0 && fail_point(hz) % 10 == 5; }
static int fail_21_of_201(uint32_t hz) { return frequency1 > frequency0 && (fail_point(hz) % 10 == 5 || fail_point(hz) == 200); }
static int fail_vhf(uint32_t hz) { return hz >= 45000000 && hz <= 475000000; }
static int fail_lora(uint32_t hz) { return hz >= 800000000 && hz <= 1000000000; }
static void calibrate_by_taps(const char *range)
{
  tap_text("Calibrate"); tap_text(range); expect_view(V_CAL_STEP, -1);
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD); tap_key("MEASURE");
  expect_view(V_CAL_DONE, -1);
  tap_key("MENU"); expect_view(V_MENU, -1);
}
static void t_part_fails(void)
{
  static const char nothing[] = "SWR AT TARGET No reading Could not measure. Switch off and on. BEST SWR - Z AT TARGET - 2:1 WIDTH - BAND EDGES - ";
  static const char no_reading[] = "No reading: nothing was measured. Switch off and on, then press MEASURE again.";
  char b[300];
  section("37. Sweeps that fail in part, and readings with a warning", SAVED_ERASED);
  expect_view(V_MENU, M_CAL);
  // With no calibration, Coax Test makes no sweep: it says to calibrate. The sweep the menu made
  // behind it, which failed, is not Coax Test's, and "nothing was measured" is not said of it.
  attach(DEV_OPEN);
  sim.fail_if = fail_always;
  idle(2);
  expect("a new unit, every reading failing: the sweeps behind the menu fail", lv_sweep_failed());
  tap_text("Advanced"); tap_text("Coax Test"); expect_view(V_COAXT, -1);
  hold_right();
  hold_right();
  expect("Coax Test with no calibration saved says to calibrate first, and not that nothing was measured",
         U.view == V_COAXT && U.cx_step == 1 && U.cx_err == DT_CX_NOCAL && says("No reading: calibrate HF all bands first") && !says("nothing was measured"));
  long r0;
  sim.fail_if = NULL;
  for (int i = 0; i < 4 && U.view != V_MENU; i++) hold_left();
  expect_view(V_MENU, -1);

  calibrate_by_taps("HF all bands");
  calibrate_by_taps("VHF / UHF");
  calibrate_by_taps("LoRa / 33cm");
  expect("HF, VHF/UHF and LoRa calibrated", get_properties(0) && get_properties(1) && get_properties(2));

  // Cable Check makes three sweeps, one with each of them. If any one gives nothing, nothing is
  // made of the other two.
  attach(DEV_OPEN);
  tap_text("Cable Check"); expect_view(V_CABLE, -1);
  tap_key("MEASURE");
  expect("Cable Check of the bare OPEN, every reading working: a length, and no note", (U.cab.flags & DT_CABLE_VALID) && says("OPEN END") && !says("No reading"));
  static const struct { int (*fails)(uint32_t); const char *what; } part[] = {{fail_vhf, "VHF/UHF"}, {fail_lora, "LoRa"}};
  for (unsigned i = 0; i < sizeof part / sizeof part[0]; i++) {
    sim.fail_if = part[i].fails;
    r0 = sim.readings;
    tap_key("MEASURE");
    sim.fail_if = NULL;
    snprintf(b, sizeof b, "Cable Check with only the %s sweep failing: no length and no loss, and it says No reading", part[i].what);
    expect(b, U.view == V_CABLE && !U.cab_busy && !U.cab.flags && U.cab_loss_hf < 0 && U.cab_loss_vhf < 0 && says("LENGTH - ") && !says("OPEN END") &&
           says(no_reading) && sim.readings - r0 >= 201 + 201 + 12);
  }
  tap_key("MEASURE");
  expect("and with every reading working again: the length, and no note", (U.cab.flags & DT_CABLE_VALID) && says("OPEN END") && !says("No reading"));
  tap_key("MENU"); expect_view(V_MENU, M_CABLE);

  // Antenna Check. A sweep with up to one point in ten failing counts, each failed point with the
  // reading before it. 201 points: 20 may fail, 21 may not.
  antenna(14.2e6, 20, 60);
  tap_text("Antenna Check"); tap_text("HF"); tap_text("20m"); expect_view(V_CHECK, -1);
  idle(1);
  check_reading("20m", 14.2e6, 1.20);
  sim.noise_off = 1;                                  // so that one point's reading can be told from the next one's
  static const struct { int (*fails)(uint32_t); int step, first, n; } some[] = {{fail_every_16th, 16, 8, 13}, {fail_20_of_201, 10, 5, 20}};
  for (unsigned k = 0; k < sizeof some / sizeof some[0]; k++) {
    sim.fail_if = some[k].fails;
    r0 = sim.readings;
    idle(1);
    sim.fail_if = NULL;
    int held = 0, own = 0;
    for (int i = some[k].first; i < sweep_points; i += some[k].step) { held += point_holds(i, i - 1); own += point_holds(i, i); }
    snprintf(b, sizeof b, "%d single points of 201 failing, one in every %d: the sweep counts (BEST SWR %.2f near %.3f MHz), and %d of them hold the reading "
             "of the point before", some[k].n, some[k].step, U.res.swr, U.res.f_dip / 1e6, held);
    expect(b, sim.readings - r0 == 201 + 2 * some[k].n && held == some[k].n && !own && !lv_sweep_failed() && U.have &&
           fabs(U.res.swr - 1.20) < 0.03 && fabs((double)U.res.f_dip - 14.2e6) < 20000 && says("BEST SWR 1.2") && !says("No reading"));
  }
  sim.fail_if = fail_21_of_201;
  idle(1);
  sim.fail_if = NULL;
  expect("21 of 201, one more than one in ten: No reading", says(nothing) && !U.have && lv_sweep_failed());
  sim.noise_off = 0;
  idle(1);
  check_reading("20m, every reading working again", 14.2e6, 1.20);

  // A reading that comes with a warning (the signal clipped, the reference weak, samples missed:
  // > 0 from lv_measure_s11) is a reading. Nothing on the screen says so yet: the plan's Unit
  // check page is to count them.
  static const int warning[] = {1, 2, 8, 11};
  for (unsigned i = 0; i < sizeof warning / sizeof warning[0]; i++) {
    sim.meas_flag = warning[i];
    r0 = sim.readings;
    idle(1);
    snprintf(b, sizeof b, "20m, every reading with warning %d", warning[i]);
    expect("readings that come with a warning are taken as readings: 201 of them, none tried again, and no No reading",
           sim.readings - r0 == 201 && !lv_sweep_failed() && U.have && !says("No reading"));
    check_reading(b, 14.2e6, 1.20);
  }
  sim.meas_flag = 0;
}

static void t_eraser(void)
{
  static const char *const said[2][4] = {
    {"Saved data erased", "Now send a firmware file.", "Switch off, then on with the jog pushed in,", "and send the file with lv_flash.py."},
    {"ERASE FAILED", "Nothing more was done.", "Switch off, then on with the jog pushed in,", "and send the file with lv_flash.py."},
  };
  char b[240];
  printf("The eraser file\n");
  for (int refused = 0; refused < 2; refused++) {
    // Every cell of the area holds something: DipStick's own part, the Antenna Guide's, and the rest
    sim_flash_writable(1);
    memset(SIM_FLASH, 0xA5, SIM_FLASH_SIZE);
    sim_flash_writable(0);
    memset(sim.flash_erased, 0, sizeof sim.flash_erased);
    long sectors = sim.flash_sectors;
    power_on();
    sim.flash_fail = refused;
    poll();
    int all = 1, lines = sim.n_lvt == 4;
    for (unsigned s = 0; s < sizeof sim.flash_erased; s++) all &= sim.flash_erased[s];
    for (int i = 0; i < 4; i++) lines = lines && !strcmp(sim.lvt[i], said[refused][i]);
    if (!refused) {
      snprintf(b, sizeof b, "switched on, it erases the whole saved-data area, 0x08050000 to 0x0807FFFF: all 96 sectors. Its last screen is up %.2f s "
               "after switch-on here (0.04 s a sector, not timed on a unit)", sim.us / 1e6);
      expect(b, all && sim.flash_sectors - sectors == 96 && flash_blank(LV_FLASH_BASE, SIM_FLASH_SIZE));
      expect("with it DipStick's own 44 KB and the Antenna Guide's two banks and state sectors",
             flash_blank(LV_FLASH_BASE, STORE_SIZE) && flash_blank(LV_GUIDE_BANK_A, LV_GUIDE_BANK_SIZE) &&
             flash_blank(LV_GUIDE_BANK_B, LV_GUIDE_BANK_SIZE) && flash_blank(LV_GUIDE_STATE, LV_GUIDE_STATE_SIZE));
      expect("and it says so: Saved data erased, and how to send the next file", lines);
    } else {
      expect("with a chip that refuses to erase, nothing is cleared", !all && sim.flash_sectors == sectors && !flash_blank(LV_FLASH_BASE, LV_FLASH_SECTOR));
      expect("and it says so: ERASE FAILED. Nothing more was done.", lines);
    }
    expect("all of that is on the panel, and no flash rule was broken", sim.lcd_bad == 0 && sim.flash_bad == 0);
    // (The words are compared above. Where they are, their colours and what else is on the picture:
    // with --check lv_eraser_golden.txt)
    save_picture(refused ? "eraser_failed" : "eraser_done", sim.fb);
    // It then stops
    uint64_t pic = golden_hash(sim.fb, sizeof sim.fb), held = golden_hash(SIM_FLASH, SIM_FLASH_SIZE);
    long calls = sim.flash_calls, caps = sim.captures;
    jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD); touch_at(2000, 160, 240, T_TAP); jog_at(3000, LV_KEY_LEFT, 4000); run();
    expect("after that it does nothing more: jog and touch change nothing, nothing is measured, flash is left alone, nothing restarts",
           !U.active && golden_hash(sim.fb, sizeof sim.fb) == pic && golden_hash(SIM_FLASH, SIM_FLASH_SIZE) == held &&
           sim.flash_calls == calls && sim.captures == caps && sim.bootloader == 0 && sim.powered);
  }
  // The console's `erase` is in the eraser file too
  sim_flash_writable(1);
  memset(SIM_FLASH, 0xA5, SIM_FLASH_SIZE);
  sim_flash_writable(0);
  int done = dipstick_erase_all();
  expect("the console's erase, sent to the eraser file, clears DipStick's part and the guide's as it does in the firmware",
         done == 1 && flash_blank(LV_FLASH_BASE, STORE_SIZE) && flash_blank(LV_GUIDE_BASE, LV_GUIDE_END - LV_GUIDE_BASE) && sim.flash_bad == 0);
}

//------------------------------------------------------------------------------
// Made-up presses (--fuzz N). The sections above try the cases someone thought
// of. This makes up N sequences of jog levels, and then N more with taps and
// resting fingers among them, from fixed seeds, on whatever screen the ones
// before have left the unit on, and holds every one of them to the rules:
//  - nothing is done while the jog, as the firmware last read it, is held, nor
//    before it has since read released for 20 ms on end;
//  - what a hold does, it does (where there are no taps) only if the jog was
//    let go within 2 s of LET GO coming up;
//  - LET GO comes up only for a press read as held for 0.62 s, and is off the
//    picture when all is over;
//  - afterwards the jog is listened to again: with it let go for 2 s, a click
//    or a hold does something;
//  - the unit never stops or restarts, and breaks no rule of the panel or of
//    the flash.
// A sequence that breaks one is printed, as times in seconds from its start, so
// that it can be made into a case of its own.
//------------------------------------------------------------------------------
#define FZ_SEED_JOG  0xC0FFEE11u
#define FZ_SEED_TAPS 0x7A9C0DE5u
static uint32_t fz_rand(void) { uint32_t x = sim.fz_rng; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return sim.fz_rng = x; }
// How long a level lasts, in ms: more often than not close to one of the port's own times
static int fz_ms(void)
{
  switch (fz_rand() % 12) {
    case 0:  return 1 + (int)(fz_rand() % 12);        // a bounce
    case 1:  return 14 + (int)(fz_rand() % 14);       // about the debounce
    case 2:  return 40 + (int)(fz_rand() % 300);      // a click
    case 3:  return 560 + (int)(fz_rand() % 120);     // about the 0.6 s
    case 4:  return 610 + (int)(fz_rand() % 30);
    case 5:  return 700 + (int)(fz_rand() % 1500);    // while LET GO shows
    case 6:  return 2560 + (int)(fz_rand() % 160);    // about the end of the 2 s
    case 7:  return 2610 + (int)(fz_rand() % 40);
    case 8:  return 2700 + (int)(fz_rand() % 3000);   // well past it
    case 9:  return (int)(fz_rand() % 8);
    case 10: return 630 + (int)(fz_rand() % 400);
    default: return 100 + (int)(fz_rand() % 1000);
  }
}
static int fz_mask(void) { uint32_t r = fz_rand() % 40; return r < 19 ? LV_KEY_RIGHT : r < 38 ? LV_KEY_LEFT : LV_KEY_LEFT | LV_KEY_RIGHT; }
static void fz_event(uint64_t t, int kind, int a, int b)
{
  sim_event(t, kind, a, b);
  if (sim.fz_n < (int)(sizeof sim.fz_ev / sizeof sim.fz_ev[0])) { sim.fz_ev[sim.fz_n].t = t; sim.fz_ev[sim.fz_n].kind = kind; sim.fz_ev[sim.fz_n].a = a; sim.fz_ev[sim.fz_n++].b = b; }
}
static void fz_print(long seq, int view)
{
  printf("       sequence %ld, begun on %s with the clock at %.4f s:", seq, view >= 0 && view < (int)(sizeof view_name / sizeof view_name[0]) ? view_name[view] : "?", sim.fz_t0 / 1e6);
  for (int i = 0; i < sim.fz_n; i++) {
    double t = ((double)sim.fz_ev[i].t - (double)sim.fz_t0) / 1e6;
    if (sim.fz_ev[i].kind == EV_KEYS) printf(" %.4f jog %s", t, sim.fz_ev[i].a == 3 ? "both" : sim.fz_ev[i].a == LV_KEY_RIGHT ? "right" : sim.fz_ev[i].a ? "left" : "let go");
    else if (sim.fz_ev[i].kind == EV_TOUCH) printf(" %.4f touch %d,%d", t, sim.fz_ev[i].a, sim.fz_ev[i].b);
    else printf(" %.4f lift", t);
  }
  printf("\n");
}
static void t_fuzz(long n, uint32_t seed, int taps)
{
  char b[400];
  long bad = 0, dead = 0, halts = 0, stuck = 0, cue_left = 0, usb = 0, both = 0;
  uint32_t begun_on = 0;
  section(taps ? "41. Made-up presses, with taps among them" : "40. Made-up presses of the jog", SAVED_KEPT);
  sim.fz_rng = sim.salt ? seed ^ (uint32_t)sim.salt * 2654435761u : seed;     // --salt: other sequences
  int held0 = sim.acted_held, early0 = sim.acted_early, late0 = sim.acted_late, cue_early0 = sim.cue_early, hold_acts0 = sim.hold_acts, cues0 = sim.cue_n;
  int on0 = sim.acted_on;
  int lcd0 = sim.lcd_bad, flash0 = sim.flash_bad, boot0 = sim.bootloader, jog0 = sim.flash_jog, saves0 = sim.cue_saves;
  long acts0 = sim.acted_n;
  for (long seq = 0; seq < n; seq++) {
    if (!sim.powered || seq % 25 == 0) {              // now and then from switch-on, with something else on PORT 1, a few screens in
      static const int devs[] = {DEV_NOTHING, DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_ANTENNA};
      int dev = devs[fz_rand() % 5];
      off_on();
      if (dev == DEV_ANTENNA) antenna(14.2e6, 20, 60); else attach(dev);
      for (int steps = fz_rand() & 1 ? (int)(fz_rand() % 4) : 0; steps > 0 && sim.powered; steps--) {
        for (int clicks = (int)(fz_rand() % 9); clicks > 0; clicks--) click_right();
        // (Not into touch calibration by this hold: it waits for a touch or the jog, and nothing is scripted here)
        if (U.view == V_SETTINGS && U.sel == S_TOUCH) click_right();
        hold_right();
      }
    }
    int view = sim_view();
    if (view >= 0 && view < 32) begun_on |= 1u << view;
    int held = sim.acted_held, early = sim.acted_early, late = sim.acted_late, cue_early = sim.cue_early;
    int lcd = sim.lcd_bad, flash = sim.flash_bad, boot = sim.bootloader, jog = sim.flash_jog;
    sim.acted_held_s[0] = 0;
    sim.fz_n = 0; sim.fz_t0 = sim.us;
    uint64_t t = sim.us + (uint64_t)(fz_rand() % 1500) * MS + fz_rand() % 1000, rest_from = 0;
    if (fz_rand() % 20 == 0) {                        // a computer setting up the USB link somewhere in it
      sim.usb_busy_from = t + (uint64_t)(fz_rand() % 3000) * MS;
      sim.usb_busy_until = sim.usb_busy_from + (uint64_t)(100 + fz_rand() % 2500) * MS;
      usb++;
    }
    int presses = 1 + (int)(fz_rand() % 6);
    if (taps && fz_rand() % 4 == 0) {                 // a finger that rests on the panel through all of it:
      rest_from = sim.us + 50 * MS; t += 2600 * MS;   // its own tap is over before the jog begins
    }
    uint64_t first = t;
    for (int p = 0; p < presses; p++) {
      int m = fz_mask();
      both += m == 3;
      fz_event(t, EV_KEYS, m, 0);
      t += (uint64_t)fz_ms() * MS + fz_rand() % 1000;
      if (fz_rand() % 8 == 0) {                       // another level with no release between
        int m2 = fz_mask();
        if (fz_rand() % 3 == 0) m2 |= m;
        fz_event(t, EV_KEYS, m2, 0);
        t += (uint64_t)fz_ms() * MS + fz_rand() % 1000;
      }
      fz_event(t, EV_KEYS, 0, 0);
      if (p + 1 < presses) t += fz_rand() % 5 < 2 ? (uint64_t)(1 + fz_rand() % 30) * MS + fz_rand() % 1000 : (uint64_t)(50 + fz_rand() % 2500) * MS;
    }
    uint64_t end = t;
    if (taps && !rest_from)
      for (int k = (int)(fz_rand() % 3); k > 0; k--) {
        uint64_t at = first + (uint64_t)(fz_rand() % (unsigned)((end - first) / MS + 500)) * MS;
        int x = (int)(fz_rand() % LV_W), y = (int)(fz_rand() % LV_H), ms = 40 + (int)(fz_rand() % 500);
        fz_event(at, EV_TOUCH, x, y); fz_event(at + ms * MS, EV_LIFT, 0, 0);
        if (at + ms * MS > end) end = at + ms * MS;
      }
    if (rest_from) {
      uint64_t rest_to = end + 300 * MS + (uint64_t)(fz_rand() % 3000) * MS;
      fz_event(rest_from, EV_TOUCH, (int)(fz_rand() % LV_W), (int)(fz_rand() % LV_H)); fz_event(rest_to, EV_LIFT, 0, 0);
      end = rest_to;
    }
    // Then 2.1 s with the jog let go, and one click. (In touch calibration, which random presses
    // do get into, that click is also what ends the wait for a touch.)
    uint64_t live = end + 2100 * MS;
    sim_event(live, EV_KEYS, LV_KEY_RIGHT, 0); sim_event(live + T_CLICK * MS, EV_KEYS, 0, 0);
    run();
    const char *why = NULL;
    if (!sim.powered) { halts++; why = "the unit stopped"; }
    else {
      idle(1);
      if (sim.acted_us < live) {                      // that click changed nothing that is watched: what does?
        int acts = sim.acted_n;
        click_right();
        if (sim.powered && sim.acted_n == acts) click_left();
        if (sim.powered && sim.acted_n == acts) hold_left();
        if (sim.powered && sim.acted_n == acts) hold_right();
        if (sim.powered && sim.acted_n == acts) { dead++; why = "with the jog let go for 2 s, no click and no hold did anything"; }
      }
      idle(1);
      if (sim.powered && key_wait_up) { stuck++; why = "the jog is let go, and the port still waits for that"; }
      if (sim.powered && (sim.cue_up || cue_showing())) { cue_left++; why = "LET GO is still on the picture"; }
    }
    if (sim.acted_held != held || sim.acted_early != early) why = sim.acted_held_s;
    if (!taps && sim.acted_late != late) why = "a hold let go more than 2 s after LET GO came up was acted on";
    if (sim.cue_early != cue_early) why = "LET GO came up for a press read as held for less than 0.618 s";
    if (sim.lcd_bad != lcd || sim.flash_bad != flash || sim.bootloader != boot) why = "something was drawn off the panel, a flash rule was broken, or the unit restarted";
    if (sim.flash_jog != jog) why = "an erase or a write was begun with the jog itself down for 5 ms or more";
    if (why) {
      if (bad++ < 5) { printf("  FAIL %s\n", why); fz_print(seq, view); }
      power_off();                                    // the next one starts from switch-on
    }
    sim.usb_busy_from = sim.usb_busy_until = 0;
  }
  int screens = 0;
  for (int v = 0; v < 32; v++) screens += (begun_on >> v) & 1;
  printf("       %ld sequences from seed 0x%08X, begun on %d different screens; %ld times both directions at once, %ld times with USB being set up\n",
         n, (unsigned)seed, screens, both, usb);
  printf("       LET GO came up %d times (%d of them before a calibration was saved, the jog found held after its last step), "
         "%d holds were acted on, and the unit did something %ld times in all\n",
         sim.cue_n - cues0, sim.cue_saves - saves0, sim.hold_acts - hold_acts0, (long)sim.acted_n - acts0);
  printf("       %d times an action begun with the jog let go was carried to its end after the jog was pushed in the 20 ms before its save\n",
         sim.acted_on - on0);
  snprintf(b, sizeof b, "%ld made-up sequences%s: every one kept every rule", n, taps ? ", taps among them" : " of jog levels");
  expect(b, !bad);
  expect("never did the unit act while the jog, as it last read it, was held", sim.acted_held == held0);
  expect("never did it act, on a hold, a click or a tap, before the jog had read released for 19 ms", sim.acted_early == early0);
  if (!taps) expect("never was a hold acted on that was let go more than 2 s after LET GO came up", sim.acted_late == late0);
  expect("never did LET GO come up for a press read as held for less than 0.618 s", sim.cue_early == cue_early0);
  snprintf(b, sizeof b, "after every sequence the jog was listened to again (%ld times not), LET GO was off the picture (%ld times not), "
           "and the port was not still waiting for the jog to be let go (%ld times)", dead, cue_left, stuck);
  expect(b, !dead && !cue_left && !stuck);
  expect("the unit never stopped or restarted, drew nothing off the panel and broke no flash rule",
         !halts && sim.lcd_bad == lcd0 && sim.flash_bad == flash0 && sim.bootloader == boot0);
  if (sim.flash_jog != jog0) printf("       first: %s\n", sim.flash_jog_s);
  expect("and never began an erase or a write with the jog itself down for 5 ms or more, whatever it had last read of it", sim.flash_jog == jog0);
  // So that a run which made nothing happen does not pass for one in which nothing went wrong
  expect("and the sequences did what they are for: LET GO came up at least once in two of them, a hold was acted on in one of four, "
         "and they began on ten or more different screens", n < 2000 || (sim.cue_n - cues0 >= n / 2 && sim.hold_acts - hold_acts0 >= n / 4 && screens >= 10));
}

#ifdef DT_GUIDE
#include "lv_sim_guide.c"                 // the Antenna Guide's own script: t_guide()
#if GUIDE_MEASURES
#include "lv_sim_job.c"                   // ... and, in a build that measures, the script of its measurement job: t_job()
#endif
#endif

int main(int argc, char **argv)
{
#ifdef DT_GUIDE
  if (argc == 2 && !strcmp(argv[1], "--grid")) return sim_print_grid();
#endif
  setvbuf(stdout, NULL, _IOLBF, 0);
  printf("DipStick for the LiteVNA 64 in the simulator (build %s %s)\n", DT_BUILD, DT_BUILD_ID);
  signal(SIGALRM, sim_out_of_time);
  alarm(SIM_REAL_SECONDS);
  sim_flash_map();
  sim_statics_call(0);
  sim.vbat_mv = 3950;
  sim.seed = sim.rng_cal = SIM_SEED;
  sim.touch_gain[0] = sim.touch_gain[1] = 1;
  for (int i = 1; i + 1 < argc; i++) {
    if (!strcmp(argv[i], "--salt")) sim.salt = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--disturb")) sim.disturb = atoi(argv[i + 1]);
    if (!strcmp(argv[i], "--fuzz")) sim.fuzz = atoi(argv[i + 1]);
  }
  if (sim.fuzz) {                                     // its own, longer limit
    sim_time_said = "\nFAILED: still running after " SIM_STR(SIM_REAL_SECONDS_FUZZ) " s of real time\n";
    alarm(SIM_REAL_SECONDS_FUZZ);
  }
  mkdir("out_lv", 0777);

#ifdef LV_ERASE_ONLY
  t_eraser();
  sim.fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
  return sim.fails != 0;
#endif
#ifdef DT_GUIDE
  // A build with the Antenna Guide has another main menu and another row highlighted at
  // switch-on, which the numbered sections below do not expect: it runs the guide's script
#if GUIDE_MEASURES
  return t_job(argc, argv);
#else
  return t_guide(argc, argv);
#endif
#endif
  if (sim.fuzz) {
    t_first_start();
    t_calibrate_hf();                                 // a unit with one calibration saved
    t_fuzz(sim.fuzz, FZ_SEED_JOG, 0);
    t_fuzz(sim.fuzz, FZ_SEED_TAPS, 1);
    printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
    return sim.fails != 0;
  }
  t_stub();
  t_first_start();
  t_jog();
  t_touch();
  t_calibrate_hf();
  t_check_20m();
  t_off_on();
  t_calibrate_vhf();
  t_calibrate_lora();
  t_check_2g4();
  t_charts_scan_saved();
  t_tune();
  t_settings();
  t_touch_cal();
  t_about();
  t_start_faults();
  t_flash();
  t_lost_click();
  t_touch_faults();
  t_finger_rests();
  t_belongs();
  t_no_band();
  t_no_reading();
  t_long_lines();

  t_let_go();
  t_kept_held();
  t_tap_held();
  t_hold_edges();
  t_jog_wording();
  t_jog_turned();
  t_save_held();
  t_back_to_check();
  t_part_fails();

  printf("38. Over the whole run\n");
  handed_on("ends with");
  printf("       %d presses and taps were left to begin when the unit next read its inputs; %d of them were not read\n", sim.made, sim.unseen);
  expect("every press and tap that waited for the unit to read its inputs was read", sim.unseen == 0);
  // A press can only be read as fast as the firmware comes round to reading. On the menu and in
  // Antenna Check that is after every reading of a sweep, and after the redraw of the whole screen
  // (0.31 s here) that follows a complete sweep or a press. Anything that keeps the main loop for
  // longer shows here, under the name of its screen.
  for (int drew = 0; drew < 2; drew++) {
    printf("       longest time the jog and the panel went unread, in seconds, %s:", drew ? "with drawing in between" : "with only measuring in between");
    for (int v = 0; v < SIM_VIEWS; v++)
      if (sim.unread[drew][v]) printf(" %s %.3f", v < (int)(sizeof view_name / sizeof view_name[0]) ? view_name[v] : "?", sim.unread[drew][v] / 1e6);
    printf("\n");
  }
  expect("on the main menu, with only measuring in between, never for more than 0.05 s: one reading, or the jog's debounce",
         sim.unread[0][V_MENU] > 0 && sim.unread[0][V_MENU] <= 50 * MS);
  expect("nor in Antenna Check: one reading, tried up to three times, or the saving of a setting",
         sim.unread[0][V_CHECK] > 0 && sim.unread[0][V_CHECK] <= 50 * MS);
  expect("on the main menu, with drawing in between, never for more than 0.4 s: a redraw, a reading and the saving of a setting",
         sim.unread[1][V_MENU] > 0 && sim.unread[1][V_MENU] <= 400 * MS);
  expect("nor in Antenna Check", sim.unread[1][V_CHECK] > 0 && sim.unread[1][V_CHECK] <= 400 * MS);
  if (sim.flash_bad) printf("       first: %s\n", sim.flash_bad_s);
  expect("the firmware never broke a flash rule", sim.flash_bad == 0);
  if (sim.flash_jog) printf("       first: %s\n", sim.flash_jog_s);
  expect("and never began an erase or a write with the jog itself down for 5 ms or more, whatever it had last read of it", sim.flash_jog == 0);
  int wrote_out = 0, erased_out = 0;
  for (uint32_t s = 0; s < sizeof sim.flash_written; s++) {
    uint32_t a = LV_FLASH_BASE + s * LV_FLASH_SECTOR;
    if (sim.flash_written[s] && a >= LV_FLASH_BASE + STORE_SIZE) wrote_out++;
    if (sim.flash_erased[s] && a >= LV_FLASH_BASE + STORE_SIZE && (a < LV_GUIDE_BASE || a >= LV_GUIDE_END)) erased_out++;
  }
  expect("and never wrote outside its own 44 KB at the start of the area", wrote_out == 0);
  expect("nor erased anything but those 44 KB and the 88 KB set aside for the Antenna Guide", erased_out == 0);
  // Rule 1 of the plan's section 3, over every press of every section: sim_watch() looks each time the
  // firmware asks the board for anything
  printf("       %d times the unit did something that only an action does; the LET GO cue came up %d times\n", sim.acted_n, sim.cue_n);
  printf("       %d times an action begun with the jog let go was carried to its end after the jog was pushed in the 20 ms before its save\n", sim.acted_on);
  if (sim.acted_held_s[0]) printf("       first: %s\n", sim.acted_held_s);
  expect("the unit never acted while the jog, as it last read it, was held", sim.acted_held == 0);
  expect("nor before the jog had read released for 19 ms: not on a hold, not on a click, not on a tap", sim.acted_early == 0 && sim.hold_acts > 100);
  expect("LET GO never came up for a press read as held for less than 0.618 s", sim.cue_early == 0);
  expect("nothing was drawn off the panel", sim.lcd_bad == 0);

  if (sim.salt || sim.disturb) printf("       (--salt or --disturb: no picture was saved or compared)\n");
  else sim.fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
  return sim.fails != 0;
}
