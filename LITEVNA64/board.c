/*
 * DipStick for the LiteVNA 64: the board, through AetherVNA's hardware layer.
 *
 * aether/ holds AetherVNA's files unchanged (github.com/aethersdr/AetherVNA):
 * start-up, clocks, watchdog and boot guard (main.c), USB console (usb.c),
 * synthesizers and coherent sampling (vna.c), the panel and touch controller
 * (lcd.c). Its main loop calls store_boot() once and ui_background() on every
 * turn: both are supplied here, so DipStick runs in the place of AetherVNA's
 * own screens.
 *
 * The flash routines follow AetherVNA's store.c (written from the AT32F403A
 * reference manual: unlock keys, sector erase, halfword programming); the
 * touch reading and the backlight follow its ui.c.
 *
 * GPL v3 or later, like DipStick and AetherVNA.
 */
#include "aether/hw.h"
#include "aether/vna.h"
#include "aether/lcd.h"
#include "aether/ui.h"
#include "board.h"

/* ---------- AetherVNA's main loop ---------- */
void store_boot(void) {}
void ui_background(void) { dipstick_poll(); }

/* ---------- time ---------- */
uint32_t lv_ms(void) { service(); return ms_ticks; }
void lv_sleep_ms(uint32_t ms)
{
    uint32_t t0 = lv_ms();
    while (lv_ms() - t0 < ms) ;
}
int lv_usb_busy(void) { return usb_enumerating(); }

/* ---------- start ---------- */
#define MADCTL_UPRIGHT 0x48            /* MX + BGR: AetherVNA's landscape (0x28) turned a quarter turn */
#define MADCTL_TURNED  0x88            /* MY + BGR: the same, half a turn round */

int lv_init(void)
{
    int r = 0;
    if (!clock_on_tcxo() && !clock_use_tcxo()) r |= LV_NO_CLOCK;
    madctl = MADCTL_UPRIGHT;
    lcd_init();
    lcd_fill(0, 0, LV_W, LV_H, 0x0000);
    lv_backlight(100);
    vna_adc_init();
    uint8_t v;
    if (!ms_read(0, &v, 1)) r |= LV_NO_SYNTH;
    return r;
}

/* ---------- measuring ---------- */
void lv_sweep_begin(void) { vna_adc_init(); }
void lv_set_averaging(int n) { sweep_cfg.avg = (uint8_t)n; }

/* The sign of the imaginary part. AetherVNA tunes its local oscillator one IF above the stimulus,
 * for both signal sources (aether/vna.c: "exactly IF_HZ above"), so the phase of what it samples
 * is the negative of the signal's, and measure_point() hands back the complex conjugate of the
 * reflection. Magnitude and SWR do not show it; reactance does: a capacitor read as an inductor
 * and Cable Check found no length (found and measured by zentrog on a 64-0.3.1, pull request 150
 * of HamRadioDude/NanoVNA-DipStick). OPEN, SHORT and LOAD are all real, so calibrating cannot
 * correct it. It is put right here, where the port takes each reading, and aether/ stays as
 * AetherVNA wrote it. A calibration saved before this change no longer fits: dipstick.c
 * (LV_CAL_MAGIC) does not load one. */
int lv_measure_s11(uint32_t hz, float *re, float *im)
{
    *re = *im = 0;
    if (!clock_on_tcxo()) return -1;
    if (measure_point(0, hz) < 0) return -1;
    float a = pts[0].s11.re, b = -pts[0].s11.im;
    /* Not a number, or absurd: the reference read exactly zero. A reference that is only weak or
     * missing gives an ordinary-looking number with the PF_LOWREF flag (aether/vna.h), and that is
     * returned as a reading with a warning: DipStick shows it as it shows any other (dipstick.c). */
    if (a != a || b != b || a > 1e6f || a < -1e6f || b > 1e6f || b < -1e6f) return -1;
    *re = a; *im = b;
    return pts[0].flags;
}

