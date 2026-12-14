/*
 * PC simulator for DipStick on the LiteVNA 64 (the port in LITEVNA64/).
 *
 * Compiles the port's real dipstick.c (and with it dt_analyzer.c and dt_ui.c)
 * together with the real dt_screens.c, dt_gfx.c and dt_fonts.c, against a
 * stand-in for the board: this file supplies every function of
 * LITEVNA64/board.h. A script then uses the unit the way a person does, by
 * jog and by touch, checks each claim and saves each screen.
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

enum { DEV_NOTHING, DEV_OPEN, DEV_SHORT, DEV_LOAD, DEV_RESISTOR, DEV_ANTENNA };
enum { HALT_NONE, HALT_POWER_CUT, HALT_BOOTLOADER, HALT_STUCK };
enum { EV_KEYS, EV_TOUCH, EV_LIFT };
enum { LATCH_OFF, LATCH_BLIT, LATCH_FRAME, LATCH_AVERAGING, LATCH_TIME };   // keep the picture: before the next frame, after it, ...
#define SIM_SEED    0x2545F491u
#define SIM_REAL_SECONDS 100         // real ones: the longest a run may take
#define SIM_STR_(x) #x
#define SIM_STR(x) SIM_STR_(x)
#define SIM_EVENTS  64
#define SIM_TEXTS   160
#define SIM_TEXT_LEN 72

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
  double dev_f, dev_q, dev_r;
  int noise_off, avg, meas_fail;          // meas_fail: this many readings fail, once `readings` has passed fail_after
  uint32_t rng;
  long captures, readings, fail_after, busy_readings;   // busy_readings: taken while the computer was setting up USB
  uint64_t avg_on_us, avg_took_us;        // when averaging was last forced, and for how long
  // jog and touch, as levels
  struct { uint64_t t; int kind, a, b; } ev[SIM_EVENTS];
  int n_ev, keys, touch, touch_x, touch_y;
  int seen, unseen, gestures;             // was a press read, from when to when, and how many never were
  uint64_t seen_from, seen_to;
  uint64_t script_end;
  double touch_gain[2], touch_off[2];     // a panel that differs from AetherVNA's bench unit
  int click_in_redraw;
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
  char lvt[24][SIM_TEXT_LEN];
  int n_lvt, lvt_rot;
  uint64_t lvt_us;
  // flash
  int flash_bad, flash_calls, flash_fail, flash_cut;
  long flash_sectors, flash_words;
  uint32_t flash_lo, flash_hi;            // lowest and highest address changed
  char flash_bad_s[80];
  // the rest of the board
  int vbat_mv, bootloader;
  // the test run
  int fails;
} sim;

static void sim_latch(void);

// Simulated time cannot catch a loop that never asks the board for anything: real time does
static void sim_out_of_time(int sig)
{
  static const char said[] = "\nFAILED: still running after " SIM_STR(SIM_REAL_SECONDS) " s of real time\n";
  (void)sig;
  if (write(STDOUT_FILENO, said, sizeof said - 1) < 0) {}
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
uint32_t lv_ms(void) { sim_tick(US_CALL); return (uint32_t)(sim.us / 1000); }
void lv_sleep_ms(uint32_t ms) { sim_tick((uint64_t)ms * 1000); }
int lv_usb_busy(void) { return sim.us >= sim.usb_busy_from && sim.us < sim.usb_busy_until; }
int lv_vbat_mv(void) { sim_tick(US_CALL); return sim.vbat_mv; }
void lv_bootloader(void) { sim.bootloader++; sim_halt(HALT_BOOTLOADER); }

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
static double sim_noise(void)             // close to normal, variance 1
{
  double s = 0;
  for (int i = 0; i < 4; i++) {
    sim.rng ^= sim.rng << 13; sim.rng ^= sim.rng >> 17; sim.rng ^= sim.rng << 5;
    s += sim.rng / 4294967296.0;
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
static double complex sim_raw(double f)
{
  double complex ed, es, er, g = sim_port(f);
  sim_test_set(f, &ed, &es, &er);
  return ed + er * g / (1 - es * g);
}

void lv_sweep_begin(void) { sim_tick(US_CALL); }
void lv_set_averaging(int n)
{
  if (n && !sim.avg) { sim.avg_on_us = sim.us; if (sim.latch_arm == LATCH_AVERAGING) sim_latch(); }
  if (!n && sim.avg) sim.avg_took_us = sim.us - sim.avg_on_us;
  sim.avg = n;
}
int lv_measure_s11(uint32_t hz, float *re, float *im)
{
  // captures a point when left to choose: as avg_for() in aether/vna.c
  int n = sim.avg ? sim.avg : hz < 187500000u ? 1 : hz < 3000000000u ? 2 : 4;
  sim.captures += n;
  if (lv_usb_busy()) sim.busy_readings++;
  sim_tick((uint64_t)n * US_CAPTURE);
  *re = *im = 0;
  if (sim.readings++ >= sim.fail_after && sim.meas_fail > 0) { sim.meas_fail--; return -1; }
  double complex raw = sim_raw(hz);
  double sd = sim.noise_off ? 0 : 2e-4 / sqrt(n);
  *re = (float)(creal(raw) + sd * sim_noise());
  *im = (float)(cimag(raw) + sd * sim_noise());
  return 0;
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
static void sim_levels(void)
{
  while (sim.n_ev && sim.ev[0].t <= sim.us) {
    if (sim.ev[0].kind == EV_KEYS) sim.keys = sim.ev[0].a;
    else if (sim.ev[0].kind == EV_TOUCH) { sim.touch = 1; sim.touch_x = sim.ev[0].a; sim.touch_y = sim.ev[0].b; }
    else sim.touch = 0;
    sim.n_ev--;
    memmove(&sim.ev[0], &sim.ev[1], sim.n_ev * sizeof sim.ev[0]);
  }
}

static void sim_seen(void)
{
  if (!sim.seen) sim.seen_from = sim.us;
  sim.seen = 1; sim.seen_to = sim.us;
}
int lv_keys(void) { sim_tick(US_CALL); sim_levels(); if (sim.keys) sim_seen(); return sim.keys; }

// The panel is glued to the glass: a touch at (x, y) of the picture is at the opposite corner of
// the panel when the picture is turned. From there to the controller's two readings is the
// inverse of the touch map the port starts with (dipstick.c, `config`).
int lv_touch_raw(int *a, int *b)
{
  sim_tick(US_CALL);
  sim_levels();
  if (!sim.touch) return 0;
  sim_seen();
  sim_tick(300);
  int px = sim.rot_alt ? LV_W - 1 - sim.touch_x : sim.touch_x;
  int py = sim.rot_alt ? LV_H - 1 - sim.touch_y : sim.touch_y;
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
  sim_tick((uint64_t)w * h * US_PIXEL);
}
static int sim_lcd_inside(int x, int y, int w, int h)
{
  if (w > 0 && h > 0 && x >= 0 && y >= 0 && x + w <= LV_W && y + h <= LV_H) return 1;
  sim.lcd_bad++;
  return 0;
}

void lv_lcd_rotation(int alt) { sim.rot_alt = alt != 0; }
void lv_backlight(int percent) { sim.backlight = percent; }
void lv_capture(int on) { sim.capture = on; }

void lv_blit_swapped(int x, int y, int w, int h, uint16_t *px)
{
  if (sim.latch_arm == LATCH_BLIT) sim_latch();
  if (y == 0 && sim.click_in_redraw) {    // a jog click that begins and ends while this redraw is going out
    sim.click_in_redraw = 0;
    sim_event(sim.us + 20000, EV_KEYS, LV_KEY_RIGHT, 0);
    sim_event(sim.us + 140000, EV_KEYS, 0, 0);
  }
  for (int i = 0; i < w * h; i++) px[i] = (uint16_t)((px[i] >> 8) | (px[i] << 8));   // in place, as the board does
  if (!sim_lcd_inside(x, y, w, h)) return;
  for (int r = 0; r < h; r++) memcpy(&sim.fb[y + r][x], &px[r * w], (size_t)w * 2);
  sim.last_blit_us = sim.us;
  sim_lcd_cost(w, h);
  if (sim.latch_arm == LATCH_FRAME && y + h == LV_H) sim_latch();
}
void lv_fill(int x, int y, int w, int h, uint16_t c)
{
  if (!sim_lcd_inside(x, y, w, h)) return;
  if (w == LV_W && h == LV_H) sim.n_txt = sim.n_lvt = 0;
  for (int r = 0; r < h; r++) for (int k = 0; k < w; k++) sim.fb[y + r][x + k] = c;
  sim_lcd_cost(w, h);
}

// The port's plain text: AetherVNA's 5 x 7 font, drawn as text() in aether/lcd.c draws it
extern const uint8_t x5x7_bits[];
static int sim_glyph_w(char c) { if (c < 0x16 || c > 0x7E) c = '?'; return 8 - (x5x7_bits[(c - 0x16) * 7] & 7); }
int lv_text_width(const char *s, int scale) { int w = 0; for (; *s; s++) w += (sim_glyph_w(*s) + 1) * scale; return w; }
void lv_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale)
{
  int w = lv_text_width(s, scale), h = 8 * scale, cx = x;
  if (sim.n_lvt < 24) snprintf(sim.lvt[sim.n_lvt++], SIM_TEXT_LEN, "%s", s);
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
}

// DipStick's own text goes through dt_text(). The linker hands every call to this first
// (--wrap in check_lv.sh), so the script can read the screen and tap what it says.
void __real_dt_text(int x, int y, const dt_font_t *f, dt_color_t c, int align, const char *s);
void __real_dt_gfx_begin(dt_color_t background);
void __wrap_dt_gfx_begin(dt_color_t background) { sim.n_txt = sim.txt_bad = 0; __real_dt_gfx_begin(background); }
void __wrap_dt_text(int x, int y, const dt_font_t *f, dt_color_t c, int align, const char *s)
{
  if (s && *s && sim.n_txt < SIM_TEXTS) {
    int w = dt_text_width(f, s), left = align == DT_CENTER ? x - w / 2 : align == DT_RIGHT ? x - w : x, bad = 0;
    if (left < 0 || left + w > DT_W || y < 0 || y + f->height > DT_H) bad = 1;     // leaves the screen
    for (const char *p = s; *p; p++) if ((uint8_t)*p < f->first || (uint8_t)*p > f->last) bad = 1;   // no such glyph
    if (bad && !sim.txt_bad++) snprintf(sim.txt_bad_s, sizeof sim.txt_bad_s, "%s", s);
    sim.txt[sim.n_txt].x = (int16_t)left; sim.txt[sim.n_txt].y = (int16_t)y;
    sim.txt[sim.n_txt].w = (int16_t)w; sim.txt[sim.n_txt].h = f->height;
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

int lv_flash_erase(uint32_t addr, uint32_t len)
{
  sim.flash_calls++;
  if (!sim_flash_inside(addr, len)) return sim_flash_refuse("erase outside the area", addr, len);
  if (addr & (LV_FLASH_SECTOR - 1)) return sim_flash_refuse("erase not on a sector boundary", addr, len);
  if (len & (LV_FLASH_SECTOR - 1)) sim_flash_refuse("erase of part of a sector (the whole sector goes)", addr, len);
  if (sim.flash_fail > 0) { sim.flash_fail--; return 0; }
  uint32_t sectors = (len + LV_FLASH_SECTOR - 1) / LV_FLASH_SECTOR;
  int cut = sim.flash_cut && --sim.flash_cut == 0;
  if (cut) sectors = sectors / 2;                   // the power goes half-way through
  sim_flash_writable(1);
  memset(SIM_FLASH + (addr - LV_FLASH_BASE), 0xFF, (size_t)sectors * LV_FLASH_SECTOR);
  sim_flash_writable(0);
  sim_flash_touched(addr, sectors * LV_FLASH_SECTOR);
  sim.flash_sectors += sectors;
  if (cut) sim_halt(HALT_POWER_CUT);
  sim_tick((uint64_t)sectors * US_ERASE);
  return 1;
}
int lv_flash_write(uint32_t addr, const void *data, uint32_t len)
{
  const uint8_t *b = data;
  uint8_t *cell = SIM_FLASH + (addr - LV_FLASH_BASE);
  sim.flash_calls++;
  if (!sim_flash_inside(addr, len + (len & 1))) return sim_flash_refuse("write outside the area", addr, len);
  if (addr & 1) return sim_flash_refuse("write at an odd address", addr, len);
  if (sim.flash_fail > 0) { sim.flash_fail--; return 0; }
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
  sim.flash_words += i / 2;
  if (cut) sim_halt(HALT_POWER_CUT);
  sim_tick((uint64_t)(i / 2) * US_PROGRAM);
  return ok;
}

//------------------------------------------------------------------------------
// The port itself
//------------------------------------------------------------------------------
#undef I                                  // complex.h's; the maths above uses _Complex_I
#include "../../LITEVNA64/dipstick.c"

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
static const char *const view_name[] = {"MENU", "CHECK", "MULTI", "GROUPS", "BANDS", "CAL_SETUP", "CAL_STEP", "CAL_DONE", "SETTINGS",
                                        "ABOUT", "SAVED", "TUNE", "KEYPAD", "CHART", "CABLE", "HELP", "CABLE_TBL", "COAXT", "ADV"};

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
  sim.deadline = sim.us + 600 * 1000 * MS;          // nothing in DipStick takes ten minutes
  if (setjmp(sim.halt)) { sim.in_poll = 0; return 0; }
  sim.in_poll = 1;
  dipstick_poll();
  sim.in_poll = 0;
  sim.us += US_LOOP;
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
    sim_levels();
    if (++turns > 5000000) { printf("  FAIL the script is stuck\n"); sim.fails++; return; }
  } while (sim.n_ev || sim.keys || sim.touch || sim.us < sim.script_end);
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
// read once as it ends and dropped by the debounce (20 ms for the jog, 3 ms for the panel). A
// person sees that nothing happened and presses again: so do these, and the script counts them.
static int was_read(int debounce_ms) { return sim.seen && sim.seen_to - sim.seen_from >= debounce_ms * MS; }
static void again(const char *what)
{
  sim.unseen++;
  printf("       (a %s was lost: the unit was not reading while it lasted. Made again.)\n", what);
}
// People are not in step with the unit: the pause before a press is 0.3 to 0.9 s, never twice the same
static int gap(void) { return T_GAP + sim.gestures++ % 600 * 131 % 600; }
static void press(int mask, int ms)
{
  for (int i = 0; i < 5; i++) {
    sim.seen = 0;
    jog_at(gap(), mask, ms); run();
    if (was_read(20) || !sim.powered) return;
    again("jog press");
  }
}
static void tap_for(int x, int y, int ms)
{
  for (int i = 0; i < 5; i++) {
    sim.seen = 0;
    touch_at(gap(), x, y, ms); run();
    if (was_read(3) || !sim.powered) return;
    again("tap");
  }
}
static void click_right(void) { press(LV_KEY_RIGHT, T_CLICK); }
static void click_left(void)  { press(LV_KEY_LEFT, T_CLICK); }
static void hold_right(void)  { press(LV_KEY_RIGHT, T_HOLD); }      // the push: select
static void hold_left(void)   { press(LV_KEY_LEFT, T_HOLD); }       // the long push: back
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
// Tap a key of the bottom row by its label. The arrow keys are drawn, not written: those are
// found through the key layout.
static void tap_key(const char *label)
{
  int x, y;
  if (find_text(label, 1, &x, &y)) { tap(x, y); return; }
  x = -1;
  if (!strcmp(label, DT_KEY_UP) || !strcmp(label, DT_KEY_DOWN))
    for (int px = 0; px < DT_W; px++) {
      int k = dt_key_at(&M, px);
      if (k >= 0 && M.keys[k] && !strcmp(M.keys[k], label)) { x = px + 12; break; }
    }
  if (x < 0) { nothing_says(label); return; }
  tap(x, DT_KEYS_Y + 16);
}
// Row i of the list on screen
static int item(int i, const char *label, const char *value)
{
  return i < M.n_items && M.items[i].label && !strcmp(M.items[i].label, label) &&
         (!value || (M.items[i].value && !strcmp(M.items[i].value, value)));
}
// Where the last touch landed, as the firmware worked it out, on the picture
static void touch_landed(int *x, int *y) { int lx, ly; touch_position(&lx, &ly); dt_touch_to_portrait(lx, ly, x, y); }

// PORT 1
static void attach(int dev) { sim.dev = dev; sim.rng = SIM_SEED; }
static void antenna(double hz, double q, double ohms) { sim.dev_f = hz; sim.dev_q = q; sim.dev_r = ohms; attach(DEV_ANTENNA); }
static void resistor(double ohms) { sim.dev_r = ohms; attach(DEV_RESISTOR); }
// The largest distance, over the last full sweep, between what DipStick holds and what is on PORT 1
static double sweep_error(void)
{
  double worst = 0;
  for (int i = 0; i < sweep_points; i++) {
    double complex g = sim_port(getFrequency(i));
    double e = hypot(measured[0][i][0] - creal(g), measured[0][i][1] - cimag(g));
    if (e > worst) worst = e;
  }
  return worst;
}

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
  sim.n_ev = sim.keys = sim.touch = 0;
  sim.script_end = 0;
  memset(sim.fb, 0, sizeof sim.fb);
  sim.n_txt = sim.n_lvt = 0;
}
static void power_on(void)
{
  power_off();
  sim_statics_call(1);
  sim.us = 0; sim.powered = 1; sim.halt_why = HALT_NONE;
  sim.rot_alt = sim.backlight = sim.avg = sim.capture = 0;
  sim.rng = SIM_SEED;
  sim.latch_arm = LATCH_BLIT; sim.latch_have = 0;     // the power-on screen, as it is when the menu starts to cover it
}
static void off_on(void) { power_on(); poll(); }      // and the first turn of the main loop: start-up

// Screenshots
static void save_picture(const char *name, uint16_t px[LV_H][LV_W])
{
  char path[96];
  snprintf(path, sizeof path, "out_lv/%s.ppm", name);
  FILE *f = fopen(path, "wb");
  if (!f) { printf("  FAIL can't write %s\n", path); sim.fails++; }
  else {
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
}
static void shot(const char *name)
{
  if (sim.txt_bad) { printf("  FAIL %s: %d text(s) leave the screen or lack a glyph, first \"%s\"\n", name, sim.txt_bad, sim.txt_bad_s); sim.fails++; }
  if (dt_gfx_overflow()) { printf("  FAIL %s: more on the screen than the drawing memory holds\n", name); sim.fails++; }
  save_picture(name, sim.fb);
}
static void shot_latch(const char *name)
{
  if (!sim.latch_have) { printf("  FAIL %s: nothing was kept\n", name); sim.fails++; return; }
  save_picture(name, sim.latch);
  sim.latch_have = 0;
}

static int flash_blank(uint32_t addr, uint32_t len)
{
  for (uint32_t i = 0; i < len; i++) if (SIM_FLASH[addr - LV_FLASH_BASE + i] != 0xFF) return 0;
  return 1;
}

// Antenna Check after a full sweep, read off the screen: the BEST SWR line must give the antenna's
// own SWR to 0.03 and its frequency to one sweep step or 0.05%, whichever is more (the bottom of
// a dip is flat, and the noise decides which point of it reads lowest)
static void check_reading(const char *band, double hz, double swr_at_dip)
{
  char b[240];
  const char *line = "(no such line)";
  double swr = 0, mhz = 0, tol = fmax(getFrequencyStep(), hz * 0.0005);
  for (int i = 0; i < sim.n_txt; i++)
    if (sscanf(sim.txt[i].s, "%lf at %lf MHz", &swr, &mhz) == 2) { line = sim.txt[i].s; break; }
  snprintf(b, sizeof b, "%s: BEST SWR on the screen is \"%s\"; the antenna is %.2f at %.3f MHz", band, line, swr_at_dip, hz / 1e6);
  expect(b, says("BEST SWR") && fabs(swr - swr_at_dip) < 0.03 && fabs(mhz * 1e6 - hz) <= tol + 500);
  snprintf(b, sizeof b, "%s: every point of the sweep within 0.005 of what is on PORT 1 (worst %.4f)", band, sweep_error());
  expect(b, sweep_error() < 0.005);
}

// A chart after one sweep with this on PORT 1: the marker's Z line must be there, fit the screen
// and be right, however large the figures. Keeps the length of the longest such line. (With the
// SHORT on, a resistance a shade below zero shows as -0.0: dt_fmt_fixed() keeps the sign.)
static int chart_z_longest;
static void chart_with(int dev, const char *what)
{
  char b[200];
  const char *z = "";
  attach(dev); idle(1);
  for (int i = 0; i < sim.n_txt; i++) if (!strncmp(sim.txt[i].s, "Z ", 2)) z = sim.txt[i].s;
  if ((int)strlen(z) > chart_z_longest) chart_z_longest = (int)strlen(z);
  double complex g = sim_port(M.mk_f), truth = 50 * (1 + g) / (1 - g);
  double size = hypot(M.r, M.x);
  int right = dev == DEV_OPEN ? size > 50000 : dev == DEV_SHORT ? size < 1 :
              fabs(M.x - cimag(truth)) < 0.05 * cabs(truth) && fabs(M.r - creal(truth)) < 0.05 * cabs(truth);
  snprintf(b, sizeof b, "%s with %s on PORT 1: the marker reads R %.1f, X %.1f ohm in a line of %d characters, on the screen",
           M.title, what, M.r, M.x, (int)strlen(z));
  expect(b, U.view == V_CHART && *z && right && !sim.txt_bad && !dt_gfx_overflow());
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
  printf("1. First switch-on, nothing saved\n");
  power_on();
  poll();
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
  printf("2. Getting around with the jog\n");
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
  press(LV_KEY_RIGHT, 3000);
  expect("held for 3 s it opens Settings once and does not go on to change the theme", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0);
  hold_left(); expect_view(V_MENU, M_SETTINGS);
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
  printf("3. Getting around by touch\n");
  tap_text("Settings"); expect_view(V_SETTINGS, 0);
  tap_key("DOWN"); expect_view(V_SETTINGS, 1);
  tap_key("UP"); expect_view(V_SETTINGS, 0);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
  tap_text("Advanced"); expect_view(V_ADV, 0);
  shot("advanced");
  tap_key("MENU"); expect_view(V_MENU, M_ADV);
  tap(40, 8); expect_view(V_HELP, -1);
  // The help page is the H4's: this unit's jog has no push and does not repeat (to be corrected, plan D8)
  expect("the help page still describes the H4's jog (roll, push, hold to keep going)", says("Roll the jog to move (hold it to keep going), push it to open"));
  expect("all of the help page shows", !dt_help_clipped);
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

  // Left on for more than 2 s. dt_ui.c stops waiting for the finger after 2 s and leaves
  // touch_check() believing it is still down. On this port touch_check() is only called while
  // the panel is touched (input_poll() in dipstick.c), so it never sees the finger lift, and
  // every later touch reads as that same finger: touch is dead until the unit is switched off.
  t0 = sim.us + T_GAP * MS;
  touch_at(T_GAP, x, y, 3000); run();
  expect("a finger left on Settings for 3 s opens it once too", U.view == V_SETTINGS && U.sel == 0 && DT_THEME_IDX == 0);
  expect("and the screen changes 2 s after the touch began, when the wait gives up", sim.last_blit_us - t0 > 2000 * MS && sim.last_blit_us - t0 < 2700 * MS);
  tap_key("MENU");
  expect("FAULT, as observed: after that a tap on MENU does nothing", U.view == V_SETTINGS);
  tap_key("DOWN"); tap_text("About");
  expect("FAULT, as observed: nor does any other tap", U.view == V_SETTINGS && U.sel == 0);
  hold_left(); expect_view(V_MENU, M_SETTINGS);     // the jog still works
  off_on();
  expect_view(V_MENU, M_CAL);
  tap_text("Settings");
  expect("off and on brings touch back", U.view == V_SETTINGS);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
}

static void t_calibrate_hf(void)
{
  printf("4. Calibrating HF with the jog\n");
  click_left(); click_left(); expect_view(V_MENU, M_CAL);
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
}

static void t_check_20m(void)
{
  printf("5. Antenna Check on 20m\n");
  antenna(14.2e6, 20, 60);
  hold_right(); expect_view(V_CHECK, -1);             // the main key of the Calibrated screen
  idle(1);
  expect("with no band chosen it sweeps the whole calibrated range and finds the dip near 14.2 MHz",
         dt_band < 0 && frequency0 == 1500000 && frequency1 == 31000000 && fabs(U.res.f_dip - 14.2e6) <= getFrequencyStep() && says("CAL OK"));
  shot("check_whole_range");
  hold_left(); expect_view(V_MENU, M_CHECK);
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
  // U.have and U.res are left from the sweep before (here the whole range, where the target was
  // 16.25 MHz and read HIGH) and are drawn under the new band's name until its first sweep is in
  expect("FAULT, as observed: the first frame for 20m shows the last sweep's result, not Sweeping...",
         kept_says("20m") && kept_says("BEST SWR") && kept_says("HIGH") && !kept_says("Sweeping..."));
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
  check_reading("20m, the same reading failing three times", 14.2e6, 1.20);
  sim.noise_off = 0;
  // The first point of a sweep has no reading before it. sweep() in dipstick.c then uses a raw
  // reading of zero, and with a calibration in use that corrects to very nearly a perfect match.
  sim.fail_after = sim.readings; sim.meas_fail = 3;
  idle(1);
  note("the first point failing three times reads as SWR %.2f", U.res.swr);
  expect("FAULT, as observed: when it is the first point that fails three times, the screen says BEST SWR 1.07 at low edge and to SHORTEN",
         sim.meas_fail == 0 && U.res.swr < 1.10 && U.res.f_dip == frequency0 && says("1.07 at low edge") && says("dip is outside the sweep"));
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
  printf("6. Off and on again\n");
  int words = sim.flash_words;
  off_on();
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
  printf("7. Calibrating VHF/UHF by touch, with the wrong parts on the way\n");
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

  printf("8. Antenna Check on 2m\n");
  tap_key("ANTENNA CHECK"); expect_view(V_CHECK, -1);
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
  printf("9. A band with no calibration, and an OPEN step done with the LOAD\n");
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
  printf("10. 1 to 3 GHz, and the 2.4 GHz band\n");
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
  printf("11. Charts\n");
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
  // to hundreds of thousands of ohms and more. build_chart() in dt_screens.c once had room for 23
  // characters in that line and wrote past them.
  static const char *const with_shot[3] = {"chart_rx_open", "chart_swr_short", "chart_smith_nothing"};
  for (int c = 0; c < 3; c++) {
    chart_with(DEV_OPEN, "the OPEN");   if (c == 0) shot(with_shot[c]);
    chart_with(DEV_SHORT, "the SHORT"); if (c == 1) shot(with_shot[c]);
    chart_with(DEV_NOTHING, "nothing"); if (c == 2) shot(with_shot[c]);
    tap_key("CHART");
  }
  expect("with the OPEN on, the line was longer than the 23 characters it once had room for", chart_z_longest > 23);
  expect("three presses of CHART come round to R + jX again", U.view == V_CHART && U.chart == DT_CHART_RX);
  antenna(2440e6, 12, 75);
  hold_left(); expect_view(V_MENU, M_SWR);

  printf("12. Multi-band Scan\n");
  antenna(14.2e6, 20, 60);
  uint64_t t0 = sim.us + T_GAP * MS;
  tap_text("Multi-band Scan"); expect_view(V_MULTI, -1);
  note("the HF scan held the unit for %.1f s", (sim.us - t0) / 1e6);
  expect("ten HF bands scanned, 20m best at 1.20 near 14.200, 40m HIGH", U.multi_n == 10 && U.multi_state[9] == 1 &&
         fabs(U.multi_swr[5] - 1.20) < 0.03 && says("1.20 \x80 14.") && item(3, "40m", "HIGH"));
  shot("multi_hf");
  tap_text("20m"); expect_view(V_CHECK, -1);
  expect("tapping the 20m row opens it in Antenna Check", dt_band == 5);
  idle(1);

  printf("13. Saved results\n");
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
}

static void t_tune(void)
{
  printf("14. Tune Mode\n");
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
  hold_left(); expect_view(V_MENU, M_TUNE);
}

static void t_settings(void)
{
  printf("15. Settings\n");
  tap_text("Settings"); expect_view(V_SETTINGS, 0);
  int words = sim.flash_words;
  hold_right();
  expect("select on Theme: the next theme, NIGHT, saved at once", DT_THEME_IDX == 1 && item(S_THEME, "Theme", "NIGHT") && shown("NIGHT") == 1 && sim.flash_words > words &&
         (((const config_t *)CONFIG_ADDR)->_reserved[0] & 15) == 1);
  shot("settings_night");
  for (int i = 0; i < 4; i++) tap_key("CHANGE");
  expect("four more and it is back on the first, DT", DT_THEME_IDX == 0 && item(S_THEME, "Theme", "DT") && shown("DT") == 2);   // and the logo

  // Screen. The value is worded for the V2_2 port, where the other way up is the normal one:
  // on this unit the picture as first switched on is called "Flipped"
  expect("the picture as first switched on is listed as Flipped", !(DT_CFG_FLAGS & DT_FLAG_ROT_ALT) && !sim.rot_alt && item(S_SCREEN, "Screen", "Flipped"));
  tap_text("Screen");
  expect("Screen turns the picture half a turn and saves that; the row now says Normal",
         sim.rot_alt == 1 && item(S_SCREEN, "Screen", "Normal") && (((const config_t *)CONFIG_ADDR)->_reserved[1] & DT_FLAG_ROT_ALT));
  shot("settings_turned");
  expect_view(V_SETTINGS, S_SCREEN);
  click_right();
  expect("turned, a click right moves the highlight up", U.sel == S_SCREEN - 1);
  click_left();
  expect("and a click left moves it down", U.sel == S_SCREEN);
  hold_right();
  expect("holding right is still select: the picture turns back", sim.rot_alt == 0);
  hold_right();
  expect("and round again", sim.rot_alt == 1);
  tap_text("About"); expect_view(V_ABOUT, -1);      // touch follows the turned picture
  tap_key("BACK"); expect_view(V_SETTINGS, S_ABOUT);
  off_on();
  expect("after off and on the picture is turned as it was left", sim.rot_alt == 1 && U.view == V_CHECK);
  // The setting is read after the power-on screen is drawn, so to someone who keeps the unit
  // the other way up that screen is upside down for as long as it shows
  note("the power-on screen stood for %.2f s before the first frame began to cover it", (sim.latch_us - sim.lvt_us) / 1e6);
  expect("but the power-on screen was drawn before the setting was read: not turned", sim.lvt_rot == 0);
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

  tap_text("Reference");
  expect("Reference: 75 ohm, shown in the status bar", (DT_CFG_FLAGS & DT_FLAG_Z75) && says("75 \x7f"));
  shot("settings_75_ohm");
  resistor(75);
  tap_key("MENU"); tap_text("Antenna Check"); expect_view(V_CHECK, -1);
  idle(1);
  expect("a 75 ohm resistor then reads SWR 1.00", fabs(U.res.swr - 1.0) < 0.02);
  shot("check_75_ohm");
  tap_key("MENU"); tap_text("Settings"); tap_text("Reference");
  expect("back on 50 ohm", !(DT_CFG_FLAGS & DT_FLAG_Z75));
  tap_key("MENU"); tap_text("Antenna Check"); idle(1);
  expect("where the same resistor reads 1.50", fabs(U.res.swr - 1.5) < 0.02);
  antenna(14.2e6, 20, 60);

  // Firmware update. dt_ui.c calls ui_enter_dfu() only when __DFU_SOFTWARE_MODE__ is defined, and
  // this port does not define it: the second press does nothing (the README says it restarts
  // the unit in its bootloader).
  tap_key("MENU"); tap_text("Settings");
  tap_text("Firmware update");
  expect("Firmware update, first press: press again", U.dfu_armed && says("press again"));
  shot("settings_firmware_update");
  tap_text("Firmware update");
  expect("second press: nothing happens, the unit does not go to its bootloader", sim.powered && sim.bootloader == 0 && U.view == V_SETTINGS && U.dfu_armed);
  click_right();
  expect("moving the highlight disarms it", !U.dfu_armed);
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
  printf("16. Touch calibration\n");
  expect_view(V_SETTINGS, -1);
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

static void t_about(void)
{
  printf("17. About\n");
  tap_text("About"); expect_view(V_ABOUT, -1);
  expect("About shows DT-1.16 and LiteVNA 64 port with the build's name", says("DT-1.16 \x80 LiteVNA 64 port " DT_BUILD) && says("DipStick"));
  // The credits paragraph is the V2_2 port's
  expect("its credits still say the port runs on the NanoVNA V2 firmware", says("This port runs on the NanoVNA V2 firmware (nanovna-v2)"));
  shot("about");
  for (int i = 0; i < 5; i++) tap(160, 300);
  expect("five taps on the page bring up DUDE APPROVED", says("DUDE APPROVED"));
  shot("about_approved");
  hold_right(); expect_view(V_SETTINGS, S_ABOUT);     // select leaves the page too
  hold_right(); expect_view(V_ABOUT, -1);
  hold_left(); expect_view(V_SETTINGS, S_ABOUT);
  tap_key("MENU"); expect_view(V_MENU, M_SETTINGS);
}

static void t_start_faults(void)
{
  printf("18. Start-up with something wrong\n");
  sim.init_result = LV_NO_CLOCK;
  off_on();
  expect("no reference clock: it says so and stops", port_said("No reference clock") && port_said("DipStick cannot measure without it.") && !U.active);
  expect("the same screen tells how to go back to the stock firmware", port_said("To go back to the stock firmware: switch on"));
  shot("stop_no_clock");
  uint64_t blit = sim.last_blit_us;
  long caps = sim.captures;
  jog_at(T_GAP, LV_KEY_RIGHT, T_HOLD); touch_at(2000, 160, 240, T_TAP); run();
  expect("stopped: nothing measures, nothing is drawn, jog and touch do nothing", sim.captures == caps && sim.last_blit_us == blit && !U.active);

  sim.init_result = LV_NO_SYNTH;
  power_on();
  uint64_t t0 = sim.us;
  poll();
  expect("signal source silent: a warning under the power-on screen for 3 s, then the menu all the same",
         strstr(sim.lvt[2], "Signal source does not answer") && sim.us - t0 > 3000 * MS && U.view == V_CHECK);
  shot_latch("power_on_no_signal_source");
  sim.init_result = 0;

  // Plugged into a computer as it starts. dipstick_poll() means to let the computer set up USB
  // first, for 3 s at most. It notes the time of its first call as `now | 1`, so that 0 can mean
  // "not noted yet". When `now` is even that is 1 ms in the future, `now - first` wraps round
  // to a huge number, and the unit starts at once. AetherVNA starts its millisecond count as the
  // main loop begins, so the first call always comes at 0 ms.
  power_on();
  sim.usb_busy_until = 1200 * MS;
  while (sim.powered && !U.active && sim.us < 10000 * MS) poll();
  note("with a computer busy on USB for 1.2 s, the unit started its screen %.2f s after switch-on", sim.lvt_us / 1e6);
  expect("FAULT, as observed: it does not wait for the computer at all", U.active && sim.lvt_us < 1200 * MS);
  // The wait itself works when the first call comes at an odd millisecond
  power_on();
  sim.us = 1 * MS;
  sim.usb_busy_until = 1200 * MS;
  while (sim.powered && !U.active && sim.us < 10000 * MS) poll();
  expect("had the first call come at 1 ms, it would have waited the 1.2 s", U.active && sim.lvt_us > 1200 * MS && sim.lvt_us < 1700 * MS);
  power_on();
  sim.us = 1 * MS;
  sim.usb_busy_until = 60000 * MS;
  while (sim.powered && !U.active && sim.us < 10000 * MS) poll();
  expect("and 3 s, no more, for a computer that never finishes", U.active && sim.lvt_us > 3000 * MS && sim.lvt_us < 3500 * MS);
  sim.usb_busy_until = 0;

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
  sim.usb_busy_from = sim.usb_busy_until = 0;
}

static void t_flash(void)
{
  printf("19. This band only, and the calibration slots' place in flash\n");
  off_on();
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

  printf("20. Flash that fails, and power lost while saving\n");
  tap_key("MENU"); tap_text("Calibrate"); tap_text("HF all bands");
  attach(DEV_OPEN); tap_key("MEASURE");
  attach(DEV_SHORT); tap_key("MEASURE");
  attach(DEV_LOAD);
  sim.flash_fail = 1;                               // the erase before the save is refused by the chip
  tap_key("MEASURE"); expect_view(V_CAL_DONE, -1);
  expect("a save that fails is reported: Not saved", U.cal_save_bad && says("Not saved") && says("Measured, but flash didn't keep it"));
  // The paragraph under it is the H4's
  expect("its explanation still speaks of H4s whose chip reports 128 KB", says("On H4s whose chip reports 128 KB of flash"));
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
  expect("the other HF bands are back to NO CAL", item(3, "40m", "NO CAL") && item(5, "20m", NULL) && !item(5, "20m", "NO CAL"));
  shot("bands_hf_after_power_cut");
  expect("no flash rule was broken through any of it", sim.flash_bad == 0);

  printf("21. The console's capture and erase\n");
  tap_key("BACK"); tap_key("BACK"); expect_view(V_CHECK, -1);
  idle(1);
  uint64_t before = golden_hash(sim.fb, sizeof sim.fb);
  sim.capture_px = 0;
  dipstick_screenshot();
  expect("capture redraws the whole screen once with the copy switched on, and off again after",
         sim.capture_px == (long)LV_W * LV_H && !sim.capture && golden_hash(sim.fb, sizeof sim.fb) == before);
  dipstick_erase_all();
  expect("erase clears settings, results and all five calibrations", flash_blank(LV_FLASH_BASE, STORE_SIZE) && sim.flash_bad == 0);
  expect("until the next start the unit carries on with what it has in memory", U.view == V_CHECK && dt_cal_ok());
  off_on();
  expect("after off and on it is a new unit again: main menu, Calibrate, START HERE", U.view == V_MENU && U.sel == M_CAL && says("START HERE") && dt_band < 0);
  shot("menu_after_erase");
}

static void t_lost_click(void)
{
  printf("22. A click while the screen is being redrawn\n");
  expect_view(V_MENU, M_CAL);
  idle(1);
  click_right(); expect_view(V_MENU, M_ADV);
  // The redraw that answers one click is when the next one arrives, start to finish
  sim.click_in_redraw = 1;
  click_right();
  expect("a click that begins and ends inside a redraw is lost: the highlight moved once, not twice", U.view == V_MENU && U.sel == M_SETTINGS && !sim.click_in_redraw);
}

int main(int argc, char **argv)
{
  setvbuf(stdout, NULL, _IOLBF, 0);
  printf("DipStick for the LiteVNA 64 in the simulator (build %s %s)\n", DT_BUILD, DT_BUILD_ID);
  signal(SIGALRM, sim_out_of_time);
  alarm(SIM_REAL_SECONDS);
  sim_flash_map();
  sim_statics_call(0);
  sim.vbat_mv = 3950;
  sim.touch_gain[0] = sim.touch_gain[1] = 1;
  mkdir("out_lv", 0777);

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

  printf("23. Over the whole run\n");
  printf("       %d of the script's %d presses and taps were lost and had to be made again\n", sim.unseen, sim.gestures);
  // Some are lost by rights (Tune Mode reads the jog and the panel less than half the time), but few
  expect("no more than 1 press or tap in 25 had to be made again", sim.unseen * 25 <= sim.gestures);
  if (sim.flash_bad) printf("       first: %s\n", sim.flash_bad_s);
  expect("the firmware never broke a flash rule", sim.flash_bad == 0);
  expect("and never wrote outside its own 44 KB at the start of the area", sim.flash_hi <= LV_FLASH_BASE + STORE_SIZE);
  expect("nothing was drawn off the panel", sim.lcd_bad == 0);

  sim.fails += golden_finish(argc, argv);
  printf("\n%s: %d failure(s)\n", sim.fails ? "FAILED" : "ALL PASSED", sim.fails);
  return sim.fails != 0;
}
