/*
 * Antenna Guide: the drawing. Included by dt_screens.c (DT_GUIDE), whose
 * helpers it uses; the flow is dt_guide.c. See dt_guide.h.
 *
 * One function draws each kind of step from the step's row of the table and a
 * gd_view_t. Text goes through gd_put() (figures, bounded), gd_fit() (a font
 * that has the glyphs and the room) and gd_wrap().
 *
 * GPL v3 or later, same as NanoVNA-D.
 */
#ifdef DT_GUIDE
#include "dt_guide.h"

#define GD_CAL_NOTE "Nothing else on PORT 1: no adapter, no cable. Your own calibrations (Calibrate menu) are not touched."
#define GD_LINE     17                 // body text, line to line
#define GD_Y_FULL   3000               // the graph's depth: 30 dB down
#define GD_Y_SWR2   954                // SWR 2 is 9.54 dB down

// Where the last guide screen drew what can be tapped (gd_hit)
static struct { int16_t y, h; } gd_box[GD_ROWS_MAX];
static uint8_t gd_boxes, gd_box_base;
static struct { int16_t x0, x1, y0, y1; } gd_tap[GD_DIPS_MAX + 1];
static uint8_t gd_taps;
// The graph being drawn: its box and its frequency axis
static struct { int16_t x, y, w, h; float l0, k; uint32_t lo, hi; } gd_g;

//------------------------------------------------------------------------------
// Text
//------------------------------------------------------------------------------
#ifdef DT_GUIDE_TEST
int gd_test_cut;                       // the simulator's: texts that were cut because their buffer was full
#define GD_CUT(cut) do { if (cut) gd_test_cut++; } while (0)
#else
#define GD_CUT(cut) do { } while (0)
#endif
// Nothing is written past `end`, which holds the NUL; what does not fit is left off
static GD_FN char *gd_cat(char *p, const char *end, const char *s) { while (*s && p < end) *p++ = *s++; GD_CUT(*s); *p = 0; return p; }
static GD_FN GD_GUARD char *gd_uint(char *p, const char *end, uint32_t v) {
  char t[11];
  int n = 0;
  do t[n++] = (char)('0' + v % 10); while ((v /= 10) && n < 10);
  while (n && p < end) *p++ = t[--n];
  GD_CUT(n);
  *p = 0;
  return p;
}
// v is in tenths: "1.5", and "4" when whole and `trim`
static GD_FN char *gd_tenths(char *p, const char *end, uint32_t v, int trim) {
  p = gd_uint(p, end, v / 10);
  if (trim && !(v % 10)) return p;
  p = gd_cat(p, end, ".");
  return gd_uint(p, end, v % 10);
}
// A frequency. Exact: "915.2 MHz", "2442 MHz". Round, as a headline says it: "915", "1575", "2.4", with or without the unit
static GD_FN char *gd_mhz(char *p, const char *end, uint32_t khz) {
  if (khz < 1000000) p = gd_tenths(p, end, (khz + 50) / 100, 0);
  else p = gd_uint(p, end, (khz + 500) / 1000);
  return gd_cat(p, end, " MHz");
}
static GD_FN int gd_ghz(uint32_t khz) { return khz >= 2000000; }
static GD_FN char *gd_round(char *p, const char *end, uint32_t khz, int unit) {
  if (!gd_ghz(khz)) p = gd_uint(p, end, (khz + 500) / 1000);
  else p = gd_tenths(p, end, (khz + 50000) / 100000, 1);
  return unit ? gd_cat(p, end, gd_ghz(khz) ? " GHz" : " MHz") : p;
}
// A target is round when it was picked from the list
static GD_FN char *gd_target(char *p, const char *end, uint32_t khz) {
  if (khz % 100) return gd_mhz(p, end, khz);
  p = gd_tenths(p, end, khz / 100, 1);
  return gd_cat(p, end, " MHz");
}
// SWR as the screens say it: one decimal, and no finer than the tester is (plan D5)
static GD_FN char *gd_swr(char *p, const char *end, uint32_t swr100) {
  if (swr100 <= 124) return gd_cat(p, end, "1.2 or better");
  if (swr100 >= 1000) return gd_cat(p, end, "over 10");
  return gd_tenths(p, end, (swr100 + 5) / 10, 0);
}
static GD_FN const char *gd_rating(uint32_t swr100) { return swr100 < 155 ? "GOOD" : swr100 < 205 ? "OK" : "HIGH"; }
static GD_FN char *gd_bounce(char *p, const char *end, uint32_t swr100) {
  uint32_t a = swr100 > 100 ? swr100 - 100 : 0, b = swr100 + 100;
  uint32_t pct = (200 * a * a / (b * b) + 1) / 2;
  if (swr100 <= 124 || pct < 1) return gd_cat(p, end, "under 1% bounces back");
  p = gd_uint(p, end, pct);
  return gd_cat(p, end, "% bounces back");
}