#ifdef DT_GUIDE
/* ---------- the Antenna Guide's own measuring ----------
 * What follows was read from AetherVNA's source (aether/vna.c, usb.c). None of it has run on a
 * unit from this code: each function says what the source shows and what only the unit can.
 *
 * lv_measure_s11_khz. measure_point(0, f) takes f in Hz as 64 bits, so 6 GHz needs nothing new
 * below this line. From the source:
 * - Range: tune() refuses below 50 kHz and above 6.3 GHz; measure_point then returns -1 with the
 *   point set to zero. Nothing else makes it return -1.
 * - Above 100 MHz the signal comes from a pair of MAX2871 (stimulus and local oscillator, 12 kHz
 *   apart at the output), whose oscillator runs from 3 to 6 GHz and is divided down by 2, 4, 8, 16
 *   or 32 for lower frequencies. So 3 to 6.3 GHz is the oscillator itself, undivided: the same
 *   parts and the same path as below 3 GHz, with one stage less. The divider changes at 187.5,
 *   375, 750 and 1500 MHz and at 3 GHz, and only then is the register that holds it written
 *   again. The receiver's gain is x1.9 below 2.8 GHz, x3 from there and x8 from 5.3 GHz (two
 *   pins); those two frequencies and the five divider edges are where a raw reading may step.
 * - Time, with averaging automatic: 1 capture below 187.5 MHz, 2 to 3 GHz, 4 above; the guide
 *   sets 1 (lv_set_averaging). A capture is about 12.3 ms by the source's constants, after 1 ms
 *   of settling (6 ms below 100 MHz); a change between the two signal sources adds 20 ms.
 * - It leaves the source it used running at the frequency asked for, and the ADC stopped, in
 *   single-conversion mode on channel 0 (capture3 sets it to convert on end as it begins, and
 *   back as it ends). It calls service() after every capture, so USB and the watchdog are
 *   served. It restarts nothing.
 * - A capture waits for each ADC conversion, and for the ADC to stop, in loops with no time
 *   limit of their own (capture3). Nothing outside aether/ can give them one: a dead ADC would
 *   hang here, and the watchdog, fed only by service(), would restart the chip. The guide
 *   therefore never calls this with the jog down. (adc_single, which reads the jog, the battery
 *   and the temperature sensor, does have a limit: 100,000 turns of its loop.)
 * - The reference: |reference| in ADC counts, the mean over the captures.
 * - Warnings come back with a reading, as in lv_measure_s11: the receiver clipped (a sample at
 *   either end of the ADC's range), the reference below 20 counts, conversions lost in all four
 *   tries at a capture. The guide counts the points that had each (LV_WARN_... in board.h).
 * Only the unit can show: what level and noise it has above 3 GHz and whether the receiver clips
 * there (AetherVNA's notes are from its own bench unit), the real time per point, and whether
 * returning to the main loop between points disturbs a reading.
 */
_Static_assert(LV_WARN_CLIP == PF_CLIP && LV_WARN_LOWREF == PF_LOWREF && LV_WARN_LOST == PF_MISSED, "board.h names AetherVNA's own warning bits");
int lv_measure_s11_khz(uint32_t khz, float *re, float *im, float *ref)
{
    *re = *im = *ref = 0;
    if (!clock_on_tcxo()) return -1;
    if (measure_point(0, (uint64_t)khz * 1000u) < 0) return -1;
    float a = pts[0].s11.re, b = -pts[0].s11.im;   /* the sign: as lv_measure_s11 */
    if (a != a || b != b || a > 1e6f || a < -1e6f || b > 1e6f || b < -1e6f) return -1;   /* as lv_measure_s11 */
    *re = a; *im = b; *ref = pts[0].ref;
    return pts[0].flags;
}

