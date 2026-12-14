/*
 * DipStick for the LiteVNA 64: the jog and the touch panel.
 *
 * Part of dipstick.c, which includes this file, as it includes dt_analyzer.c
 * and dt_ui.c: it is not compiled on its own. It is kept apart so that the
 * firmware, the PC simulator (tools/sim/lv_sim.c) and anything added to the
 * port later all read the jog and the panel through the same code.
 *
 * Of the board it uses lv_keys(), lv_touch_raw(), lv_ms() and lv_sleep_ms()
 * (board.h) and nothing else. The file that includes it supplies the event
 * names of NanoVNA-D (EVT_..., OP_...), `operation_requested`, and the touch
 * map in `config`.
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#include <stdint.h>
#include <stdlib.h>
#include "board.h"

//------------------------------------------------------------------------------
// The jog. Its push cannot be read on this board (AetherVNA's NOTES.md), so, as
// in AetherVNA's own menus: a click left or right moves, holding right is the
// push (select), holding left is the long push (back).
//------------------------------------------------------------------------------
#define KEY_DEBOUNCE_MS 20
#define KEY_HOLD_MS     600
static uint8_t key_wait_up;                 // a hold was acted on: nothing more until the jog is let go
static uint8_t key_hold_left;               // that hold was to the left

static uint16_t btn_check(void) {
  int k = lv_keys();
  if (key_wait_up) { if (!k) key_wait_up = 0; return 0; }
  if (!k) return 0;
  lv_sleep_ms(KEY_DEBOUNCE_MS);
  k = lv_keys();
  if (!k) return 0;
  for (uint32_t t0 = lv_ms(); lv_keys();) {
    if (lv_ms() - t0 >= KEY_HOLD_MS) {
      key_hold_left = (k & LV_KEY_LEFT) != 0;
      key_wait_up = 1;
      return EVT_BUTTON_SINGLE_CLICK;
    }
    lv_sleep_ms(5);
  }
  return (k & LV_KEY_RIGHT) ? EVT_UP : EVT_DOWN;
}
// After btn_check reported the push: was it the long one?
static uint16_t btn_wait_release(void) { return key_hold_left ? EVT_BUTTON_DOWN_LONG : EVT_BUTTON_SINGLE_CLICK; }

//------------------------------------------------------------------------------
// Touch
//------------------------------------------------------------------------------
static int touch_down, touch_lx, touch_ly;  // last position, on the layout grid on its side

static int touch_sample(void) {
  int ra, rb;
  if (!lv_touch_raw(&ra, &rb)) return 0;
  float a = config.touch_swap ? rb : ra, b = config.touch_swap ? ra : rb;
  touch_lx = (int)(config.touch_ax * a + config.touch_bx);
  touch_ly = (int)(config.touch_ay * b + config.touch_by);
  return 1;
}
static int touch_check(void) {
  int now = touch_sample();
  if (now && !touch_down) {                 // two readings that agree, so a glitch is not a tap
    int x = touch_lx, y = touch_ly;
    lv_sleep_ms(3);
    if (!touch_sample() || abs(touch_lx - x) > 16 || abs(touch_ly - y) > 16) return EVT_TOUCH_NONE;
    touch_down = 1;
    return EVT_TOUCH_PRESSED;
  }
  if (!now && touch_down) { touch_down = 0; return EVT_TOUCH_RELEASED; }
  return now ? EVT_TOUCH_DOWN : EVT_TOUCH_NONE;
}

//------------------------------------------------------------------------------
// Is the jog or the panel asking for attention? Asked between two readings of a
// sweep, and once on every turn of the main loop.
//------------------------------------------------------------------------------
static void input_poll(void) {
  int ra, rb;
  int k = lv_keys();
  if (key_wait_up) { if (!k) key_wait_up = 0; }
  else if (k) operation_requested |= OP_LEVER;
  if (lv_touch_raw(&ra, &rb)) operation_requested |= OP_TOUCH;
}