// `text` with its figures put in: "$f" and so on. This is the only place guide text is composed.
static GD_FN char *gd_put(char *p, const char *end, const gd_view_t *v, const char *text) {
  const gd_data_t *d = v->d;
  const gd_dip_t *dip = &d->dip[d->dip_sel < GD_DIPS_MAX ? d->dip_sel : 0];
  uint32_t f = d->dip_khz ? d->dip_khz : dip->khz, s = d->dip_khz ? d->swr100 : dip->swr100;
  *p = 0;
  for (; *text; text++) {
    if (p >= end) { GD_CUT(1); break; }
    if (*text != '$' || !text[1]) { *p++ = *text; *p = 0; continue; }
    switch (*++text) {
      case 'H': {                                    // "915 MHz", "868 - 915 MHz", "2.4 AND 5.5 GHz"; one below 2 GHz and one above: "915 AND 2440 MHz"
        int one = d->head_fmt == GD_HEAD_ONE, mixed = !one && gd_ghz(d->head_khz[0]) != gd_ghz(d->head_khz[1]);
        p = mixed ? gd_uint(p, end, (d->head_khz[0] + 500) / 1000) : gd_round(p, end, d->head_khz[0], one);
        if (one) break;
        p = gd_cat(p, end, d->head_fmt == GD_HEAD_RANGE ? " - " : " AND ");
        if (!mixed) { p = gd_round(p, end, d->head_khz[1], 1); break; }
        p = gd_uint(p, end, (d->head_khz[1] + 500) / 1000);
        p = gd_cat(p, end, " MHz");
        break;
      }
      case 'M': p = gd_round(p, end, d->head_khz[0], 1); break;
      case 'f': p = gd_mhz(p, end, f); break;
      case 'w': p = gd_mhz(p, end, d->was_khz); break;
      case '0': p = gd_mhz(p, end, d->start_khz); break;
      case '3': p = gd_round(p, end, d->dip_khz / 3, 1); break;
      case 't': p = gd_target(p, end, v->target_khz); break;
      case 'T': p = gd_target(p, end, v->stored_khz); break;
      case 'Q': p = gd_uint(p, end, v->stored_cuts); break;
      case 's': p = gd_swr(p, end, s); break;
      case 'S': p = gd_swr(p, end, d->swr_t100); break;
      case '1': p = gd_swr(p, end, d->start_swr100); break;
      case 'B': p = gd_swr(p, end, d->best_swr100); break;
      case 'g': p = gd_cat(p, end, gd_rating(s)); break;
      case 'G': p = gd_cat(p, end, gd_rating(d->swr_t100)); break;
      case 'R': p = gd_cat(p, end, "SWR "); p = gd_swr(p, end, s); if (s > 124) { p = gd_cat(p, end, " "); p = gd_cat(p, end, gd_rating(s)); } break;
      case 'b': p = gd_bounce(p, end, s); break;
      case 'l': p = gd_uint(p, end, (dip->lo_khz + 500) / 1000); p = gd_cat(p, end, "-"); p = gd_uint(p, end, (dip->hi_khz + 500) / 1000); p = gd_cat(p, end, " MHz"); break;
      case 'E': if (dip->echo_of && dip->echo_of <= GD_DIPS_MAX) p = gd_round(p, end, d->dip[dip->echo_of - 1].khz, 1); break;
      case 'c': p = gd_tenths(p, end, d->cut_mm10, 0); p = gd_cat(p, end, " mm"); break;
      case 'm': p = gd_tenths(p, end, d->total_mm10, 0); p = gd_cat(p, end, " mm"); break;
      case 'p': p = gd_tenths(p, end, d->pct10, 1); p = gd_cat(p, end, "%"); break;
      case 'n': p = gd_uint(p, end, d->n_cuts); break;
      case 'k': p = gd_cat(p, end, "G-"); if (d->stop_code < 10) p = gd_cat(p, end, "0"); p = gd_uint(p, end, d->stop_code); break;
      case 'C': p = gd_cat(p, end, d->conf == GD_CONF_VERY ? "VERY LIKELY" : "LIKELY"); break;
      case 'F': p = gd_cat(p, end, v->fam_band); p = gd_cat(p, end, " ("); p = gd_cat(p, end, v->fam_use); p = gd_cat(p, end, ")"); break;
      case 'A': p = gd_cat(p, end, v->also_band); p = gd_cat(p, end, " ("); p = gd_cat(p, end, v->also_use); p = gd_cat(p, end, ")"); break;
      case 'U': p = gd_cat(p, end, v->fam_use); break;
      case 'N': p = gd_cat(p, end, v->foreign); break;
      case 'r': p = gd_cat(p, end, v->region); break;
      case 'x': p = gd_uint(p, end, v->crumb); break;
      case 'd': p = gd_uint(p, end, (uint32_t)d->dip_sel + 1); break;
      case 'D': p = gd_uint(p, end, d->n_dips); break;
      case 'j': p = gd_cat(p, end, (v->cond & GD_COND('g')) ? "Grip" : "Touch"); break;
      default:  break;
    }
  }
  return p;
}

static GD_FN int gd_has(const dt_font_t *f, const char *s) {
  for (; *s; s++) {
    uint8_t c = (uint8_t)*s;
    if (c < f->first || c > f->last || !f->g[c - f->first].adv) return 0;
  }
  return 1;
}
// The font for a line composed at run time: `f` if it has every glyph and the line fits `w`, else the smaller `fallback`
static GD_FN const dt_font_t *gd_fit(const char *s, int w, const dt_font_t *f, const dt_font_t *fallback) {
  return gd_has(f, s) && dt_text_width(f, s) <= w ? f : fallback;
}

// One paragraph, wrapped at spaces to `w`. Returns its number of lines; draws them when `draw`.
static GD_FN GD_GUARD int gd_wrap(int x, int y, int w, const dt_font_t *f, dt_color_t c, const char *s, int line_h, int draw) {
  char line[64];
  int lines = 0;
  while (*s) {
    int len = 0, fit = 0;
    while (s[len] && len < (int)sizeof line - 1) {
      if (s[len] == ' ') {
        memcpy(line, s, (size_t)len); line[len] = 0;
        if (dt_text_width(f, line) > w) break;
        fit = len;
      }
      len++;
    }
    if (!s[len]) {
      memcpy(line, s, (size_t)len); line[len] = 0;
      if (dt_text_width(f, line) <= w || !fit) fit = len;
    }
    if (!fit) fit = len;
    if (draw) {
      memcpy(line, s, (size_t)fit); line[fit] = 0;
      dt_text(x, y + lines * line_h, f, c, DT_LEFT, dt_strdup(line));
    }
    lines++;
    s += fit;
    while (*s == ' ') s++;
  }
  return lines;
}