/* lv_rf_off: synth_all_off(), which AetherVNA itself calls when it idles. From the source: the
 * MS5351M's three outputs are disabled over I2C (two short writes, bit-banged at about 400 kHz)
 * and both MAX2871 get their output stage off and their shutdown bit (four 32-bit words,
 * bit-banged, with no waiting on the parts). By the source's delays that is about half a
 * millisecond; with the I2C clock line stuck low each of its seventy-odd clock pulses waits 1000
 * short turns and goes on, some tens of milliseconds in all, so it has an end either way. It does not call
 * service(). `band` is set to "none" and the divider it remembers to "none", so the next reading
 * sets its source up from nothing and waits the 20 ms of a change of source: the sweep of the
 * other screens finds the synthesizers as it expects them after the guide. The ADC is not
 * touched. It cannot fail and returns nothing.
 * Only the unit can show: how much signal is left on PORT 1 with both sources off, how long it
 * takes, and whether the first reading after it differs from the second (the guide throws the
 * first away). */
void lv_rf_off(void) { synth_all_off(); }

/* lv_usb_state: three of usb.c's own variables, read and not changed. `usb_host_seen` is set by
 * the first SETUP packet or three start-of-frame marks and cleared only by a bus reset;
 * usb_configured() is true from SET_CONFIGURATION until the next bus reset; usb_enumerating()
 * is the 1.5 s in which usb.c waits for that. Only the unit can show: which of them a charger,
 * a power bank and this PC's port set. */
int lv_usb_state(void)
{
    return (usb_host_seen ? LV_USB_HOST : 0) | (usb_configured() ? LV_USB_CONFIGURED : 0) | (usb_enumerating() ? LV_USB_SETTING_UP : 0);
}

/* lv_temp_mv: temp_lagged_mv(), the processor's own sensor behind AetherVNA's 240 s lag. The
 * main loop takes a new reading every 2 s; this takes one too if 2 s have passed. Such a
 * reading sets a longer ADC sample time and switches the sensor on, converts channel 16
 * sixty-four times, and puts the sample time back and the sensor off: what it leaves is the ADC
 * in single-conversion mode on channel 0, as every reading of the jog leaves it. AetherVNA's
 * own sweep has such readings between its points and sets the ADC up once, at its first point.
 * The guide still does not call this between lv_sweep_begin() and a reading: a precaution, not
 * something the source shows to be needed. Only the unit can show: what the figure is in
 * degrees, and how far it moves. */
int lv_temp_mv(void) { return (int)temp_lagged_mv(); }
#endif

/* ---------- screen ---------- */
void lv_lcd_rotation(int alt)
{
    uint8_t m = alt ? MADCTL_TURNED : MADCTL_UPRIGHT;
    if (m == madctl) return;
    madctl = m;
    if (lcd_ready) lcd_cmd(0x36, &madctl, 1);
}
void lv_blit_swapped(int x, int y, int w, int h, uint16_t *px)
{
    for (int i = 0; i < w * h; i++) px[i] = (uint16_t)((px[i] >> 8) | (px[i] << 8));
    lcd_blit(x, y, w, h, px);
    service();
}
void lv_fill(int x, int y, int w, int h, uint16_t c) { lcd_fill(x, y, w, h, c); }
void lv_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale) { text(x, y, s, fg, bg, scale); }
int  lv_text_width(const char *s, int scale) { return text_w(s, scale); }
void lv_capture(int on) { lcd_capture(on); }

/* PA5 is also DAC channel 2: full on as a plain output, below that an analog level. */
void lv_backlight(int percent)
{
    if (percent >= 100) { REG(0x40007400u) &= ~(1u << 16); pin_out(P_BACKLIGHT, 1); return; }
    if (percent < 10) percent = 10;
    REG(0x4002101Cu) |= 1u << 29;                    /* DAC clock */
    pin_cfg(P_BACKLIGHT, 0x0);                       /* analog */
    REG(0x40007400u) |= 1u << 16;                    /* channel 2 on */
    uint32_t mv = 600 + (2000 - 600) * (uint32_t)percent / 100;
    REG(0x40007414u) = mv * 4095 / 3300;
}

