/*
 * DipStick for the LiteVNA 64: what the Antenna Guide needs of the port.
 *
 * Part of dipstick.c, which includes this file after dt_ui.c (DT_GUIDE): it is
 * not compiled on its own. The guide's screens and flow are in
 * ../vna_modules/dt_guide.c; here is what touches the unit (plan,
 * doc/antenna-guide-plan.md, D8, D9 and section 3):
 *
 *  - the measurement job: a measurement is not a loop that keeps the processor
 *    but a job {phase, point, deadline}. While the guide owns the radio,
 *    dipstick_poll() calls gd_poll() where it otherwise sweeps; gd_poll()
 *    measures from the point it had reached until the phase is over, a frame is
 *    due or the jog or the panel asks for attention, and goes back to the main
 *    loop;
 *  - the survey's grid and the trace the graph screen draws;
 *  - the guide's own calibration, in two banks of flash, so that a new one never harms
 *    the one in use;
 *  - what a survey comes to: the maths of ../vna_modules/dt_guide_math.c, asked in the
 *    plan's order, and its answer put into G.d for the screens;
 *  - the guide's part of flash: two wrappers that write nowhere else, and
 *    records that read as "none" after a power cut;
 *  - the USB and battery gates, the breadcrumb, and the screen GUIDE STOPPED.
 *
 * GUIDE_MEASURES, below, is 1: "What is this antenna" measures. Tuning is not
 * built: its phases stop with G-07, and the guide does not lead to them.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#ifdef DT_GUIDE
#include "dt_guide_math.h"

// THE SWITCH. 0: nothing in the guide measures, switches the signal on or writes to flash; what
// would measure leads to "Not in this build yet", and the unit sweeps in the background on the
// guide's screens as on the main menu. 1: the calibration and the survey run as jobs, the guide
// owns the radio while it is open, and the USB rule (section 3, rule 8) is in force.
#ifndef GUIDE_MEASURES
#define GUIDE_MEASURES 1
#endif

#ifdef __arm__
#define GP_NOINIT __attribute__((section(".noinit")))      // start-up clears .bss only (aether/main.c, link.ld)
#else
#define GP_NOINIT
#endif
#ifndef GP_CRUMB_HOOK
#define GP_CRUMB_HOOK() do {} while (0)                     // the simulator's: it can stop the unit at this point
#endif
#ifndef GP_GRID_IS
#define GP_GRID_IS(n) ((n) == GP_GRID_POINTS)               // (the simulator's: it can make this check fail)
#endif

//------------------------------------------------------------------------------
// GUIDE STOPPED (section 3, rule 6b): state that cannot be trusted. The signal
// goes off, the screen is drawn with the port's own text call, since DipStick's
// drawing memory cannot be trusted either, and nothing more is done: the loop
// keeps the watchdog and USB served and never ends. It restarts nothing.
// (Its own five characters of text carry no guard word: a guard is checked as a
// function returns, and this one never does. It is one function in the image,
// which takes its code as a number: compile.sh reads the code off the call.)
//------------------------------------------------------------------------------
static __attribute__((noreturn, noinline, noclone)) GD_FN void gp_halt(uint8_t code) {
  char s[5] = {'G', '-', (char)('0' + code / 10 % 10), (char)('0' + code % 10), 0};
  lv_rf_off();
  lv_set_averaging(0);
  lv_fill(0, 0, LV_W, LV_H, C_BG);
  centred(190, "GUIDE STOPPED", C_BAD, 2);
  centred(226, s, C_TEXT, 2);
  centred(270, "Let go of the jog. Switch off and on.", C_TEXT, 1);
  for (;;) lv_ms();
}
// Where a guide function goes that finds the guard word of its stack frame changed as it returns
// (GD_GUARD in dt_guide.h; __stack_chk_fail() in dipstick.c is this and nothing else)
static inline __attribute__((noreturn, always_inline)) void gp_guard_failed(void) { gp_halt(GD_STOP_CANARY); }

//------------------------------------------------------------------------------
// The breadcrumb (rule 5). Set on the way into every pass of gd_poll() while
// the guide has the radio, every handler of the guide, the opening of the
// guide and the console's erase, and cleared on the way out: it is never set
// while the main loop runs. Found set as the unit starts, the last run ended
// inside one of them (the watchdog, or the power switch), and the guide's
// first screen says in which step.
//------------------------------------------------------------------------------
#define GP_CRUMB_MAGIC 0x47644372u                        // "rCdG"
static struct { uint32_t magic, check; uint8_t step, phase, where, spare; uint16_t point; } gp_crumb_rec GP_NOINIT;
static uint8_t gp_crumb_step, gp_crumb_where;             // what was found at start-up: the step + 1 (0: nothing), and in which call

static GD_FN uint32_t gp_crumb_sum(void) {
  return ~(gp_crumb_rec.magic ^ ((uint32_t)gp_crumb_rec.step << 24 | (uint32_t)gp_crumb_rec.phase << 16 | gp_crumb_rec.point) ^ ((uint32_t)gp_crumb_rec.where << 8));
}
static GD_FN void gp_crumb_boot(void) {
  if (gp_crumb_rec.magic == GP_CRUMB_MAGIC && gp_crumb_rec.check == gp_crumb_sum() && gp_crumb_rec.step < GD_STEPS) {
    gp_crumb_step = (uint8_t)(gp_crumb_rec.step + 1);
    gp_crumb_where = gp_crumb_rec.where;
  }
  gp_crumb_rec.magic = 0;
}

//------------------------------------------------------------------------------
// The guide's part of flash (D9). guide_port.c erases and writes through these
// two and nothing else. They refuse any address outside the guide's area, which
// the fence in board.c would let through to the user's calibrations, and they
// refuse while the jog reads held.
//------------------------------------------------------------------------------
_Static_assert(LV_GUIDE_BASE >= SLOT_ADDR(SAVEAREA_MAX), "the guide's area begins above the last calibration slot");
_Static_assert(LV_GUIDE_BASE >= LV_FLASH_BASE + STORE_SIZE, "... and above everything else DipStick keeps");
_Static_assert(LV_GUIDE_END <= LV_FLASH_END, "the guide's area ends inside the fence of board.c");
#define GP_FLASH_HELD (-1)                                // not begun: the jog reads held. Nothing was changed
static GD_FN int gp_flash_inside(uint32_t addr, uint32_t len) {
  return addr >= LV_GUIDE_BASE && addr <= LV_GUIDE_END && len <= LV_GUIDE_END - addr;
}
// Both: 1 done and read back right, 0 failed, GP_FLASH_HELD. An address outside the area is a
// fault of the guide's own code: nothing is erased or written, and the guide stops for good.
static GD_FN int gp_flash_erase(uint32_t addr, uint32_t len) {
  if (!gp_flash_inside(addr, len)) gp_halt(GD_STOP_ASSERT);
  if (lv_keys()) return GP_FLASH_HELD;
  return lv_flash_erase(addr, len);
}
static GD_FN int gp_flash_write(uint32_t addr, const void *data, uint32_t len) {
  if (!gp_flash_inside(addr, len)) gp_halt(GD_STOP_ASSERT);
  if (lv_keys()) return GP_FLASH_HELD;
  return lv_flash_write(addr, data, len);
}

// A record: one sector, the header at its start and what it holds after that. What it holds is
// written first and the header last, so that a power cut at any moment leaves a sector that reads
// as "no record". A kind of record has two sectors, written in turn, each with a number one
// higher than the other's: the one written before stays valid until the new one is whole.
// A record that indexes a list of the guide (the shapes, the connectors, the lengths, the kinds,
// the targets) is good only for that list as it was: GUIDE_TABLE_REV says which, and it must be
// raised when one of them changes. The asserts are there to say so.
#define GUIDE_TABLE_REV 1
_Static_assert(sizeof gd_r_i1 / sizeof gd_r_i1[0] == 5,  "the connectors changed: raise GUIDE_TABLE_REV, then this number");
_Static_assert(sizeof gd_r_i2 / sizeof gd_r_i2[0] == 9,  "the shapes changed: raise GUIDE_TABLE_REV, then this number");
_Static_assert(sizeof gd_r_i6 / sizeof gd_r_i6[0] == 5,  "the lengths changed: raise GUIDE_TABLE_REV, then this number");
_Static_assert(sizeof gd_r_t1 / sizeof gd_r_t1[0] == 6,  "the kinds changed: raise GUIDE_TABLE_REV, then this number");
_Static_assert(sizeof gd_target_khz / sizeof gd_target_khz[0] == 10, "the targets changed: raise GUIDE_TABLE_REV, then this number");

typedef struct { uint32_t magic; uint8_t version, table_rev; uint16_t len; uint32_t seq, sum; } gp_head_t;
_Static_assert(sizeof(gp_head_t) == 16, "a record's header is 16 bytes");
#define GP_REC_MAX (LV_FLASH_SECTOR - sizeof(gp_head_t))

static GD_FN uint32_t gp_sum(const gp_head_t *h, const uint8_t *data) {
  uint32_t c = 0xFFFFFFFFu;
  const uint8_t *p = (const uint8_t *)h;
  for (uint32_t i = 0; i < offsetof(gp_head_t, sum) + h->len; i++) {
    c ^= i < offsetof(gp_head_t, sum) ? p[i] : data[i - offsetof(gp_head_t, sum)];
    for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
  }
  return ~c;
}
// The record in the sector at addr, if it is whole and of this kind, version and table revision
static GD_FN const gp_head_t *gp_rec_at(uint32_t addr, uint32_t magic, uint8_t version, uint16_t len) {
  const gp_head_t *h = (const gp_head_t *)(uintptr_t)addr;
  if (h->magic != magic || h->version != version || h->table_rev != GUIDE_TABLE_REV || h->len != len || len > GP_REC_MAX) return NULL;
  if (h->sum != gp_sum(h, (const uint8_t *)(h + 1))) return NULL;
  return h;
}
// The newer of the two at addr and the sector after it, or NULL
static GD_FN const gp_head_t *gp_rec_load(uint32_t addr, uint32_t magic, uint8_t version, uint16_t len) {
  const gp_head_t *a = gp_rec_at(addr, magic, version, len), *b = gp_rec_at(addr + LV_FLASH_SECTOR, magic, version, len);
  if (a && b) return (int32_t)(b->seq - a->seq) > 0 ? b : a;
  return a ? a : b;
}
// Write one, into the sector that does not hold the newest. 1, 0 or GP_FLASH_HELD: the jog was
// pushed before or between its three steps, and the sector written to reads as none
static GD_FN int gp_rec_save(uint32_t addr, uint32_t magic, uint8_t version, const void *data, uint16_t len) {
  const gp_head_t *old = gp_rec_load(addr, magic, version, len);
  gp_head_t h = {magic, version, GUIDE_TABLE_REV, len, old ? old->seq + 1 : 1, 0};
  uint32_t to = old == (const gp_head_t *)(uintptr_t)addr ? addr + LV_FLASH_SECTOR : addr;
  if (len > GP_REC_MAX) gp_halt(GD_STOP_ASSERT);
  h.sum = gp_sum(&h, data);
  int r = gp_flash_erase(to, LV_FLASH_SECTOR);
  if (r != 1) return r;
  if ((r = gp_flash_write(to + sizeof h, data, len)) != 1) return r;
  if ((r = gp_flash_write(to, &h, sizeof h)) != 1) return r;
  return gp_rec_at(to, magic, version, len) != NULL;      // (the chip's word that it was written is not taken for it)
}

// The one record so far: a marker, written when a survey is complete, in the first two state
// sectors. It says that the guide's part of flash can be written and read on this unit, and how
// often it was; and of the last survey, what the board said of its readings: the weakest
// reference signal, and at how many points a reading came with the warning that the receiver
// clipped, that the reference was weak or that conversions were lost (board.h), and how many
// readings were tried again. M4's last result takes its place.
#define GP_MARK_ADDR    LV_GUIDE_STATE
#define GP_MARK_MAGIC   0x4B4D4447u                       // "GDMK"
#define GP_MARK_VERSION 1
#define GP_TRIES 3                                        // readings tried at a point
_Static_assert(GP_MARK_ADDR + 2 * LV_FLASH_SECTOR <= LV_GUIDE_END, "the marker's two sectors are state sectors");
typedef struct { uint32_t surveys; uint16_t points, batt_mv; int16_t temp_mv; uint16_t ref_min, clipped, low_ref, lost, retried; } gp_mark_t;
_Static_assert(sizeof(gp_mark_t) == 20, "the marker is 20 bytes, with no gap in it");
static struct { uint8_t have; gp_mark_t m; } gp_mark;     // as read from flash; have 0: none

// Every field in its range, or the record reads as none
static GD_FN int gp_mark_good(const gp_mark_t *m) {
  return m->surveys >= 1 && m->points >= 2 && m->points <= 1280 && m->batt_mv <= 6000 && m->temp_mv >= 0 && m->temp_mv <= 3300 &&
         m->clipped <= m->points && m->low_ref <= m->points && m->lost <= m->points && m->retried <= m->points * (GP_TRIES - 1);
}
static GD_FN void gp_mark_load(void) {
  const gp_head_t *h = gp_rec_load(GP_MARK_ADDR, GP_MARK_MAGIC, GP_MARK_VERSION, sizeof(gp_mark_t));
  gp_mark.have = 0;
  if (!h) return;
  memcpy(&gp_mark.m, h + 1, sizeof gp_mark.m);
  gp_mark.have = (uint8_t)gp_mark_good(&gp_mark.m);
}

//------------------------------------------------------------------------------
// The gates
//------------------------------------------------------------------------------
// USB (rule 8). A computer that was seen and never set the link up makes AetherVNA's main loop
// hand over to the bootloader after 10 s, on any screen, without asking the jog; and while it is
// setting the link up nothing may keep the processor.
//
// The main loop keeps a note of its own that the link was set up once (aether/main.c,
// was_configured), taken once a turn, just before it calls dipstick_poll(); with that note set
// it never hands over. The port cannot read it and keeps its own. The port's must never be set
// while the main loop's is not, so it is set in one place only, as dipstick_poll() is entered,
// and only if the link read set up there and also as dipstick_poll() last returned: the main
// loop's look lies between those two, and a link cannot be lost and set up again in between.
// The port's note may come a turn late, which costs a turn; it never comes early.
static uint8_t gp_usb_was_set_up;       // the link was set up once: the main loop does not hand over
static uint8_t gp_usb_conf_last;        // the link read set up as dipstick_poll() last returned
static uint8_t gp_usb_seen;             // a computer was seen at some time since switch-on
static GD_API void gp_usb_tick(void) {
  if (!GUIDE_MEASURES) return;
  int s = lv_usb_state();
  if (s & LV_USB_HOST) gp_usb_seen = 1;
  if ((s & LV_USB_CONFIGURED) && gp_usb_conf_last) gp_usb_was_set_up = 1;
}
// What refuses a measurement and what the banner says: a computer seen that has set nothing up,
// or one that is setting the link up now. (One that has just set it up, the port's note not yet
// made, refuses nothing here: gp_usb_clear() lets nothing be measured until the note is made.)
static GD_FN int gp_usb_refuses(void) {
  if (!GUIDE_MEASURES) return 0;
  int s = lv_usb_state();
  if (s & LV_USB_SETTING_UP) return 1;
  return (s & LV_USB_HOST) && !(s & LV_USB_CONFIGURED) && !gp_usb_was_set_up;
}
// ... and once a computer was seen, and until the port's note is made, dipstick_poll() does not go
// back to the main loop with the jog down: the hand-over would restart the chip with the jog
// held, which starts the processor's ROM loader. It takes the turns the main loop would have
// given it instead, so the press is read and answered as on any screen. The jog is read as
// dipstick_poll() is about to return; once it has read down there (or the input code is still
// waiting for it to be let go), only the jog ends this wait, by reading let go for 20 ms: not a
// contact that opens for a moment, not the computer going away (a moment later it may be seen
// again, with the main loop's 10 s long over), and no time limit, which would go back to the
// main loop with the jog still down, the very thing the wait is there to prevent. It is the one
// wait in the port without a deadline. USB and the watchdog are served in it (lv_ms).
// What it cannot do: the main loop hands over by itself when the 10 s are up, and a jog pushed
// in that same moment is held as the chip restarts. Only AetherVNA's own code could close that.
static void poll_turn(void);
static uint8_t gp_usb_pressed;          // the jog read down in that state, and has not since read let go for 20 ms
static GD_API void gp_usb_hold(void) {
  if (!GUIDE_MEASURES) return;
  if (lv_usb_state() & LV_USB_HOST) gp_usb_seen = 1;
  if (gp_usb_seen && !gp_usb_was_set_up) {
    if (key_wait_up || lv_keys()) gp_usb_pressed = 1;
    while (gp_usb_pressed) {
      if (key_is_up()) { gp_usb_pressed = 0; break; }
      lv_sleep_ms(1);
      poll_turn();
    }
  } else gp_usb_pressed = 0;
  gp_usb_conf_last = (lv_usb_state() & LV_USB_CONFIGURED) != 0;
}

// The battery (rule 9): too low to calibrate. A reading of 0 is "not known" and refuses nothing.
#define GUIDE_MIN_BATT_MV 3500
static GD_FN int gp_batt_low(void) {
  if (!GUIDE_MEASURES) return 0;
  int mv = adc_vbat_read();
  return mv > 0 && mv < GUIDE_MIN_BATT_MV;
}

//------------------------------------------------------------------------------
// The survey's grid (D2, D3): steps of 0.5 % from 100 MHz to 3 GHz and of 1 %
// from there to 6 GHz, and a pair of points close on either side of each
// frequency at which the hardware changes something (board.c): the divider's
// edges and the two steps of the receiver's gain. 767 points. The same whole
// numbers on the unit and on a PC: no floating point.
//
// The points are a table in flash (guide_grid.h, 3 KB that RAM does not have to
// spare), and the arithmetic that made the table is here: gp_grid_check() goes
// through the two side by side as each job starts.
//------------------------------------------------------------------------------
#define GP_F_LO   100000u                                 // kHz
#define GP_F_MID 3000000u
#define GP_F_HI  6000000u
#define GP_POINTS_MAX 1280                                // the most a grid, a trace and a calibration bank hold (D2)
#define GP_GRID_POINTS 767
#define GP_EDGES 7
_Static_assert(GP_GRID_POINTS <= GP_POINTS_MAX, "the grid fits the trace");
static const uint32_t gp_edges[GP_EDGES] GD_RO = {187500, 375000, 750000, 1500000, 2800000, 3000000, 5300000};

static GD_FN uint32_t gp_grid_pair(int k) {               // point k of the 14 beside the edges
  uint32_t e = gp_edges[k >> 1], d = e / 10000;           // 0.01 % to each side
  return (k & 1) ? e + d : e - d;
}
static GD_FN uint32_t gp_grid_step(uint32_t f) {          // the point after f, the pairs apart; 0: f was the last
  if (f >= GP_F_HI) return 0;
  uint32_t n = f < GP_F_MID ? f + (f + 100) / 200 : f + (f + 50) / 100;
  if (f < GP_F_MID && n > GP_F_MID) n = GP_F_MID;
  if (n > GP_F_HI) n = GP_F_HI;
  return n;
}
// The grid point by point, lowest first: begin with {GP_F_LO, 0}. 0: there are no more
typedef struct { uint32_t f; int k; } gp_grid_t;          // the next of the steps, and of the 14 points beside the edges
static GD_FN uint32_t gp_grid_next(gp_grid_t *g) {
  uint32_t p = g->k < 2 * GP_EDGES ? gp_grid_pair(g->k) : 0, next;
  if (!p && !g->f) return 0;
  if (p && (!g->f || p <= g->f)) { next = p; g->k++; if (p == g->f) g->f = gp_grid_step(g->f); }
  else { next = g->f; g->f = gp_grid_step(g->f); }
  return next;
}
static const uint32_t gp_khz[] GD_RO = {                  // what the graph draws the trace at, and the survey measures at
#include "guide_grid.h"
};
_Static_assert(sizeof gp_khz / sizeof gp_khz[0] == GP_GRID_POINTS, "the table of guide_grid.h has the grid's 767 points");
// Is `khz`, of n points, the grid? How many points the arithmetic gives, or -1 if the table has
// another number of them or differs at one
static GD_FN int gp_grid_check(const uint32_t *khz, int n) {
  gp_grid_t g = {GP_F_LO, 0};
  int i = 0;
  for (int cap = 0; cap < 2 * GP_POINTS_MAX; cap++) {
    uint32_t f = gp_grid_next(&g);
    if (!f) return i == n ? i : -1;
    if (i >= n || khz[i] != f) return -1;
    i++;
  }
  return -1;
}

//------------------------------------------------------------------------------
// The guide's calibration (D2): what OPEN, SHORT and LOAD read at every point of
// the grid, as read, and what an empty PORT 1 reads, corrected with them, at
// every eighth. The bank that is not in use is written; its header, which holds
// a checksum of all the rest, is erased first and written last. So a calibration
// that is stopped, fails or loses power leaves the one in use as it was. A bank
// is read where it lies: none of it is copied to RAM.
//
//   sector 0        the header: a record as above, gp_cal_rec_t
//   sectors 1 - 15  OPEN, SHORT, LOAD: five sectors each, of which this grid fills three
//   sector 16       the empty port
//------------------------------------------------------------------------------
#define GP_STRIDE 8                                       // the empty port, the antenna-off check and the survey are compared at every eighth point
#define GP_DEC ((GP_GRID_POINTS + GP_STRIDE - 1) / GP_STRIDE)
#define GP_STD_BYTES ((uint32_t)(GP_GRID_POINTS * sizeof(gm_c_t)))
#define GP_STD_ROOM ((GP_POINTS_MAX * 8 + LV_FLASH_SECTOR - 1) / LV_FLASH_SECTOR)        // sectors set aside for one part
#define GP_STD_SECTORS ((GP_GRID_POINTS * 8 + LV_FLASH_SECTOR - 1) / LV_FLASH_SECTOR)    // ... and those it uses
#define GP_CAL_MAGIC   0x4C434447u                        // "GDCL"
#define GP_CAL_VERSION 1
_Static_assert(sizeof(gm_c_t) == 8 && sizeof(gm_q_t) == 4, "a reading is two floats, one kept in 16 bits two halfwords");
_Static_assert((2 + 3 * GP_STD_ROOM) * LV_FLASH_SECTOR <= LV_GUIDE_BANK_SIZE, "header, three parts and the empty port fit a bank");
_Static_assert(GP_DEC * 4 <= LV_FLASH_SECTOR, "the empty port fits its sector");
typedef struct { uint32_t data_sum, grid_sum; uint16_t points, stride, batt_mv; int16_t temp_mv; uint16_t rough[4]; } gp_cal_rec_t;
_Static_assert(sizeof(gp_cal_rec_t) == 24, "the calibration's record is 24 bytes, with no gap in it");
static struct {
  uint32_t bank, build;                                   // the bank in use and the one being written, 0: none
  uint16_t rough[4];                                      // of the one being written: points of each part whose readings never agreed
} gp_cal;

static GD_FN const gm_c_t *gp_std(uint32_t bank, int part) {
  return (const gm_c_t *)(uintptr_t)(bank + (1u + (uint32_t)part * GP_STD_ROOM) * LV_FLASH_SECTOR);
}
static GD_FN const gm_q_t *gp_empty(uint32_t bank) {
  return (const gm_q_t *)(uintptr_t)(bank + (1u + 3u * GP_STD_ROOM) * LV_FLASH_SECTOR);
}
static GD_FN uint32_t gp_crc(uint32_t c, const void *data, uint32_t n) {
  const uint8_t *p = data;
  while (n--) { c ^= *p++; for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u))); }
  return c;
}
static GD_FN uint32_t gp_grid_sum(void) { return ~gp_crc(0xFFFFFFFFu, gp_khz, sizeof gp_khz); }
static GD_FN uint32_t gp_cal_sum(uint32_t bank) {
  uint32_t c = 0xFFFFFFFFu;
  for (int part = 0; part < 3; part++) c = gp_crc(c, gp_std(bank, part), GP_STD_BYTES);
  return ~gp_crc(c, gp_empty(bank), GP_DEC * sizeof(gm_q_t));
}
// The calibration in a bank, if it is whole and was made on this grid
static GD_FN const gp_head_t *gp_cal_at(uint32_t bank) {
  const gp_head_t *h = gp_rec_at(bank, GP_CAL_MAGIC, GP_CAL_VERSION, sizeof(gp_cal_rec_t));
  if (!h) return NULL;
  const gp_cal_rec_t *r = (const gp_cal_rec_t *)(h + 1);
  if (r->points != GP_GRID_POINTS || r->stride != GP_STRIDE || r->grid_sum != gp_grid_sum()) return NULL;
  return r->data_sum == gp_cal_sum(bank) ? h : NULL;
}
static GD_FN void gp_cal_load(void) {
  const gp_head_t *a = gp_cal_at(LV_GUIDE_BANK_A), *b = gp_cal_at(LV_GUIDE_BANK_B);
  gp_cal.build = 0;
  gp_cal.bank = a && (!b || (int32_t)(b->seq - a->seq) < 0) ? LV_GUIDE_BANK_A : b ? LV_GUIDE_BANK_B : 0;
  G.cal = gp_cal.bank != 0;
}
static GD_FN int gp_cal_begun(void) { return gp_cal.build != 0; }
// The header of the bank that was written: from here on that bank is the one in use. 1, 0 or GP_FLASH_HELD
static GD_FN int gp_cal_save(void) {
  if (!gp_cal.build || lv_saves_off) return 0;
  const gp_head_t *old = (const gp_head_t *)(uintptr_t)gp_cal.bank;
  gp_cal_rec_t d = {gp_cal_sum(gp_cal.build), gp_grid_sum(), GP_GRID_POINTS, GP_STRIDE, 0, 0, {0}};
  gp_head_t h = {GP_CAL_MAGIC, GP_CAL_VERSION, GUIDE_TABLE_REV, sizeof d, gp_cal.bank ? old->seq + 1 : 1, 0};
  int mv = adc_vbat_read(), t = lv_temp_mv();
  memcpy(d.rough, gp_cal.rough, sizeof d.rough);
  d.batt_mv = (uint16_t)(mv < 0 ? 0 : mv > 6000 ? 6000 : mv);
  d.temp_mv = (int16_t)(t < 0 ? 0 : t > 3300 ? 3300 : t);
  h.sum = gp_sum(&h, (const uint8_t *)&d);
  int r = gp_flash_erase(gp_cal.build, LV_FLASH_SECTOR);
  if (r != 1) return r;
  if ((r = gp_flash_write(gp_cal.build + sizeof h, &d, sizeof d)) != 1) return r;
  if ((r = gp_flash_write(gp_cal.build, &h, sizeof h)) != 1) return r;
  if (!gp_cal_at(gp_cal.build)) return 0;                 // (the chip's word that it was written is not taken for it)
  gp_cal.bank = gp_cal.build;
  gp_cal.build = 0;
  G.cal = 1;
  return 1;
}
// Points at which the three parts are too alike to correct anything with
static GD_FN int gp_cal_unsolved(uint32_t bank) {
  int n = 0;
  for (int i = 0; i < GP_GRID_POINTS; i++) {
    gm_terms_t t;
    if (gm_cal_terms(gp_std(bank, 0)[i], gp_std(bank, 1)[i], gp_std(bank, 2)[i], &t) != GM_OK) n++;
  }
  return n;
}
// A raw reading at point i, corrected with a bank. 0: it cannot be
static GD_FN int gp_correct(uint32_t bank, int i, float re, float im, gm_c_t *g) {
  gm_c_t raw = {re, im};
  return gm_correct(raw, gp_std(bank, 0)[i], gp_std(bank, 1)[i], gp_std(bank, 2)[i], g) == GM_OK;
}

//------------------------------------------------------------------------------
// The job
//------------------------------------------------------------------------------
enum { GP_IDLE, GP_WAIT_RELEASE, GP_COUNTDOWN, GP_SURVEY, GP_RETAKE, GP_CLOSEUP_1, GP_CLOSEUP_2, GP_CLOSEUP_3, GP_CLOSEUP_4,
       GP_SECOND_READ, GP_FIND, GP_THIRD_MODE, GP_PIN_CHECK, GP_LIVE, GP_CAL_CHUNK, GP_DONE, GP_STOPPED, GP_PHASES };

// What each phase is: the state line of the graph while it runs, whether the signal is on in it,
// how long it may take in all and how many points it may measure (rule 4). A phase with no code
// yet stops the job with GD_STOP_NOT_BUILT, so that the table is whole and nothing is left to
// run by accident.
// A phase's limit has room for one wait for a computer that sets up the USB link (GP_USB_WAIT_MS),
// so that such a wait ends as what it is and not as "took too long". WAIT_RELEASE has not: its
// limit is the one that says the jog was never let go.
#define GP_POINT_MS 80                                    // room for a point: four captures by the source's figures, and as much again
#define GP_COUNT_FROM 3                                   // HANDS OFF 3
#define GP_RETAKES 64                                     // points of a survey that are read again, at most
#define GP_CAL_READS 4                                    // readings of a part at a point: two, and two more if those disagree
#define GP_USB_WAIT_MS 3000                               // as the sweep in dipstick.c waits for a computer setting up the link
typedef struct { uint8_t line, measures, built; uint16_t points; uint32_t limit_ms; } gp_phase_t;
static const gp_phase_t gp_phases[GP_PHASES] GD_RO = {
  [GP_IDLE]         = {GD_PH_READY,     0, 1, 0, 0},
  [GP_WAIT_RELEASE] = {GD_PH_HANDS_OFF, 0, 1, 0, 6000},                   // the jog let go; the finger lifted, or 2 s gone
  [GP_COUNTDOWN]    = {GD_PH_HANDS_OFF, 0, 1, 0, GP_COUNT_FROM * 1000 + GP_USB_WAIT_MS + 1000},   // HANDS OFF 3, 2, 1
  [GP_SURVEY]       = {GD_PH_MEASURING, 1, 1, GP_GRID_POINTS + 1, 15000 + GP_GRID_POINTS * GP_POINT_MS},   // (+ 1: the first reading, thrown away)
  [GP_RETAKE]       = {GD_PH_MEASURING, 1, 1, GP_RETAKES, GP_RETAKES * GP_POINT_MS + GP_USB_WAIT_MS + 1000},
  [GP_CLOSEUP_1]    = {GD_PH_LOOKING,   1, 0, 61, 5000},
  [GP_CLOSEUP_2]    = {GD_PH_LOOKING,   1, 0, 61, 5000},
  [GP_CLOSEUP_3]    = {GD_PH_LOOKING,   1, 0, 61, 5000},
  [GP_CLOSEUP_4]    = {GD_PH_LOOKING,   1, 0, 61, 5000},
  [GP_SECOND_READ]  = {GD_PH_LOOKING,   1, 0, 61, 5000},
  [GP_FIND]         = {GD_PH_MEASURING, 1, 0, 400, 15000 + 400 * GP_POINT_MS},
  [GP_THIRD_MODE]   = {GD_PH_MEASURING, 1, 0, 200, 200 * GP_POINT_MS},
  [GP_PIN_CHECK]    = {GD_PH_MEASURING, 1, 1, GP_DEC + 1, (GP_DEC + 1) * GP_POINT_MS + GP_USB_WAIT_MS + 2000},   // every eighth point: the antenna off, or PORT 1 empty
  [GP_LIVE]         = {GD_PH_READY,     1, 0, 21, 21 * GP_POINT_MS},
  [GP_CAL_CHUNK]    = {GD_PH_MEASURING, 1, 1, GP_GRID_POINTS * GP_CAL_READS + 1, 20000 + GP_GRID_POINTS * 2 * GP_POINT_MS},   // one part
  [GP_DONE]         = {GD_PH_MEASURING, 0, 1, 0, 3000 + GP_USB_WAIT_MS + 1000},   // what was measured is closed and the marker written
  [GP_STOPPED]      = {GD_PH_READY,     0, 1, 0, 0},
};
// What a job of each kind does first, once the jog is let go and the countdown is over
static const uint8_t gp_first[GD_JOBS] GD_RO = {
  [GD_JOB_SURVEY] = GP_SURVEY, [GD_JOB_PIN] = GP_PIN_CHECK, [GD_JOB_CAL] = GP_CAL_CHUNK,
  [GD_JOB_FIND] = GP_FIND, [GD_JOB_LIVE] = GP_LIVE, [GD_JOB_AGAIN] = GP_SECOND_READ,
  [GD_JOB_EMPTY] = GP_PIN_CHECK,
};

#define GP_WHY_USB 0xFF                                   // stopped by the USB rule: not a G-nn code, the screen says what to do
#define GP_TOUCH_LIFT_MS 2000                             // how long a finger still on the panel is waited for (rule 2)
#define GP_COUNT_POINTS 100                               // the countdown comes before a sweep of more points than this
#define GP_FRAME_POINTS 96                                // points between two pictures of the trace as it grows
#define GP_IDLE_MS 5                                      // a turn of the main loop with nothing to measure
#define GP_SURVEY_AVG 1                                   // captures a point (D3)

static struct {
  uint8_t owns;                 // the guide owns the radio: no sweep in the background, and the signal is off unless a job measures
  uint8_t phase, kind, why;     // why: GD_STOP_... or GP_WHY_USB, when phase is GP_STOPPED
  uint8_t shown;                // the screen says how the job ended (it waits for the jog to be let go)
  uint8_t rf, primed;           // the signal is on; the first reading after it came on has been thrown away
  uint8_t touch_stuck;          // the panel read touched for 2 s as the job began: it stops nothing in this run
  uint8_t gap;                  // points in a row without a reading
  uint16_t point, missing;      // the next point of the phase; points without a reading so far
  uint16_t count;               // points measured in this phase, tries and all
  uint16_t ref_min;             // the weakest reference signal of the survey, in ADC counts
  uint16_t clipped, low_ref, lost;   // points of it whose reading came with each of the board's warnings (board.h)
  uint16_t retried;             // readings of it that were tried again
  uint8_t part, erased;         // the calibration part being read, 0 to 2, and the sectors erased for it
  uint16_t wrote;               // points of it that are in flash
  uint16_t again;               // readings of the survey that were made to look at a point again
  uint8_t twice;                // the point being looked at again has been once, and stands alone still
  gm_c_t last;                  // the point before, as read (calibration)
  uint32_t t0, deadline;        // when the phase began, and when it must be over
} gp;
#define GP_CHUNK 64                                       // points of a part that are written to flash at a time
// What the graph draws: how far the reflection is down, in 0.01 dB. While a part is being read
// there is no graph, and its points that are not in flash yet wait here.
static union { int16_t down[GP_POINTS_MAX]; gm_c_t raw[GP_CHUNK]; } gp_buf;
#define gp_trace gp_buf.down
static gm_q_t gp_dec[2][GP_DEC];                          // every eighth point, corrected: of the survey; and with the antenna off, or PORT 1 empty
// What the last whole survey shows, in the maths' own terms (gp_facts)
static struct { gm_fit_t fit; gm_levels_t lv; gm_dips_t dips; uint8_t is_short, cmp_empty, cmp_off, pick[GD_DIPS_MAX]; } gp_is;

static GD_FN int gp_running(void) { return gp.phase != GP_IDLE && gp.phase != GP_STOPPED; }
static GD_FN int gp_owns(void) { return GUIDE_MEASURES && gp.owns; }
static GD_FN int gp_touch_ignored(void) { return gp.touch_stuck; }

// The signal off and averaging back to automatic: on every way out of a measuring phase (rule 7)
static GD_FN void gp_quiet(void) {
  if (gp.rf) lv_rf_off();
  gp.rf = 0;
  lv_set_averaging(0);
}
// A phase begins, at `now` (the caller's reading of the clock, where it has just held one against a limit)
static GD_FN void gp_phase_at(uint8_t phase, uint32_t now) {
  if (phase >= GP_PHASES) gp_halt(GD_STOP_ASSERT);
  if (!gp_phases[phase].measures) gp_quiet();
  else lv_set_averaging(GP_SURVEY_AVG);
  gp.phase = phase;
  gp.point = 0; gp.count = 0;
  gp.t0 = now; gp.deadline = now + gp_phases[phase].limit_ms;
  G.d.phase = gp_phases[phase].line;
  U.dirty = true;
}
static GD_FN void gp_phase(uint8_t phase) { gp_phase_at(phase, lv_ms()); }
// The job stops by itself. The signal goes off at once; the screen changes when the jog reads let go.
static GD_FN void gp_end(uint8_t why) {
  gp_quiet();
  gp.phase = GP_STOPPED;
  gp.why = why;
  gp.shown = 0;
}
// A press, a tap, a change of step or of screen ends it (gd_set_step, gd_leave). 1: one was running
static GD_FN int gp_stop(void) {
  int was = gp_running() || (gp.phase == GP_STOPPED && !gp.shown);
  gp_quiet();
  gp.phase = GP_IDLE;
  gp.shown = 1;
  gp.touch_stuck = 0;
  return was;
}
// The guide is opened, or left for another screen. 1: a job was running, and has ended.
// Either way the last sweep in the background is no longer a result to show (D8): while the guide
// has the radio nothing sweeps, and what is on PORT 1 may be changed there. The screens say
// Sweeping... until the first whole sweep after the guide.
static GD_API int gp_own(int on) {
  if (!GUIDE_MEASURES) return 0;
  int was = gp_stop();
  if (on) lv_rf_off();                                    // whatever the last sweep in the background left on
  gp.owns = (uint8_t)(on != 0);
  swept.whole = 0;
  return was;
}

// Begin a job of `kind` (GD_JOB_...) on the step the guide is on. G.d is the caller's to clear first.
static GD_FN void gp_start(uint8_t kind) {
  if (!GUIDE_MEASURES || kind >= GD_JOBS) return;
  gp_stop();                                              // (gd_set_step() has ended a job that was running: once more, for a caller that has not)
  gp.kind = kind;
  gp.why = 0; gp.shown = 0; gp.primed = 0; gp.gap = 0; gp.missing = 0; gp.ref_min = 0xFFFF;
  gp.clipped = gp.low_ref = gp.lost = gp.retried = 0;
  gp.wrote = 0; gp.erased = 0; gp.again = 0; gp.twice = 0;
  G.d.have = 1;
  G.d.count = GP_COUNT_FROM;
  if (kind == GD_JOB_SURVEY) {
    if (!gp_cal.bank) gp_halt(GD_STOP_ASSERT);            // (gd_measure() asks for a calibration first)
    G.d.trace = gp_trace; G.d.trace_khz = gp_khz;
    G.d.trace_n = 0; G.d.trace_total = GP_GRID_POINTS;
    G.d.ax_lo_khz = GP_F_LO; G.d.ax_hi_khz = GP_F_HI;
  } else if (kind == GD_JOB_CAL) {
    gp.part = G.cal_part;
    if (!gp.part) {                                       // a new one: into the bank that is not in use
      gp_cal.build = gp_cal.bank == LV_GUIDE_BANK_A ? LV_GUIDE_BANK_B : LV_GUIDE_BANK_A;
      memset(gp_cal.rough, 0, sizeof gp_cal.rough);
    }
    if (gp.part > 2 || !gp_cal.build) gp_halt(GD_STOP_ASSERT);
    gp_cal.rough[gp.part] = 0;
  }
  gp_phase(GP_WAIT_RELEASE);
  if (lv_saves_off && (kind == GD_JOB_CAL || kind == GD_JOB_EMPTY)) { gp_end(GD_STOP_FLASH); return; }   // after the console's erase nothing is saved until the unit is switched off
  int n = gp_grid_check(gp_khz, GP_GRID_POINTS);
  if (!GP_GRID_IS(n)) gp_end(GD_STOP_SELF_CHECK);         // the table is not the grid its arithmetic gives
}

// Has the phase run out of time? Asked before every point and in every loop (rule 4)
static GD_FN int gp_late(void) { return (int32_t)(lv_ms() - gp.deadline) >= 0; }

// The job has stopped and the jog is let go: the screen that says so
static GD_FN void gp_show(void) {
  gp.shown = 1;
  gp.phase = GP_IDLE;
  gp.touch_stuck = 0;
  if (!U.active || U.view != V_GUIDE) return;
  if (gp.why == GP_WHY_USB) gd_job_ended(GD_X_USB, 0);
  else gd_job_ended(GD_X_STOPPED, gp.why);
}

// A computer setting up the USB link is waited for, as the sweep in dipstick.c waits, and then the
// gate is asked: one that did not finish in time, or was seen and set nothing up, ends the job.
// The wait has two ends of its own, a count and the clock (rule 4), besides the phase's limit.
// 1: go on. 0: the job has ended, or the pass is over: the jog is down, or the link has just been
// set up and the port's note of that is not yet made (gp_usb_tick: it is, a turn of the main loop on).
static GD_FN int gp_usb_clear(void) {
  uint32_t u0 = lv_ms();
  for (int n = 0; lv_usb_busy() && n < GP_USB_WAIT_MS; n++) {
    if (gp_late()) { gp_end(GD_STOP_DEADLINE); return 0; }
    if (lv_keys()) return 0;
    if (lv_ms() - u0 >= GP_USB_WAIT_MS) break;
    lv_sleep_ms(1);
  }
  if (gp_usb_refuses()) { gp_end(GP_WHY_USB); return 0; }
  if ((lv_usb_state() & LV_USB_CONFIGURED) && !gp_usb_was_set_up) return 0;
  return 1;
}

// One point of a sweep. 1: read, with the reference level in *ref and the board's warnings in
// *warn; 0: no reading; -1: the pass is over, or the job. *tries: readings made
static GD_FN int gp_point(uint32_t khz, float *re, float *im, float *ref, int *warn, int *tries) {
  int ok = -1;
  *tries = 0;
  if (!gp_usb_clear()) return -1;
  for (int n = 0; ok < 0 && n < GP_TRIES; n++) {
    if (gp_late()) { gp_end(GD_STOP_DEADLINE); return -1; }
    if (lv_keys()) return -1;                             // (the job has not ended: the pass has)
    if (++gp.count > gp_phases[gp.phase].points * GP_TRIES) gp_halt(GD_STOP_ASSERT);
    gp.rf = 1;
    ok = lv_measure_s11_khz(khz, re, im, ref);
    ++*tries;
  }
  if (ok < 0) return 0;
  *warn = ok;
  return 1;
}

// What the board said of a reading, for the marker
static GD_FN void gp_note(float ref, int warn) {
  uint16_t level = ref >= 65535.0f ? 0xFFFF : ref > 0 ? (uint16_t)ref : 0;
  if (level < gp.ref_min) gp.ref_min = level;
  if (warn & LV_WARN_CLIP) gp.clipped++;
  if (warn & LV_WARN_LOWREF) gp.low_ref++;
  if (warn & LV_WARN_LOST) gp.lost++;
}
// A point gave no reading. 0: too many have (of `total`), and the job has ended
static GD_FN int gp_missed(int total) {
  gp.gap++; gp.missing++;
  if (gp.gap <= SWEEP_GAP_MAX && gp.missing * 10 <= total) return 1;
  gp_end(GD_STOP_NO_READING);
  return 0;
}
// The first reading after the signal came on is not kept (D3). 1: go on. 0: the pass or the job is over
static GD_FN int gp_prime(void) {
  float re, im, ref;
  int warn, tries;
  if (gp.primed) return 1;
  if (gp_point(gp_khz[0], &re, &im, &ref, &warn, &tries) < 0) return 0;
  gp.primed = 1;
  return 1;
}
// A reading at point i of the survey: corrected, into the trace. 0: it cannot be corrected there
static GD_FN int gp_take(int i, float re, float im) {
  gm_c_t g;
  gm_reading_t r;
  if (!gp_correct(gp_cal.bank, i, re, im, &g) || gm_reading(g, GM.z0_ohm, &r) != GM_OK) return 0;
  gp_trace[i] = r.down;
  if (i % GP_STRIDE == 0) gm_q_of(g, &gp_dec[0][i / GP_STRIDE]);
  return 1;
}
// Does point i of the trace stand alone? The four points around it say where a smooth curve
// would have it. Deeper than 30 dB is noise and is not asked.
static GD_FN int gp_alone(int i) {
  int v[5];
  if (i < 2 || i > GP_GRID_POINTS - 3) return 0;
  for (int k = 0; k < 5; k++) { v[k] = gp_trace[i + k - 2]; if (v[k] > 3000) v[k] = 3000; }
  int due = (4 * (v[1] + v[3]) - v[0] - v[4]) / 6, off = v[2] > due ? v[2] - due : due - v[2];
  int a = v[2] - v[1], b = v[2] - v[3];
  return off > 60 && ((a > 60 && b > 60) || (a < -60 && b < -60));
}
// Such points are read again (D3), so that a single bad reading is neither a dip nor a reason to
// calibrate again. One that still stands alone then is read a second time, and no more: it may be so.
// Here gp.point is how far the trace has been looked through. It moves on before the jog is asked,
// never after: a step of the job is not taken with the jog down (rule 1).
static GD_FN int gp_next_alone(int i) {
  while (i < GP_GRID_POINTS && !gp_alone(i)) i++;
  return i;
}
static GD_FN void gp_retake(void) {
  float re, im, ref;
  int warn, tries;
  if (!gp.twice) gp.point = (uint16_t)gp_next_alone(gp.point);
  lv_sweep_begin();
  while (gp.point < GP_GRID_POINTS && gp.again < GP_RETAKES) {
    int r = gp_point(gp_khz[gp.point], &re, &im, &ref, &warn, &tries);
    if (r < 0) return;
    gp.again++;
    if (r) { gp_note(ref, warn); gp_take(gp.point, re, im); }
    gp.twice = !gp.twice && gp_alone(gp.point);
    if (!gp.twice) gp.point = (uint16_t)gp_next_alone(gp.point + 1);   // (else this point once more)
    input_poll();
    if (operation_requested) return;
  }
  gp_phase(GP_DONE);
}
// The survey: every point of the grid, corrected, into the trace. A point with no reading in three
// tries takes its neighbour's, as in the sweep of dipstick.c; too many of them end the job.
static GD_FN void gp_survey(void) {
  float re, im, ref;
  int warn = 0, tries;
  // Every pass that measures begins by setting the ADC up again (D8). A precaution: between two
  // passes the main loop has had its turn, and what it does there (the temperature reading every
  // 2 s) leaves the ADC as a reading of the jog does, which the sweep of dipstick.c has between
  // every two points. Whether a pass that began without this would differ, only the unit can show.
  lv_sweep_begin();
  if (!gp_prime()) return;
  for (int frame = 0; gp.point < GP_GRID_POINTS; frame++) {
    if (gp.point >= GP_POINTS_MAX) gp_halt(GD_STOP_ASSERT);
    int i = gp.point, r = gp_point(gp_khz[i], &re, &im, &ref, &warn, &tries);
    if (r < 0) return;
    gp.retried = (uint16_t)(gp.retried + tries - 1);
    if (r) { gp.gap = 0; gp_note(ref, warn); }
    else if (!gp_missed(GP_GRID_POINTS)) return;
    if (!r || !gp_take(i, re, im)) {
      gp_trace[i] = i ? gp_trace[i - 1] : 0;
      if (i % GP_STRIDE == 0) {
        gm_q_t none = {0, 0};
        gp_dec[0][i / GP_STRIDE] = i ? gp_dec[0][i / GP_STRIDE - 1] : none;
      }
    }
    G.d.trace_n = ++gp.point;
    if (gp.point >= GP_GRID_POINTS) break;
    input_poll();                                         // a press or a tap: back to the main loop, which decodes it
    if (operation_requested) return;
    if (frame >= GP_FRAME_POINTS) { U.dirty = true; return; }   // ... or a picture of the trace so far
  }
  if (gp_next_alone(0) == GP_GRID_POINTS) { gp_phase(GP_DONE); return; }
  if (lv_keys()) return;                                 // pushed during the last reading: the next pass goes on from here
  gp_phase(GP_RETAKE);
  gp_retake();
}

// One part of the calibration, OPEN, SHORT or LOAD, as read, into the bank that is not in use.
// Two readings a point; if they disagree, two more, and their mean is taken. How many points never
// agreed is kept with the calibration and stops nothing: how steady the unit reads at 6 GHz is not
// known yet.
static GD_FN void gp_cal_chunk(void) {
  uint32_t to = (uint32_t)(uintptr_t)gp_std(gp_cal.build, gp.part);
  int sectors = GP_STD_SECTORS + (gp.part == 0);          // with the first part the bank's old header goes, before anything else
  while (gp.erased < sectors) {
    if (gp_late()) { gp_end(GD_STOP_DEADLINE); return; }
    uint32_t at = gp.part ? to + gp.erased * LV_FLASH_SECTOR : gp.erased ? to + (gp.erased - 1u) * LV_FLASH_SECTOR : gp_cal.build;
    int r = gp_flash_erase(at, LV_FLASH_SECTOR);
    if (r == GP_FLASH_HELD) return;
    if (r != 1) { gp_end(GD_STOP_FLASH); return; }
    gp.erased++;
  }
  lv_sweep_begin();
  if (!gp_prime()) return;
  for (int frame = 0; ; frame++) {
    int n = gp.point - gp.wrote;
    if (n == GP_CHUNK || (n && gp.point == GP_GRID_POINTS)) {
      int r = gp_flash_write(to + gp.wrote * sizeof(gm_c_t), gp_buf.raw, (uint32_t)n * sizeof(gm_c_t));
      if (r == GP_FLASH_HELD) return;                     // the jog was pushed just now: the next pass writes it
      if (r != 1) { gp_end(GD_STOP_FLASH); return; }
      gp.wrote = gp.point;
      n = 0;
    }
    if (gp.wrote == GP_GRID_POINTS) break;
    if (frame >= GP_FRAME_POINTS / 2) { U.dirty = true; return; }
    const gm_c_t *o = gp.part == 2 ? gp_std(gp_cal.build, 0) + gp.point : NULL, *h = o ? gp_std(gp_cal.build, 1) + gp.point : NULL;
    gm_c_t a = {0, 0}, b = {0, 0};
    uint8_t agree = 0;
    int got = 0;
    for (int pair = 0; pair < GP_CAL_READS / 2 && !agree; pair++) {
      float ref;
      int warn, tries, ra = gp_point(gp_khz[gp.point], &a.re, &a.im, &ref, &warn, &tries);
      if (ra < 0) return;
      int rb = gp_point(gp_khz[gp.point], &b.re, &b.im, &ref, &warn, &tries);
      if (rb < 0) return;
      got = ra && rb;
      if (got && gm_agree(a, b, o, h, &agree) != GM_OK) { got = 0; agree = 0; }
    }
    if (got) {
      gp.last.re = (a.re + b.re) * 0.5f; gp.last.im = (a.im + b.im) * 0.5f;
      gp.gap = 0;
      if (!agree) gp_cal.rough[gp.part]++;
    } else if (!gp.point) { gp_end(GD_STOP_NO_READING); return; }   // (no neighbour to take it from)
    else if (!gp_missed(GP_GRID_POINTS)) return;
    gp_buf.raw[n] = gp.last;
    gp.point++;
    input_poll();
    if (operation_requested) return;
  }
  gp_phase(GP_DONE);
}

// Every eighth point, corrected: PORT 1 empty, with the calibration being made; or the antenna
// taken off, with the one in use
static GD_FN void gp_eighths(void) {
  uint32_t bank = gp.kind == GD_JOB_EMPTY ? gp_cal.build : gp_cal.bank;
  float re, im, ref;
  int warn, tries;
  if (!bank) gp_halt(GD_STOP_ASSERT);
  lv_sweep_begin();
  if (!gp_prime()) return;
  while (gp.point < GP_DEC) {
    int i = gp.point * GP_STRIDE, r = gp_point(gp_khz[i], &re, &im, &ref, &warn, &tries);
    gm_c_t g = {0, 0};
    if (r < 0) return;
    if (r) gp.gap = 0;
    else if (!gp_missed(GP_DEC)) return;
    if (r && gp_correct(bank, i, re, im, &g)) gm_q_of(g, &gp_dec[1][gp.point]);
    else {
      gm_q_t none = {0, 0};
      gp_dec[1][gp.point] = gp.point ? gp_dec[1][gp.point - 1] : none;
    }
    gp.point++;
    if (gp.point >= GP_DEC) break;
    input_poll();
    if (operation_requested) return;
  }
  gp_phase(GP_DONE);
}
// How far a job without a graph is, in per cent
static GD_FN int gp_percent(void) {
  if (gp.phase == GP_CAL_CHUNK) return gp.point * 100 / GP_GRID_POINTS;
  if (gp.phase == GP_PIN_CHECK) return gp.point * 100 / GP_DEC;
  return gp.phase == GP_DONE ? 100 : 0;
}

//------------------------------------------------------------------------------
// What the survey comes to (D4). The facts first, once; then the outcome, and
// that again each time an answer, or the dip that is asked about, has changed.
//------------------------------------------------------------------------------
_Static_assert((int)GM_CONF_LIKELY == (int)GD_CONF_LIKELY && (int)GM_CONF_VERY == (int)GD_CONF_VERY && (int)GM_HEAD_RANGE == (int)GD_HEAD_RANGE &&
               (int)GM_HEAD_AND == (int)GD_HEAD_AND && (int)GM_ADAPTER_ON == (int)GD_ADAPTER_ON && (int)GM_ADAPTER_LEFT_OFF == (int)GD_ADAPTER_LEFT_OFF &&
               GM_SHAPE_MAGNET == (int)GD_SHAPE_MAGNET, "the maths and the screens count alike");
_Static_assert(sizeof gd_families / sizeof gd_families[0] == GM_FAMILY_COUNT, "every family the maths can name has its name in dt_guide.c");
static const uint8_t gp_screen[GM_ID_OUTCOMES] GD_RO = {
  [GM_ID_CAL_AGAIN] = GD_I8H, [GM_ID_CHECK_PARTS] = GD_I8I, [GM_ID_BELOW_100] = GD_I8J, [GM_ID_SHORT] = GD_I8D, [GM_ID_OPEN_ASK] = GD_I8A,
  [GM_ID_NO_CONTACT] = GD_I8B, [GM_ID_NO_DIP] = GD_I8C, [GM_ID_ABSORBS] = GD_I8F, [GM_ID_CABLE] = GD_I8G, [GM_ID_VERDICT] = GD_I7,
  [GM_ID_WEAK] = GD_I7W, [GM_ID_NO_CLEAR_DIP] = GD_I8E, [GM_ID_DEEP_NO_DIP] = GD_I8K,
};
static GD_FN int gp_identify(gm_answers_t *a, gm_id_t *id) {
  memset(a, 0, sizeof *a);
  a->whole = 1;
  a->adapter = G.adapter; a->connector = G.conn; a->shape = G.shape; a->length = G.length;
  a->region = dt_itu == DT_ITU_R1 ? 1 : dt_itu == DT_ITU_R3 ? 3 : 2;
  a->recal = G.cal_new;
  a->short_like = gp_is.is_short; a->cmp_off = gp_is.cmp_off; a->cmp_empty = gp_is.cmp_empty;
  return gm_identify(&gp_is.fit, &gp_is.dips, &gp_is.lv, a, id) == GM_OK;
}
// The outcome, for the dip that is highlighted. (An echo is asked about as what it is an echo of.)
static GD_FN void gp_judge(void) {
  gd_data_t *d = &G.d;
  gm_answers_t a;
  gm_id_t id;
  gm_verdict_t v;
  d->conf = GD_CONF_NONE; d->family = d->also = GM_FAMILY_NONE; d->notes = 0; d->dip_khz = 0; d->swr100 = 0;
  if (!gp_identify(&a, &id)) { gp_end(GD_STOP_SELF_CHECK); return; }
  d->result = d->result2 = gp_screen[id.outcome];
  if (id.outcome != GM_ID_VERDICT && id.outcome != GM_ID_WEAK) {
    d->dip_khz = id.khz;
    if (id.down > 0) gm_swr100_of_down(id.down, &d->swr100);
    return;
  }
  int k = d->dip_sel < d->n_dips ? gp_is.pick[d->dip_sel] : id.best;
  if (gp_is.dips.dip[k].echo_of) {
    k = id.best;
    for (int i = 0; i < d->n_dips; i++) if (gp_is.pick[i] == k) d->dip_sel = (uint8_t)i;
  }
  const gm_dip_t *dip = &gp_is.dips.dip[k];
  d->result = d->result2 = dip->cls >= GM_DIP_MODERATE ? GD_I7 : GD_I7W;
  d->head_fmt = GD_HEAD_ONE; d->head_khz[0] = dip->khz; d->head_khz[1] = 0;
  if (gm_classify(&gp_is.dips, k, &a, GP_F_HI, &v) != GM_OK) return;   // (the frequency alone, then)
  d->conf = v.conf; d->also = v.also;
  if (v.n) d->family = v.family[0];
  d->head_fmt = v.head; d->head_khz[0] = v.head_khz[0]; d->head_khz[1] = v.head_khz[1];
  d->notes = (uint8_t)((v.len_matters ? GD_N_LENGTH : 0) | (v.no_dip_5g ? GD_N_NO_5G : 0));
}
// The survey is whole: what it shows, and the dips the graph numbers. Four at most: the one a
// verdict would be about, the lowest strong one (an echo is called by it), the lowest of all, and
// the deepest of the others; none whose bottom is out of sight, or that is as wide as an octave. 0: the maths refused.
static GD_FN int gp_facts(void) {
  gd_data_t *d = &G.d;
  gm_dips_t *all = &gp_is.dips;
  gm_answers_t a;
  gm_id_t id;
  uint8_t same = 0;
  uint32_t chosen = 0;
  gp_is.cmp_off = GM_CMP_NONE;
  if (gm_cal_fits(gp_trace, gp_khz, GP_GRID_POINTS, 1, &gp_is.fit) != GM_OK || gm_find_dips(gp_trace, gp_khz, GP_GRID_POINTS, all) != GM_OK ||
      gm_levels(gp_trace, gp_khz, GP_GRID_POINTS, &gp_is.lv) != GM_OK || gm_short_like(gp_dec[0], GP_DEC, gp_khz, GP_STRIDE, &gp_is.is_short) != GM_OK ||
      gm_same_reading(gp_dec[0], gp_empty(gp_cal.bank), GP_DEC, gp_khz, GP_STRIDE, &same) != GM_OK) return 0;
  gp_is.cmp_empty = same ? GM_CMP_SAME : GM_CMP_DIFFERENT;
  if (!gp_is.fit.bad) G.cal_new = 0;                      // it fits: should it stop fitting later, that is not a wrong part
  if (!gp_identify(&a, &id)) return 0;
  for (int n = 0; n < GD_DIPS_MAX && !gp_is.fit.bad; n++) {
    int best = -1;
    for (int i = 0; i < all->n; i++) {
      const gm_dip_t *p = &all->dip[i];
      if (n == 2 && best >= 0) break;                     // (the third to be chosen is the lowest left)
      if ((chosen >> i & 1) || (p->flags & GM_DF_EDGE) || (p->hi_khz && (float)p->hi_khz >= GM.dip_wide_ratio * (float)p->lo_khz)) continue;
      if (i == id.best || i + 1 == all->base) { best = i; break; }
      if (best < 0 || p->depth > all->dip[best].depth) best = i;
    }
    if (best >= 0) chosen |= 1u << best;
  }
  d->n_dips = d->dip_sel = 0;
  for (int i = 0; i < all->n && d->n_dips < GD_DIPS_MAX; i++) {
    const gm_dip_t *p = &all->dip[i];
    if (!(chosen >> i & 1)) continue;
    gd_dip_t *q = &d->dip[d->n_dips];
    q->khz = p->khz; q->lo_khz = p->lo_khz; q->hi_khz = p->hi_khz; q->echo_of = 0;
    gm_swr100_of_down(p->depth, &q->swr100);
    for (int j = 0; p->echo_of && j < d->n_dips; j++) if (gp_is.pick[j] + 1 == p->echo_of) q->echo_of = (uint8_t)(j + 1);
    gp_is.pick[d->n_dips] = (uint8_t)i;
    if (i == id.best || (id.best >= all->n && p->depth > all->dip[gp_is.pick[d->dip_sel]].depth)) d->dip_sel = d->n_dips;
    d->n_dips++;
  }
  return 1;
}

// The measurement is complete: the signal is off (gp_phase). Close it: judge it, and write what is
// to be kept.
static GD_FN void gp_over(void) {
  gp.phase = GP_IDLE;
  gp.shown = 1;
  gp.touch_stuck = 0;
  G.d.phase = GD_PH_READY;
  U.dirty = true;
}
static GD_FN void gp_done(void) {
  if (!key_is_up()) return;                               // nothing is worked out and nothing saved with the jog held (rule 1)
  uint8_t v = 0;
  int r;
  switch (gp.kind) {
    case GD_JOB_SURVEY:
      if (!lv_saves_off) {
        gp_mark_t m = {gp_mark.have ? gp_mark.m.surveys + 1 : 1, G.d.trace_n, 0, 0, gp.ref_min, gp.clipped, gp.low_ref, gp.lost, gp.retried};
        int mv = adc_vbat_read(), t = lv_temp_mv();
        m.batt_mv = (uint16_t)(mv < 0 ? 0 : mv > 6000 ? 6000 : mv);
        m.temp_mv = (int16_t)(t < 0 ? 0 : t > 3300 ? 3300 : t);
        if (gp_late()) { gp_end(GD_STOP_DEADLINE); return; }
        r = gp_rec_save(GP_MARK_ADDR, GP_MARK_MAGIC, GP_MARK_VERSION, &m, sizeof m);
        if (r == GP_FLASH_HELD) return;                   // the jog was pushed just now: the next pass tries again
        gp_mark_load();                                   // what flash holds now: the new one, or after a failure the one before, or none
        if (r != 1) { gp_end(GD_STOP_FLASH); return; }
      }
      if (!gp_facts()) { gp_end(GD_STOP_SELF_CHECK); return; }
      gp_over();
      gd_survey_done();
      return;
    case GD_JOB_CAL:
      // Is it the part that was asked for? OPEN by itself says nothing; SHORT and LOAD are held against what is there
      if (gp.part && gm_cal_wrong_part(gp.part, gp_std(gp_cal.build, 0), gp_std(gp_cal.build, 1), gp.part == 2 ? gp_std(gp_cal.build, 2) : NULL,
                                       gp_khz, GP_GRID_POINTS, &v) != GM_OK) v = GM_PART_UNCLEAR;
      gp_over();
      gd_part_done(v == GM_PART_OPEN_AGAIN ? 1 : v == GM_PART_SHORT_AGAIN ? 2 : v == GM_PART_LOAD_HERE ? 3 : v == GM_PART_UNCLEAR ? 4 : 0);
      return;
    case GD_JOB_EMPTY:
      if (gm_cal_empty(gp_dec[1], GP_DEC, gp_khz, GP_STRIDE, &v) != GM_OK) v = GM_EMPTY_ODD;
      if (gp_cal_unsolved(gp_cal.build) * 20 > GP_GRID_POINTS) v = GM_EMPTY_ODD;
      r = gp_flash_erase((uint32_t)(uintptr_t)gp_empty(gp_cal.build), LV_FLASH_SECTOR);
      if (r == 1) r = gp_flash_write((uint32_t)(uintptr_t)gp_empty(gp_cal.build), gp_dec[1], sizeof gp_dec[1]);
      if (r == 1 && v == GM_EMPTY_OK) r = gp_cal_save();
      if (r == GP_FLASH_HELD) return;
      if (r != 1) { gp_end(GD_STOP_FLASH); return; }
      gp_over();
      gd_empty_done(v == GM_EMPTY_OK);
      return;
    case GD_JOB_PIN:
      if (gm_same_reading(gp_dec[0], gp_dec[1], GP_DEC, gp_khz, GP_STRIDE, &v) != GM_OK) { gp_end(GD_STOP_SELF_CHECK); return; }
      gp_is.cmp_off = v ? GM_CMP_SAME : GM_CMP_DIFFERENT;
      gp_over();
      gd_goto(GD_TO_RESULT, GD_FWD);
      return;
  }
  gp_end(GD_STOP_NOT_BUILT);
}

// One pass, called by dipstick_poll() on every turn of the main loop while the guide owns the radio
static GD_FN void gd_poll_pass(void) {
  if (gp.phase == GP_IDLE || (gp.phase == GP_STOPPED && gp.shown)) return;
  // The jog itself, not what input_poll() makes of it. While it is down nothing is measured,
  // erased, written or worked out. A phase that has run out of time still ends, so that a jog
  // that is never let go leaves the signal off; the screen follows when the jog is let go.
  if (lv_keys()) {
    if (gp.phase != GP_STOPPED && gp_late()) gp_end(GD_STOP_DEADLINE);
    lv_sleep_ms(GP_IDLE_MS);
    return;
  }
  if (gp.phase == GP_STOPPED) { if (key_is_up()) gp_show(); return; }
  if (gp_late()) { gp_end(GD_STOP_DEADLINE); return; }
  if (!gp_usb_clear()) return;
  switch (gp.phase) {
    // In both, the 20 ms in which the jog reads let go may run past the phase's limit: the clock is
    // read once more after them, and the next phase begins only if that reading is inside the
    // limit (rule 2: a WAIT_RELEASE that reaches its deadline never ends in COUNTDOWN)
    case GP_WAIT_RELEASE: {
      int a, b;
      if (!key_is_up()) return;
      if (lv_touch_raw(&a, &b)) {
        if (lv_ms() - gp.t0 < GP_TOUCH_LIFT_MS) return;
        gp.touch_stuck = 1;                               // it reads pressed still: not a way to stop this run
      }
      uint32_t now = lv_ms();
      if ((int32_t)(now - gp.deadline) >= 0) { gp_end(GD_STOP_DEADLINE); return; }
      gp_phase_at(gp_phases[gp_first[gp.kind]].points > GP_COUNT_POINTS ? GP_COUNTDOWN : gp_first[gp.kind], now);
      return;
    }
    case GP_COUNTDOWN: {
      if (!key_is_up()) return;                           // (20 ms: a pass of the countdown takes that long)
      uint32_t now = lv_ms(), gone = now - gp.t0;
      if ((int32_t)(now - gp.deadline) >= 0) { gp_end(GD_STOP_DEADLINE); return; }
      uint8_t left = gone >= GP_COUNT_FROM * 1000u ? 0 : (uint8_t)(GP_COUNT_FROM - gone / 1000u);
      if (!left) { gp_phase_at(gp_first[gp.kind], now); return; }
      if (left != G.d.count) { G.d.count = left; U.dirty = true; }
      return;
    }
    case GP_SURVEY:    gp_survey(); return;
    case GP_RETAKE:    gp_retake(); return;
    case GP_CAL_CHUNK: gp_cal_chunk(); return;
    case GP_PIN_CHECK: gp_eighths(); return;
    case GP_DONE:      gp_done(); return;
    default:
      if (gp.phase >= GP_PHASES) gp_halt(GD_STOP_ASSERT);
      gp_end(GD_STOP_NOT_BUILT);                          // a phase of a later milestone
      return;
  }
}
// With no sweep in the background nothing draws the guide's screen again by itself: twice a
// second it is asked whether the banner line (USB, battery) would now say something else
static GD_FN void gp_banner_watch(void) {
  static uint32_t asked;
  static uint8_t said;
  uint32_t now = lv_ms();
  if (now - asked < 500) return;
  asked = now;
  uint8_t says = (uint8_t)((gp_usb_refuses() ? 1 : 0) | (gp_batt_low() ? 2 : 0));
  if (says != said) { said = says; U.dirty = true; }
}
static GD_FN void gp_crumb(uint8_t where);
static GD_API void gd_poll(void) {
  if (!gp_owns()) return;
  gp_crumb(GD_IN_POLL);
  // No job: nothing needs the jog and the panel read more often than this, and the main loop,
  // with no sweep in it, would come round thousands of times a second
  if (gp.phase == GP_IDLE || (gp.phase == GP_STOPPED && gp.shown)) { gp_banner_watch(); lv_sleep_ms(GP_IDLE_MS); }
  else gd_poll_pass();
  gp_crumb(0);
}

// The breadcrumb again: set (where: GD_IN_...) and cleared (0)
static GD_FN void gp_crumb(uint8_t where) {
  if (!where) { gp_crumb_rec.magic = 0; return; }
  gp_crumb_rec.step = G.step; gp_crumb_rec.phase = gp.phase; gp_crumb_rec.where = where; gp_crumb_rec.spare = 0;
  gp_crumb_rec.point = gp.point;
  gp_crumb_rec.magic = GP_CRUMB_MAGIC;
  gp_crumb_rec.check = gp_crumb_sum();
  GP_CRUMB_HOOK();
}
static GD_FN uint8_t gp_crumb_found(void) { return gp_crumb_step; }

// As the unit starts (start() in dipstick.c): was the last run stopped inside the guide, and what
// does the guide's part of flash hold
static GD_API void gp_boot(void) {
  gp_crumb_boot();
  if (GUIDE_MEASURES) { gp_mark_load(); gp_cal_load(); }
}
// The console's `erase` is about to clear the guide's part of flash with the rest
// (dipstick_erase_all): a job that is running ends first, and what was read from there is
// forgotten, so that nothing of it is written back or shown.
static GD_API void gp_erasing(void) {
  gp_crumb(GD_IN_ERASE);
  if (gp_running()) {
    if (U.active && U.view == V_GUIDE) gd_cancel();       // back to where it was begun, which says Stopped (gd_set_step ends the job)
    else gp_stop();
  }
  gp_mark.have = 0;
  gp_cal.bank = gp_cal.build = 0;
  G.cal = G.cal_part = G.cal_warn = G.cal_new = 0;
  gp_crumb(0);
}
static GD_FN int gp_measures(void) { return GUIDE_MEASURES; }
#endif // DT_GUIDE