// A step's body: paragraphs divided by '\n'. Before a paragraph: "?a" or "?A" (only with, only
// without, a condition; more than one may stand), then "%" (left off when `lean`: the first to go
// when there is no room), then "^" (close under the one above), then its style: "!" a warning,
// "*" bold, "#" big, "+" big and good news, "~" small print. A tab divides a label from its
// value, and "|" a statement from what it comes to, at the right of the same line. Draws from y
// down and returns where it ends; nothing is drawn when !draw.
static GD_FN GD_GUARD int gd_body(const gd_view_t *v, const char *text, int y, int gap, int lean, int draw) {
  char b[224];
  int first = 1;
  while (text && *text) {
    int n = 0, show = 1, tight = 0;
    while (text[n] && text[n] != '\n') n++;
    const char *s = text, *e = text + n;
    text = *e ? e + 1 : e;
    while (s + 1 < e && *s == '?') { if (!(((v->cond >> ((s[1] | 32) - 'a')) & 1) == ((s[1] & 32) != 0))) show = 0; s += 2; }
    if (!show || s >= e) continue;
    if (*s == '%') { if (lean) continue; s++; }
    if (*s == '^') { tight = 1; s++; }
    const dt_font_t *f = &dt_font_body;
    dt_color_t c = T->para;
    int lh = GD_LINE;
    switch (*s) {
      case '!': c = T->warn; s++; break;
      case '*': f = &dt_font_bodyb; c = T->strong; s++; break;
      case '#': f = &dt_font_big; c = T->strong; lh = 25; s++; break;
      case '+': f = &dt_font_big; c = T->good; lh = 25; s++; break;
      case '~': f = &dt_font_small; c = T->muted; lh = 15; s++; break;
    }
    char raw[200];
    n = (int)(e - s) < (int)sizeof raw - 1 ? (int)(e - s) : (int)sizeof raw - 1;
    GD_CUT(n < (int)(e - s));
    memcpy(raw, s, (size_t)n); raw[n] = 0;
    gd_put(b, b + sizeof b - 1, v, raw);
    if (f == &dt_font_bodyb && !gd_has(f, b)) f = &dt_font_body;   // the bold font has capitals and figures only
    if (!first) y += tight ? 1 : gap;
    first = 0;
    char *tab = strchr(b, '\t');
    if (tab) {                                       // a label and its value
      *tab = 0;
      if (draw) {
        dt_text(GD_X, y + 2, &dt_font_small, T->muted, DT_LEFT, dt_strdup(b));
        dt_text(DT_W - GD_X, y, gd_fit(tab + 1, 170, &dt_font_bodyb, &dt_font_small), T->strong, DT_RIGHT, dt_strdup(tab + 1));
      }
      y += GD_LINE + 1;
      continue;
    }
    char *bar = strchr(b, '|');
    if (bar) {                                       // one line: a statement, and at the right what it comes to
      *bar = 0;
      if (draw) {
        dt_text(GD_X, y, f, c, DT_LEFT, dt_strdup(b));
        dt_text(DT_W - GD_X, y + 1, &dt_font_small, T->para, DT_RIGHT, dt_strdup(bar + 1));
      }
      y += lh;
      continue;
    }
    y += lh * gd_wrap(GD_X, y, GD_TEXT_W, f, c, b, lh, draw);
  }
  return y;
}
// The body between y and y_max, its paragraphs as far apart as there is room for (2 to 8). If
// that is not enough, without the paragraphs marked as the first to go.
static GD_FN int gd_body_fit(const gd_view_t *v, const char *text, int y, int y_max) {
  int gap = 8, lean = 0;
  while (gd_body(v, text, y, gap, lean, 0) > y_max) {
    if (gap > 2) gap--;
    else if (!lean) { lean = 1; gap = 8; }
    else break;
  }
  return gd_body(v, text, y, gap, lean, 1);
}