/* ---------- jog, touch, battery ---------- */
int lv_keys(void)
{
    return (jog_left() ? LV_KEY_LEFT : 0) | (!pin_read(P_JOG_RIGHT) ? LV_KEY_RIGHT : 0);
}
int lv_touch_raw(int *a, int *b)
{
    uint32_t sx = 0, sy = 0; uint16_t lo = 4095, hi = 0;
    if (pin_read(P_TOUCH_IRQ)) return 0;             /* pen up */
    if (tsc_read(0xB0) < 40) return 0;               /* Z1: not pressed firmly */
    for (int k = 0; k < 4; k++) {
        uint16_t p = tsc_read(0xD0), q = tsc_read(0x90);
        sx += p; sy += q; if (p < lo) lo = p; if (p > hi) hi = p;
    }
    if (hi - lo > 80) return 0;                      /* still settling */
    *a = (int)(sx / 4); *b = (int)(sy / 4);
    return 1;
}
int lv_vbat_mv(void) { return (int)(vbat_volts() * 1000.0f); }

/* ---------- flash ---------- */
#define FL_UNLOCK REG(0x40022004)
#define FL_STS    REG(0x4002200C)
#define FL_CTRL   REG(0x40022010)
#define FL_ADDR   REG(0x40022014)

static int fl_wait(void)
{
    for (uint32_t t = 0; FL_STS & 1; t++) if (t > 50000000u) return -1;     /* OBF */
    uint32_t s = FL_STS;
    FL_STS = 0x34;                                   /* clear PRGMERR, EPPERR, ODF */
    return (s & 0x14) ? -1 : 0;
}
static void fl_unlock(void) { if (FL_CTRL & 0x80) { FL_UNLOCK = 0x45670123u; FL_UNLOCK = 0xCDEF89ABu; } }
static void fl_lock(void) { FL_CTRL |= 0x80; }
static int fl_inside(uint32_t addr, uint32_t len)
{
    return addr >= LV_FLASH_BASE && addr <= LV_FLASH_END && len <= LV_FLASH_END - addr;   /* nothing else, ever */
}

int lv_flash_erase(uint32_t addr, uint32_t len)
{
    if (!fl_inside(addr, len) || (addr & (LV_FLASH_SECTOR - 1))) return 0;
    fl_unlock();
    int e = 0;
    for (uint32_t a = addr; a < addr + len && !e; a += LV_FLASH_SECTOR) {
        if (fl_wait()) { e = -1; break; }
        FL_CTRL |= 2; FL_ADDR = a; FL_CTRL |= 0x40;  /* SECERS, ERSTR */
        e = fl_wait();
        FL_CTRL &= ~2u;
        for (uint32_t k = 0; k < LV_FLASH_SECTOR && !e; k += 4) if (*(volatile uint32_t *)(a + k) != 0xFFFFFFFFu) e = -2;
        service();
    }
    fl_lock();
    return e == 0;
}
int lv_flash_write(uint32_t addr, const void *data, uint32_t len)
{
    const uint8_t *b = data;
    if (!fl_inside(addr, len + (len & 1)) || (addr & 1)) return 0;
    fl_unlock();
    int e = 0;
    for (uint32_t i = 0; i < len && !e; i += 2) {
        uint16_t v = (uint16_t)(b[i] | (i + 1 < len ? b[i + 1] : 0xFF) << 8);
        if (fl_wait()) { e = -1; break; }
        FL_CTRL |= 1;
        *(volatile uint16_t *)(addr + i) = v;
        if (fl_wait()) e = -1;
        FL_CTRL &= ~1u;
        if (*(volatile uint16_t *)(addr + i) != v) e = -2;
        if (!(i & 1023)) service();
    }
    fl_lock();
    return e == 0;
}

void lv_bootloader(void) { enter_bootloader(); }
