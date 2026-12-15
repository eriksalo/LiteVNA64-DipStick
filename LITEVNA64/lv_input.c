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
 * names of NanoVNA-D (EVT_..., OP_...), `operation_requested`, the touch map
 * in `config`, `rot_alt` (the picture is turned half a turn), and key_cue(),
 * which draws the LET GO cue on the screen in use and sees to it that the next
 * redraw takes it away.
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
//
// A hold is acted on only once the jog has been let go. A fault while an action
// runs restarts the chip, and a restart with the jog held to one side starts the
// processor's ROM loader in place of this firmware. So when a hold has lasted
// 0.6 s the LET GO cue is drawn, and the jog then has 2 s to read released for
// 20 ms on end: only then is the hold reported. If it is not let go in that
// time, or the other direction read at any time in the press, nothing is
// reported, and nothing more is taken from the jog until it has been let go.
// 2 s is what dt_ui.c gives a finger to lift: time to read the cue, and no wait
// without an end.
//
// "Let go" is the same everywhere: released for 20 ms on end (key_is_up). A
// held jog that loses contact for a few milliseconds has not been let go. It is
// asked before a click or a hold is reported, before a jog that was given up on
// is listened to again, and before a tap is taken (touch_check): a tap starts
// things as a hold does, and must not do so with the jog held either. Nor is a
// save to flash begun with the jog held (dipstick.c asks key_is_up, and
// key_await_up after a measurement in which the jog was not read).
//
// With the picture turned half a turn (Settings > Screen) the two holds change
// places, as the two clicks do in dt_ui.c: the hold that selects is always the
// one towards the right of the picture.
//------------------------------------------------------------------------------
#define KEY_DEBOUNCE_MS 20
#define KEY_HOLD_MS     600
#define KEY_LETGO_MS    2000
static uint8_t key_wait_up;                 // nothing more from the jog until it has been let go
static uint8_t key_hold_left;               // the hold last reported was the one that goes back

static void key_cue(void);

// Has the jog been let go? Takes KEY_DEBOUNCE_MS to say yes, less to say no.
// (The time runs from after the first reading, so that reading too is the full time back.)
static int key_is_up(void) {
  if (lv_keys()) return 0;
  for (uint32_t t0 = lv_ms(); lv_ms() - t0 < KEY_DEBOUNCE_MS;) {
    lv_sleep_ms(5);
    if (lv_keys()) return 0;
  }
  return 1;
}

// A hold has lasted KEY_HOLD_MS. k: every direction the jog read in that time
static uint16_t key_let_go(int k) {
  key_wait_up = 1;                          // however this ends, short of the jog being let go in time
  if (k != LV_KEY_LEFT && k != LV_KEY_RIGHT) return 0;   // both ways, at once or one after the other: no telling which was meant
  key_cue();
  uint32_t t0 = lv_ms(), up0 = 0;
  int up = 0;
  while (lv_ms() - t0 < KEY_LETGO_MS) {
    int now = lv_keys();
    if (now & ~k) return 0;                 // the other way as well
    if (now) up = 0;
    else if (!up) { up = 1; up0 = lv_ms(); }
    else if (lv_ms() - up0 >= KEY_DEBOUNCE_MS) {
      key_wait_up = 0;
      key_hold_left = (k == LV_KEY_LEFT) != (rot_alt != 0);   // "left" as the picture shows it: dt_ui.c turns the clicks the same way
      return EVT_BUTTON_SINGLE_CLICK;
    }
    lv_sleep_ms(5);
  }
  return 0;
}