//------------------------------------------------------------------------------
// Pictures
//------------------------------------------------------------------------------
static GD_FN void gd_chain_box(int x, int y, int w, const char *s, dt_color_t c, int dashed) {
  if (dashed) {
    dt_hdash(x, y, w, 1, 4, 3, c); dt_hdash(x, y + 27, w, 1, 4, 3, c);
    dt_vdash(x, y, 28, 1, 4, 3, c); dt_vdash(x + w - 1, y, 28, 1, 4, 3, c);
  } else dt_frame(x, y, w, 28, 2, c);
  dt_text(x + w / 2, y + 7, &dt_font_smallb, c, DT_CENTER, s);
}
// PORT 1, the adapter if one is fitted, the antenna: joined, or with the antenna taken off
static GD_FN void gd_pic_chain(const gd_view_t *v, int y, int pic) {
  int adapter = v->adapter == GD_ADAPTER_ON, x = GD_X;
  if (pic == GD_PIC_EMPTY) {
    gd_chain_box(x, y, 70, "PORT 1", T->accent_text, 0);
    gd_chain_box(x + 86, y, 90, "nothing", T->muted, 1);
    return;
  }
  gd_chain_box(x, y, 70, "PORT 1", T->accent_text, 0);
  x += 70;
  if (adapter) {
    dt_rect(x, y + 11, 14, 6, T->text); x += 14;
    gd_chain_box(x, y, 84, "ADAPTER", T->text, 0); x += 84;
  }
  if (pic == GD_PIC_CHAIN_OFF) x += 26;              // a gap: unscrewed
  else { dt_rect(x, y + 11, 14, 6, T->text); x += 14; }
  gd_chain_box(x, y, 86, "ANTENNA", pic == GD_PIC_CHAIN_OFF ? T->muted : T->text, pic == GD_PIC_CHAIN_OFF);
}
// The end of a plug, seen from the side: a loose nut or an outside thread, and in its middle a pin or a hole
static GD_FN void gd_pic_plug(int x, int y, int pic) {
  int nut = pic == GD_PIC_PIN_NUT || pic == GD_PIC_HOLE_NUT, pin = pic == GD_PIC_PIN_NUT || pic == GD_PIC_PIN_THREAD;
  dt_rect(x, y + 11, 10, 10, T->muted);                                   // the cable or body behind it
  if (nut) {
    dt_rect(x + 10, y + 2, 20, 28, T->border);
    dt_frame(x + 10, y + 2, 20, 28, 2, T->text);
    dt_hline(x + 12, y + 10, 16, 1, T->text); dt_hline(x + 12, y + 21, 16, 1, T->text);
  } else {
    dt_rect(x + 10, y + 6, 20, 20, T->border);
    dt_frame(x + 10, y + 6, 20, 20, 1, T->text);
    for (int i = 0; i < 4; i++) dt_vline(x + 14 + 4 * i, y + 6, 20, 1, T->text);   // the thread
  }
  if (pin) dt_rect(x + 30, y + 14, 9, 4, T->accent);
  else { dt_rect(x + 22, y + 13, 8, 6, T->bg); dt_frame(x + 22, y + 13, 9, 6, 1, T->accent); }
}
static GD_FN void gd_pic_kind(int x, int y, int pic) {
  if (pic == GD_PIC_CUT) {
    dt_rect(x, y + 15, 26, 3, T->text);
    dt_vdash(x + 28, y + 6, 20, 1, 3, 2, T->warn);
    dt_rect(x + 31, y + 15, 7, 3, T->muted);
  } else if (pic == GD_PIC_SLIDE) {
    dt_rect(x, y + 13, 20, 7, T->text);
    dt_rect(x + 20, y + 15, 18, 3, T->text);
    tri_right(x + 34, y + 7, 4, T->accent_text);
    dt_hline(x + 22, y + 7, 10, 1, T->accent_text);
  } else {
    dt_rect(x + 16, y + 12, 7, 9, T->text);
    dt_rect(x, y + 15, 16, 3, T->text);
    dt_rect(x + 23, y + 15, 16, 3, T->text);
  }
}
static GD_FN void gd_pic(const gd_view_t *v, int x, int y, int pic) {
  if (pic >= GD_PIC_CUT) gd_pic_kind(x, y, pic);
  else if (pic >= GD_PIC_PIN_NUT) gd_pic_plug(x, y, pic);
  else if (pic) gd_pic_chain(v, y, pic);
}

//------------------------------------------------------------------------------
// Rows, and the lines every guide screen has
//------------------------------------------------------------------------------
static GD_FN GD_GUARD const char *gd_label(const gd_view_t *v, const char *s) {
  char b[64];
  if (!strchr(s, '$')) return s;
  gd_put(b, b + sizeof b - 1, v, s);
  return dt_strdup(b);
}
// Row i in [y, y + h): highlighted when chosen, with what a second choice would do when armed
static GD_FN void gd_row(const gd_view_t *v, int i, int y, int h, const dt_font_t *f, int lines) {
  const gd_row_t *r = v->row[i];
  bool sel = i == v->sel, armed = v->armed == i + 1;
  int x = GD_X, lh = f->height;
  if (sel) highlight(y, h, armed ? T->warn : T->accent);
  else dt_hline(0, y + h - 1, DT_W, 1, T->rule);
  if (r->pic) { gd_pic(v, x, y + (h - 32) / 2, r->pic); x += 48; }
  dt_color_t c = sel ? T->accent_text : T->text;
  const char *s = gd_label(v, r->label);
  if (lines > 1) gd_wrap(x, y + (h - lines * lh) / 2, DT_W - x - 30, f, c, s, lh, 1);
  else dt_text(x, y + (h - lh) / 2, f, c, DT_LEFT, s);
  if (armed) dt_text(DT_W - 12, y + (h - dt_font_small.height) / 2, &dt_font_small, T->warn, DT_RIGHT, "again to confirm");
  else if (sel) tri_right(DT_W - 18, y + h / 2, 5, T->accent_text);
  if (i < GD_ROWS_MAX) { gd_box[i].y = (int16_t)y; gd_box[i].h = (int16_t)h; if (gd_boxes <= i) gd_boxes = (uint8_t)(i + 1); }
}
// A card's rows, stacked upwards from `bottom`. Returns their top.
static GD_FN int gd_rows_up(const gd_view_t *v, int bottom) {
  int h[GD_ROWS_MAX], n[GD_ROWS_MAX], top = bottom, one = v->n_rows > 4 ? 20 : 23;
  for (int i = 0; i < v->n_rows; i++) {
    n[i] = gd_wrap(0, 0, DT_W - GD_X - 30, &dt_font_body, 0, gd_label(v, v->row[i]->label), 17, 0);
    h[i] = n[i] > 1 ? 17 * n[i] + 5 : one;
    top -= h[i];
  }
  int y = top;
  if (v->n_rows) dt_hline(0, y - 1, DT_W, 1, T->rule);
  for (int i = 0; i < v->n_rows; i++) { gd_row(v, i, y, h[i], &dt_font_body, n[i]); y += h[i]; }
  return top;
}

