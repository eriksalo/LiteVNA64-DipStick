/*
 * DipStick for the LiteVNA 64: what DipStick asks of the board.
 *
 * The hardware layer itself (clocks, USB, synthesizers, sampling, screen) is
 * AetherVNA's, kept unchanged in aether/. Its headers define names DipStick
 * also uses (W, H, CAL_OPEN ...), so dipstick.c sees the board only through
 * this file and board.c is the one file that includes both.
 *
 * GPL v3 or later, like DipStick and AetherVNA.
 */
#pragma once
#include <stdint.h>

#define LV_W 320                       /* the panel, upright */
#define LV_H 480

/* Where settings and calibrations live: the area AetherVNA keeps for saved
 * data, above the program and clear of Zeenko's bootloader. 2 KB sectors. */
#define LV_FLASH_BASE   0x08050000u
#define LV_FLASH_END    0x08080000u
#define LV_FLASH_SECTOR 0x800u

/* Set aside in that area for the Antenna Guide (doc/antenna-guide-plan.md, D2
 * and D9): two calibration banks of 20 sectors each, then four state sectors.
 * Nothing writes there yet. The console's `erase` and the eraser file clear it
 * with the rest, so that a unit cleared by either has nothing left in it. */
#define LV_GUIDE_BANK_SIZE  (20u * LV_FLASH_SECTOR)
#define LV_GUIDE_BANK_A     0x08060000u
#define LV_GUIDE_BANK_B     0x0806A000u
#define LV_GUIDE_STATE      0x08074000u
#define LV_GUIDE_STATE_SIZE (4u * LV_FLASH_SECTOR)
#define LV_GUIDE_BASE       LV_GUIDE_BANK_A
#define LV_GUIDE_END        (LV_GUIDE_STATE + LV_GUIDE_STATE_SIZE)     /* 0x08076000 */
_Static_assert(LV_GUIDE_BASE >= LV_FLASH_BASE && LV_GUIDE_END <= LV_FLASH_END, "the guide's area lies inside the saved-data area");
_Static_assert(LV_GUIDE_BANK_A % LV_FLASH_SECTOR == 0 && LV_GUIDE_BANK_B % LV_FLASH_SECTOR == 0 &&
               LV_GUIDE_STATE % LV_FLASH_SECTOR == 0 && LV_GUIDE_END % LV_FLASH_SECTOR == 0, "the guide's banks and state begin and end on a sector");
_Static_assert(LV_GUIDE_BANK_A + LV_GUIDE_BANK_SIZE == LV_GUIDE_BANK_B && LV_GUIDE_BANK_B + LV_GUIDE_BANK_SIZE == LV_GUIDE_STATE,
               "bank A, bank B and the state sectors follow one another with nothing between or shared");
_Static_assert(LV_GUIDE_END - LV_GUIDE_BASE == 90112u, "the guide's area is the plan's 44 sectors");

#define LV_NO_CLOCK 1                  /* lv_init: the 24 MHz reference did not start */
#define LV_NO_SYNTH 2                  /* lv_init: the low-band signal source does not answer */
int  lv_init(void);

uint32_t lv_ms(void);                  /* milliseconds since power-on; also keeps USB and the watchdog served */
void lv_sleep_ms(uint32_t ms);
int  lv_usb_busy(void);                /* a computer is setting up the USB link: nothing may block for now */

/* Raw reflection at hz (test port / reference). 0 = good, > 0 = measured with
 * a warning (clipping, weak reference), < 0 = no reading (re, im are 0). */
int  lv_measure_s11(uint32_t hz, float *re, float *im);
void lv_sweep_begin(void);
void lv_set_averaging(int n);          /* captures per point; 0 = by frequency */

void lv_lcd_rotation(int alt);         /* 0: ports on top, 1: turned half a turn */
void lv_blit_swapped(int x, int y, int w, int h, uint16_t *px);   /* px: bytes swapped, as DipStick draws; changed in place */
void lv_fill(int x, int y, int w, int h, uint16_t c);
void lv_text(int x, int y, const char *s, uint16_t fg, uint16_t bg, int scale);
int  lv_text_width(const char *s, int scale);
void lv_capture(int on);               /* copy everything drawn to the USB console (a screenshot) */
void lv_backlight(int percent);

#define LV_KEY_LEFT  1
#define LV_KEY_RIGHT 2
int  lv_keys(void);                    /* jog directions held now (its push cannot be read on this board) */
int  lv_touch_raw(int *a, int *b);     /* 1 if pressed, with the controller's two 12-bit readings */
int  lv_vbat_mv(void);

#ifdef DT_GUIDE
/* For the Antenna Guide's own measuring (guide_port.c). board.c says of each what AetherVNA's
 * source shows it to do and what only the unit can show.
 * lv_measure_s11_khz: as lv_measure_s11, with the frequency in kHz so that 6 GHz fits 32 bits,
 * and with the size of the reference signal in ADC counts in *ref (0 with no reading). What it
 * returns above 0 is a reading with these warnings (AetherVNA's own bits: board.c holds them to that): */
#define LV_WARN_CLIP   1               /* the receiver clipped in a capture of this reading */
#define LV_WARN_LOWREF 2               /* the reference signal was below 20 ADC counts */
#define LV_WARN_LOST   8               /* ADC conversions were lost, in every try at a capture */
int  lv_measure_s11_khz(uint32_t khz, float *re, float *im, float *ref);
void lv_rf_off(void);                  /* both signal sources off; the next reading switches the one it needs on again */
#define LV_USB_HOST       1            /* a computer has been seen on the socket since switch-on, or since the bus was last reset */
#define LV_USB_CONFIGURED 2            /* it has set the link up */
#define LV_USB_SETTING_UP 4            /* it is doing so now (lv_usb_busy) */
int  lv_usb_state(void);
int  lv_temp_mv(void);                 /* the processor's temperature sensor, slowed as AetherVNA slows it, in mV. Not between lv_sweep_begin() and a reading */
#endif

int  lv_flash_erase(uint32_t addr, uint32_t len);                   /* both: 1 = done and read back right */
int  lv_flash_write(uint32_t addr, const void *data, uint32_t len);
void lv_bootloader(void);              /* restart in Zeenko's bootloader, ready for a firmware file */

/* dipstick.c */
void dipstick_poll(void);              /* one turn of DipStick: draw, sweep, read the inputs */
void dipstick_screenshot(void);
int  dipstick_erase_all(void);         /* 1 = all erased, 0 = an erase failed, -1 = not begun: the jog is held */