static uint16_t btn_check(void) {
  int k = lv_keys();
  if (key_wait_up || !k) return 0;          // (input_poll() is where a jog given up on is listened to again)
  lv_sleep_ms(KEY_DEBOUNCE_MS);
  k = lv_keys();
  if (!k) return 0;
  int seen = k;
  for (uint32_t t0 = lv_ms(); lv_ms() - t0 < KEY_HOLD_MS;) {
    int now = lv_keys();
    seen |= now;
    if (now) lv_sleep_ms(5);
    // Let go: a click. Contact lost for a moment is the same press still, and its time runs on:
    // taken for a click, it would move the highlight under a hold, or save a setting with the jog held.
    else if (key_is_up()) return (k & LV_KEY_RIGHT) ? EVT_UP : EVT_DOWN;
  }
  return key_let_go(seen);
}
// Before something that must not begin with the jog held and that no press of the jog started: a
// save after a measurement of some seconds, in which the jog is not read. If the jog is held now,
// the LET GO cue is drawn and the jog gets the same 2 s to be let go. 0: it is still held; nothing
// was begun, and nothing more is taken from the jog until it has been let go.
static int key_await_up(void) {
  if (key_is_up()) return 1;
  key_cue();
  for (uint32_t t0 = lv_ms(); lv_ms() - t0 < KEY_LETGO_MS; lv_sleep_ms(5))
    if (key_is_up()) return 1;
  key_wait_up = 1;
  return 0;
}
// Take the jog as it reads now. One that is held as the unit starts is not a press: it starts
// nothing, and nothing is taken from the jog until it has been let go.
static void key_settle(void) { key_wait_up = lv_keys() != 0; }
// After btn_check reported the push: was it the long one?
static uint16_t btn_wait_release(void) { return key_hold_left ? EVT_BUTTON_DOWN_LONG : EVT_BUTTON_SINGLE_CLICK; }

//------------------------------------------------------------------------------
// Touch
//------------------------------------------------------------------------------
#define TOUCH_LIFT_READS 10                 // readings 3 ms apart that must all say "untouched" for a lift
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
    // Not with the jog held: a tap starts nothing then, as a hold does not. The finger is not taken
    // as down either, so if it is still there when the jog has been let go, it is a tap then.
    if (!key_is_up()) return EVT_TOUCH_NONE;
    touch_down = 1;
    return EVT_TOUCH_PRESSED;
  }
  if (!now && touch_down) {
    // Lifted only when it reads untouched for 30 ms on end. A finger that rests on the panel, or
    // shifts, can lose contact for a few readings: that is still the same finger, not a new tap.
    for (int i = 0; i < TOUCH_LIFT_READS; i++) {
      lv_sleep_ms(3);
      if (touch_sample()) return EVT_TOUCH_DOWN;
    }
    touch_down = 0;
    return EVT_TOUCH_RELEASED;
  }
  return now ? EVT_TOUCH_DOWN : EVT_TOUCH_NONE;
}
// Take the panel as it reads now. A finger that is already on it (at switch-on, or when touch
// calibration is left with the jog) is then not a tap: only one that comes down later is.
static void touch_settle(void) {
  int ra, rb;
  touch_down = lv_touch_raw(&ra, &rb) != 0;
}

//------------------------------------------------------------------------------
// Is the jog or the panel asking for attention? Asked between two readings of a
// sweep, and once on every turn of the main loop.
//
// The panel asks when what it reads differs from what touch_check() last settled
// on: a finger that has come down, or one that has lifted. dt_ui.c stops waiting
// for a finger after 2 s, and touch_check() must still be called when it lifts,
// or every later tap is taken for the same finger. A finger that stays where it
// is asks for nothing, so a hand resting on the panel does not hold up the sweep.
// Nor does a finger that comes down while the jog is held: touch_check() would
// not take it. It asks when the jog has been let go.
//------------------------------------------------------------------------------
static void input_poll(void) {
  int ra, rb;
  int held = lv_keys() != 0;
  if (key_wait_up) {
    if (!held && !key_is_up()) held = 1;    // lost contact for a moment
    if (!held) key_wait_up = 0;
  } else if (held) operation_requested |= OP_LEVER;
  int finger = lv_touch_raw(&ra, &rb) != 0;
  if (finger != (touch_down != 0) && !(finger && held)) operation_requested |= OP_TOUCH;
}