// The banner (only while something needs doing) and the legend, above the keys
static GD_FN void gd_chrome(const gd_view_t *v) {
  if (v->banner) dt_text(DT_W / 2, GD_BANNER_Y, &dt_font_smallb, T->warn, DT_CENTER, v->banner);
  if (v->st->back != GD_TO_NOWHERE || v->n_rows || v->st->key)
    dt_text(DT_W / 2, GD_LEGEND_Y, &dt_font_small, T->muted, DT_CENTER,
            v->busy ? GD_LEGEND_BUSY : (v->st->flags & GD_F_LIVE) ? GD_LEGEND_LIVE : GD_LEGEND);
}
// The line a result ends in: the build, the step, and the figures behind what the screen says
static GD_FN GD_GUARD void gd_code(const gd_view_t *v) {
  char b[72], *p;
  const char *e = b + sizeof b - 1;
  const gd_data_t *d = v->d;
  p = gd_cat(b, e, v->build); p = gd_cat(p, e, " ");
  for (const char *s = v->st->name; *s && *s != '_' && p < e; s++) *p++ = *s;     // the plan's screen id, then the step's number
  *p = 0;
  p = gd_cat(p, e, "."); p = gd_uint(p, e, (uint32_t)(v->st - v->steps));
  uint32_t f = d->dip_khz ? d->dip_khz : d->n_dips ? d->dip[d->dip_sel < GD_DIPS_MAX ? d->dip_sel : 0].khz : 0;
  uint32_t s = d->dip_khz ? d->swr100 : d->n_dips ? d->dip[d->dip_sel < GD_DIPS_MAX ? d->dip_sel : 0].swr100 : 0;
  if (f) { p = gd_cat(p, e, " f"); p = gd_uint(p, e, f); p = gd_cat(p, e, " s"); p = gd_uint(p, e, s); }
  if (v->st->flags & GD_F_TARGET) {
    p = gd_cat(p, e, " t"); p = gd_uint(p, e, v->target_khz);
    p = gd_cat(p, e, " c"); p = gd_uint(p, e, d->cut_mm10); p = gd_cat(p, e, " n"); p = gd_uint(p, e, d->n_cuts);
  } else if (d->conf || d->n_dips) {
    p = gd_cat(p, e, " q"); p = gd_uint(p, e, d->conf); p = gd_cat(p, e, " m"); p = gd_uint(p, e, d->family);
  }
  if (d->stop_code) { p = gd_cat(p, e, " k"); p = gd_uint(p, e, d->stop_code); }
  dt_text(GD_X, GD_CODE_Y, &dt_font_small, T->muted, DT_LEFT, dt_strdup(b));
}

// What stands at the top of a step: its small label, its headline, its heading. Returns the y under them.
static GD_FN GD_GUARD int gd_top(const gd_view_t *v, int y) {
  const gd_step_t *st = v->st;
  char b[48];
  dt_color_t c = (st->flags & GD_F_WARN) ? T->warn : (st->flags & GD_F_GOOD) ? T->good : T->strong;
  if (st->label) {
    gd_put(b, b + sizeof b - 1, v, st->label);
    dt_text(GD_X, y, strchr(st->label, '$') ? &dt_font_bodyb : &dt_font_small, T->accent_text, DT_LEFT, dt_strdup(b));
    y += 17;
  }
  if (st->head) {
    gd_put(b, b + sizeof b - 1, v, st->head);
    // A fixed headline is in the title font, which the simulator checks it fits; one with a figure in it may fall back
    const dt_font_t *f = strchr(st->head, '$') ? gd_fit(b, GD_TEXT_W, &dt_font_title, &dt_font_big) : &dt_font_title;
    dt_text(GD_X, y, f, c, DT_LEFT, dt_strdup(b));
    y += f->height + 2;
  }
  if (st->ask) {
    gd_put(b, b + sizeof b - 1, v, st->ask);
    y += 25 * gd_wrap(GD_X, y, GD_TEXT_W, &dt_font_big, (st->flags & GD_F_WARN) ? T->warn : T->accent_text, b, 25, 1) + 5;
  }
  return y;
}

//------------------------------------------------------------------------------
// CHOICE: a question, its rows, and a note that follows the highlight
//------------------------------------------------------------------------------
static GD_FN void gd_choice(const gd_view_t *v) {
  int y = gd_top(v, DT_STATUS_H + 7), pics = 0;
  const dt_font_t *f = &dt_font_big;
  for (int i = 0; i < v->n_rows; i++) {
    if (v->row[i]->pic) pics = 1;
    if (dt_text_width(&dt_font_big, gd_label(v, v->row[i]->label)) > DT_W - GD_X - 30 - (v->row[i]->pic ? 48 : 0)) f = &dt_font_body;
  }
  int h = pics ? 40 : f == &dt_font_big ? 34 : 28;
  if (v->n_rows > 6 && f == &dt_font_big) h = 30;
  if (v->n_rows) dt_hline(0, y - 1, DT_W, 1, T->rule);
  for (int i = 0; i < v->n_rows; i++, y += h) gd_row(v, i, y, h, f, 1);
  y += 8;
  if (v->st->body) {                                 // (only the home screen: the line about a run that stopped)
    int y1 = gd_body(v, v->st->body, y, 4, 0, 1);
    if (y1 > y) y = y1 + 6;
  }
  if (v->n_rows && v->row[v->sel < v->n_rows ? v->sel : 0]->note)
    gd_wrap(GD_X, y, GD_TEXT_W, &dt_font_body, T->para, v->row[v->sel < v->n_rows ? v->sel : 0]->note, GD_LINE + 1, 1);
}

//------------------------------------------------------------------------------
// CARD: something to read, with rows or one key under it. Also the number pad
// and the amount.
//------------------------------------------------------------------------------
static const char gd_pad_keys[12] = {'1', '2', '3', '4', '5', '6', '7', '8', '9', '.', '0', '<'};
#define GD_PAD_Y  146
#define GD_PAD_H  56
#define GD_PAD_OK_Y (GD_PAD_Y + 4 * GD_PAD_H + 2)
static GD_FN GD_GUARD void gd_pad(const gd_view_t *v, int y) {
  char b[16], *p;
  gd_box_base = GD_HIT_PAD;
  highlight(y, 50, T->accent);
  p = gd_cat(b, b + sizeof b - 1, v->pad[0] ? v->pad : "0");
  gd_cat(p, b + sizeof b - 1, " MHz");
  dt_text(DT_W - GD_X, y + 8, &dt_font_title, v->pad[0] ? T->strong : T->muted, DT_RIGHT, dt_strdup(b));
  y += 54;
  if (v->pad_err) gd_wrap(GD_X, y, GD_TEXT_W, &dt_font_body, T->warn, v->pad_err, GD_LINE, 1);
  else dt_text(GD_X, y + 8, &dt_font_small, T->muted, DT_LEFT, "From 100 to 3000 MHz. One decimal at most.");
  for (int i = 0; i < 12; i++) {
    int c = i % 3, r = i / 3, kx = c * DT_W / 3, kw = (c + 1) * DT_W / 3 - kx, ky = GD_PAD_Y + r * GD_PAD_H;
    bool sel = v->pad_key == i;
    char s[2] = {gd_pad_keys[i], 0};
    dt_frame(kx + 3, ky + 3, kw - 6, GD_PAD_H - 6, sel ? 3 : 1, sel ? T->accent : T->border);
    if (s[0] == '<') {
      int cx = kx + kw / 2, cy = ky + GD_PAD_H / 2;
      int16_t t[6] = {(int16_t)(cx - 14), (int16_t)cy, (int16_t)(cx + 2), (int16_t)(cy - 11), (int16_t)(cx + 2), (int16_t)(cy + 11)};
      dt_poly(t, 3, T->accent_text);
      dt_rect(cx + 2, cy - 5, 13, 10, T->accent_text);
    } else dt_text(kx + kw / 2, ky + (GD_PAD_H - dt_font_title.height) / 2, &dt_font_title, sel ? T->accent_text : T->text, DT_CENTER, dt_strdup(s));
  }
  bool ok = v->pad_key == GD_PAD_OK;
  if (ok) dt_rect(3, GD_PAD_OK_Y, DT_W - 6, 30, T->accent);
  else dt_frame(3, GD_PAD_OK_Y, DT_W - 6, 30, 1, T->border);
  dt_text(DT_W / 2, GD_PAD_OK_Y + 7, &dt_font_bodyb, ok ? T->on_accent : T->accent_text, DT_CENTER, "USE THIS FREQUENCY");
}

static GD_FN GD_GUARD void gd_card(const gd_view_t *v) {
  const gd_step_t *st = v->st;
  int y = gd_top(v, DT_STATUS_H + 7);
  int bottom = (st->flags & GD_F_RESULT) ? GD_CODE_Y - 2 : GD_BANNER_Y - 2;
  if (st->kind == GD_PAD) { gd_pad(v, y); return; }
  if (st->kind == GD_AMOUNT) {
    char b[24], *p;
    const char *e = b + sizeof b - 1;
    highlight(y, 50, T->accent);
    p = v->amount_mm10 ? gd_tenths(b, e, v->amount, 0) : gd_uint(b, e, v->amount);
    gd_cat(p, e, " mm");
    dt_text(DT_W - GD_X, y + 8, &dt_font_title, T->strong, DT_RIGHT, dt_strdup(b));
    p = gd_cat(b, e, "IN STEPS OF ");
    p = v->amount_mm10 ? gd_tenths(p, e, v->amount_step, 1) : gd_uint(p, e, v->amount_step);
    gd_cat(p, e, " MM");
    dt_text(GD_X, y + 18, &dt_font_smallb, T->accent_text, DT_LEFT, dt_strdup(b));
    y += 62;
  }
  if (st->pic) { gd_pic(v, GD_X, y, st->pic); y += 36; }
  int top = gd_rows_up(v, bottom);
  gd_body_fit(v, st->body, y, top - 4);
}

//------------------------------------------------------------------------------
// GRAPH. One pair of functions maps a frequency to x and a reading to y, for
// the curve, the landmarks, the dips and the taps alike (plan D6).
//------------------------------------------------------------------------------
static GD_FN void gd_axis(int x, int y, int w, int h, uint32_t lo, uint32_t hi) {
  if (lo < 1) lo = 1;
  if (hi <= lo) hi = lo + 1;
  gd_g.x = (int16_t)x; gd_g.y = (int16_t)y; gd_g.w = (int16_t)w; gd_g.h = (int16_t)h;
  gd_g.lo = lo; gd_g.hi = hi;
  gd_g.l0 = log10f((float)lo);
  gd_g.k = (float)(w - 1) / (log10f((float)hi) - gd_g.l0);
}
static GD_FN int gd_x(uint32_t khz) {
  if (khz <= gd_g.lo) return gd_g.x;
  if (khz >= gd_g.hi) return gd_g.x + gd_g.w - 1;
  return gd_g.x + (int)((log10f((float)khz) - gd_g.l0) * gd_g.k + 0.5f);
}
static GD_FN int gd_y(int down) {                    // down: 0.01 dB; a dip goes down
  if (down < 0) down = 0;
  if (down > GD_Y_FULL) down = GD_Y_FULL;
  return gd_g.y + 3 + down * (gd_g.h - 7) / GD_Y_FULL;
}

// A curve: at most 240 points, the deepest of each group, as lines of 32 points that share their ends
static GD_FN void gd_curve(const gd_data_t *d, const int16_t *val, int n, int thick, dt_color_t c) {
  int16_t pts[64];
  int k = 0, inside = 0;
  if (!val || !d->trace_khz) return;
  for (int i = 0; i < d->trace_total; i++) inside += d->trace_khz[i] >= gd_g.lo && d->trace_khz[i] <= gd_g.hi;
  int group = (inside + 239) / 240;
  if (group < 1) return;
  for (int i = 0; i < n; i += group) {
    int best = i;
    for (int j = i + 1; j < i + group && j < n; j++) if (val[j] > val[best]) best = j;
    if (d->trace_khz[best] < gd_g.lo || d->trace_khz[best] > gd_g.hi) continue;
    pts[2 * k] = (int16_t)gd_x(d->trace_khz[best]); pts[2 * k + 1] = (int16_t)gd_y(val[best]);
    if (++k == 32) { dt_polyline(pts, 32, thick, c); pts[0] = pts[62]; pts[1] = pts[63]; k = 1; }
  }
  if (k >= 2) dt_polyline(pts, k, thick, c);
}

static GD_FN GD_GUARD void gd_edge_label(uint32_t khz, int align) {
  char b[16];
  gd_round(b, b + sizeof b - 1, khz, 1);
  dt_text(align == DT_LEFT ? gd_g.x : gd_g.x + gd_g.w, gd_g.y + gd_g.h + 2, &dt_font_small, T->muted, align, dt_strdup(b));
}

static GD_FN GD_GUARD void gd_graph(const gd_view_t *v) {
  const gd_step_t *st = v->st;
  const gd_data_t *d = v->d;
  char b[64], *p;
  const char *e = b + sizeof b - 1;
  int y = DT_STATUS_H + 7;
  bool wide = d->ax_hi_khz / (d->ax_lo_khz ? d->ax_lo_khz : 1) >= 8;
  if (!st->head && !st->ask && !st->label) {         // the state line (plan D8): measuring is a state of this screen
    b[0] = 0;
    if (d->phase == GD_PH_HANDS_OFF) { p = gd_cat(b, e, "HANDS OFF "); gd_uint(p, e, d->count); }
    else if (d->phase == GD_PH_MEASURING) { p = gd_cat(b, e, "MEASURING "); p = gd_uint(p, e, d->trace_n); p = gd_cat(p, e, " / "); gd_uint(p, e, d->trace_total); }
    else gd_cat(b, e, d->phase == GD_PH_LOOKING ? "LOOKING CLOSER" : "READY");
    dt_text(GD_X, y, &dt_font_big, d->phase == GD_PH_READY ? T->good : T->accent_text, DT_LEFT, dt_strdup(b));
    y += 27;
  } else y = gd_top(v, y);
  int gh = (st->flags & GD_F_RESULT) ? 100 : (st->flags & GD_F_LIVE) ? 96 : (st->flags & GD_F_CLOSEUP) ? 170 : 150;
  uint32_t lo = d->ax_lo_khz, hi = d->ax_hi_khz;
  if ((st->flags & GD_F_CLOSEUP) && d->n_dips) {     // the same curve, 15% to each side of the dip
    uint32_t f = d->dip[d->dip_sel < GD_DIPS_MAX ? d->dip_sel : 0].khz;
    lo = f - f * 3 / 20; hi = f + f * 3 / 20;
    wide = false;
  }
  gd_axis(12, y, 296, gh, lo, hi);
  dt_frame(gd_g.x - 1, gd_g.y, gd_g.w + 2, gd_g.h, 1, T->border);
  if (!(v->cond & GD_COND('w'))) {                    // (a raw trace says nothing about SWR: no line for it)
    dt_hdash(gd_g.x, gd_y(GD_Y_SWR2), gd_g.w, 1, 4, 4, T->two_line);
    dt_text(gd_g.x + 3, gd_y(GD_Y_SWR2) - 15, &dt_font_small, T->muted, DT_LEFT, "SWR 2");
  }
  if (st->flags & GD_F_TARGET) {
    int tx = gd_x(v->target_khz);
    dt_vdash(tx, gd_g.y + 1, gd_g.h - 2, 1, 3, 3, T->accent);
    dt_text(tx < DT_W / 2 ? tx + 4 : tx - 4, gd_g.y + 2, &dt_font_small, T->accent_text, tx < DT_W / 2 ? DT_LEFT : DT_RIGHT, "TARGET");
    if (d->prev) gd_curve(d, d->prev, d->trace_total, 1, T->muted);
  }
  gd_curve(d, d->trace, d->trace_n, 2, T->trace_color);
  y = gd_g.y + gd_g.h + 2;
  if (wide) {                                        // landmarks: where the well-known bands are
    static const struct { uint32_t khz; const char *s; } marks[] GD_RO = {
      {144000, "144"}, {433000, "433"}, {915000, "915"}, {1575000, "GPS"}, {2440000, "2.4G"}, {5500000, "5G"}};
    for (int i = 0; i < 6; i++) {
      bool r1 = i == 2 && (v->cond & GD_COND('j'));
      int x = gd_x(r1 ? 868000 : marks[i].khz);
      dt_vline(x, gd_g.y + gd_g.h - 5, 5, 1, T->border);
      dt_text(x, y, &dt_font_small, T->muted, DT_CENTER, r1 ? "868" : marks[i].s);
    }
  } else { gd_edge_label(gd_g.lo, DT_LEFT); gd_edge_label(gd_g.hi, DT_RIGHT); }
  y += 16;
  if ((st->flags & GD_F_TABLE) && d->phase == GD_PH_READY) {
    // The dips, numbered from the left, on the curve and in the table under it
    int last[3] = {-100, -100, -100};                // where the last number of each row of numbers is
    for (int i = 0; i < d->n_dips && i < GD_DIPS_MAX; i++) {
      const gd_dip_t *dip = &d->dip[i];
      bool sel = i == v->sel;
      char n[2] = {(char)('1' + i), 0};
      int dx = gd_x(dip->khz), row = 0;
      if (dx < gd_g.x + 9) dx = gd_g.x + 9;
      if (dx > gd_g.x + gd_g.w - 9) dx = gd_g.x + gd_g.w - 9;
      while (row < 2 && dx - last[row] < 19) row++;  // dips close together: their numbers one under the other
      last[row] = dx;
      int ny = gd_g.y + 4 + row * 19;
      if (sel) dt_rect(dx - 8, ny, 16, 17, T->accent); else dt_frame(dx - 8, ny, 16, 17, 1, T->border);
      dt_text(dx, ny, &dt_font_bodyb, sel ? T->on_accent : T->text, DT_CENTER, dt_strdup(n));
      int ry = y + i * 21;
      if (sel) highlight(ry, 21, T->accent); else dt_hline(0, ry + 20, DT_W, 1, T->rule);
      dt_text(GD_X, ry + 2, &dt_font_bodyb, sel ? T->accent_text : T->text, DT_LEFT, dt_strdup(n));
      gd_mhz(b, e, dip->khz);
      dt_text(40, ry + 2, &dt_font_bodyb, sel ? T->accent_text : T->text, DT_LEFT, dt_strdup(b));
      p = gd_cat(b, e, "SWR "); gd_swr(p, e, dip->swr100);
      dt_text(150, ry + 2, &dt_font_body, T->para, DT_LEFT, dt_strdup(b));
      if (dip->echo_of && dip->echo_of <= GD_DIPS_MAX) {
        p = gd_cat(b, e, "echo of "); gd_round(p, e, d->dip[dip->echo_of - 1].khz, 1);
        dt_text(DT_W - 12, ry + 3, &dt_font_small, T->muted, DT_RIGHT, dt_strdup(b));
      } else if (dip->swr100 > 124) {
        const char *r = gd_rating(dip->swr100);
        dt_text(DT_W - 12, ry + 2, &dt_font_bodyb, r[0] == 'G' ? T->good : r[0] == 'O' ? T->text : T->warn, DT_RIGHT, r);
      }
      if (gd_taps < GD_DIPS_MAX) {
        gd_tap[gd_taps].x0 = (int16_t)(dx - 14); gd_tap[gd_taps].x1 = (int16_t)(dx + 14);
        gd_tap[gd_taps].y0 = gd_g.y; gd_tap[gd_taps].y1 = (int16_t)(gd_g.y + gd_g.h); gd_taps++;
      }
      gd_box[i].y = (int16_t)ry; gd_box[i].h = 21; gd_boxes = (uint8_t)(i + 1);
    }
    gd_box_base = GD_HIT_DIP;
    y += d->n_dips * 21 + 6;
  }
  if (st->flags & GD_F_LIVE) {                       // the reading, big; the best so far under it
    p = gd_cat(b, e, "SWR "); gd_swr(p, e, d->swr_t100);
    dt_text(GD_X, y, &dt_font_title, T->strong, DT_LEFT, dt_strdup(b));
    const char *r = gd_rating(d->swr_t100);
    if (d->swr_t100 > 124) dt_text(DT_W - GD_X, y + 6, &dt_font_big, r[0] == 'G' ? T->good : r[0] == 'O' ? T->text : T->warn, DT_RIGHT, r);
    y += 36;
    p = gd_cat(b, e, "Best so far "); gd_swr(p, e, d->best_swr100);
    dt_text(GD_X, y, &dt_font_body, T->para, DT_LEFT, dt_strdup(b));
    if (d->dip_khz) dt_text(DT_W - GD_X, y, &dt_font_bodyb, T->accent_text, DT_RIGHT, d->dip_khz < v->target_khz ? "SHORTEN" : "LENGTHEN");
    y += 22;
  }
  int bottom = (st->flags & GD_F_RESULT) ? GD_CODE_Y - 2 : GD_BANNER_Y - 2;
  int top = gd_rows_up(v, bottom);
  if (d->phase == GD_PH_READY || !(st->flags & GD_F_TABLE)) gd_body_fit(v, st->body, y, top - 4);
}

//------------------------------------------------------------------------------
// Entry points
//------------------------------------------------------------------------------
static GD_FN void gd_begin(void) { gd_boxes = gd_taps = gd_box_base = 0; }

// A guide screen between the status bar and the keys
static GD_API void gd_build(const gd_view_t *v) {
  gd_begin();
  switch (v->st->kind) {
    case GD_CHOICE: gd_choice(v); break;
    case GD_GRAPH:  gd_graph(v); break;
    default:        gd_card(v); break;
  }
  if (v->st->flags & GD_F_RESULT) gd_code(v);
  gd_chrome(v);
}
// OPEN, SHORT and LOAD are the calibration wizard's drawing: the guide adds its banner and legend
static GD_API void gd_build_over(const gd_view_t *v) {
  gd_begin();
  gd_chrome(v);
}

GD_API int gd_hit(int x, int y) {
  for (int i = 0; i < gd_taps; i++)
    if (x >= gd_tap[i].x0 && x < gd_tap[i].x1 && y >= gd_tap[i].y0 && y < gd_tap[i].y1) return GD_HIT_DIP + i;
  for (int i = 0; i < gd_boxes; i++)
    if (y >= gd_box[i].y && y < gd_box[i].y + gd_box[i].h) return gd_box_base + i;
  if (gd_box_base == GD_HIT_PAD) {
    if (y >= GD_PAD_Y && y < GD_PAD_Y + 4 * GD_PAD_H && x >= 0 && x < DT_W) return GD_HIT_PAD + (y - GD_PAD_Y) / GD_PAD_H * 3 + x * 3 / DT_W;
    if (y >= GD_PAD_OK_Y && y < GD_PAD_OK_Y + 30) return GD_HIT_PAD + GD_PAD_OK;
  }
  return GD_HIT_NONE;
}
#endif // DT_GUIDE
