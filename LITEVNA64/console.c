/*
 * DipStick for the LiteVNA 64: the USB console (a serial port, plain text).
 * AetherVNA's usb.c hands each line typed to console_line(). Only what a
 * DipStick user or tester needs is here; AetherVNA's measurement commands
 * belong to AetherVNA's own firmware.
 * GPL v3 or later, like DipStick and AetherVNA.
 */
#include "aether/hw.h"
#include "board.h"

// The milestone and the exact build, from compile.sh. lv_flash.py finds the "version" line inside an
// image file and reads both from it; the line has no date or time, so the same sources give the same file.
#ifndef DT_BUILD
#define DT_BUILD "unknown"
#endif
#ifndef DT_BUILD_ID
#define DT_BUILD_ID "nogit"
#endif

static int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

void console_line(char *line)
{
    while (*line == ' ') line++;
    char *e = line;
    while (*e && *e != ' ') e++;
    char *args = *e ? e + 1 : e;
    *e = 0;
    (void)args;
    if (!*line) return;
    if (streq(line, "help")) {
        con_puts("version     what is running\r\n"
                 "capture     the screen as text (AetherVNA's host/screenshot.py makes a PNG)\r\n"
                 "erase       forget every DipStick setting and calibration\r\n"
                 "bootloader  restart ready for a firmware file\r\n"
                 "reset       restart\r\n");
    }
    else if (streq(line, "version")) con_puts("DipStick for LiteVNA 64 " DT_BUILD " " DT_BUILD_ID " (hardware layer: AetherVNA)\r\n");
    else if (streq(line, "capture")) dipstick_screenshot();
    else if (streq(line, "erase")) {
        int done = dipstick_erase_all();             // about 3 s
        con_puts(done > 0 ? "erased; nothing is saved until the unit is switched off and on\r\n" :
                 done < 0 ? "error: the jog is pressed; let go of it and send erase again\r\n" : "error: the erase failed\r\n");
    }
    else if (streq(line, "bootloader") || streq(line, "reset")) {
        if (jog_pressed()) { con_puts("error: the jog is pressed; a reset now would start the ROM bootloader\r\n"); return; }
        if (streq(line, "bootloader")) { con_puts("entering bootloader\r\n"); enter_bootloader(); }
        con_flush(); SCB_AIRCR = 0x05FA0004;
    }
#ifdef LV_INFO_ONLY
    else if (streq(line, "dump")) {                  // info file only: dump <hex address> <hex length>, flash and option bytes, read only
        uint32_t v[2] = {0, 0};
        for (int i = 0; i < 2; i++) {
            while (*args == ' ') args++;
            for (; *args && *args != ' '; args++) {
                char c = *args; uint32_t d = c >= '0' && c <= '9' ? (uint32_t)(c - '0') : c >= 'a' && c <= 'f' ? (uint32_t)(c - 'a' + 10) : c >= 'A' && c <= 'F' ? (uint32_t)(c - 'A' + 10) : 0;
                v[i] = (v[i] << 4) | d;
            }
        }
        uint32_t a = v[0], end = v[0] + v[1];
        int in_flash = a >= 0x08000000u && end <= 0x08100000u && end >= a, in_ob = a >= 0x1FFFF800u && end <= 0x1FFFF830u && end >= a;
        if (!in_flash && !in_ob) { con_puts("error: outside the flash and the option bytes\r\n"); return; }
        static const char hex[] = "0123456789abcdef";
        while (a < end) {
            char out[70]; int n = 0;
            for (int i = 0; i < 32 && a < end; i++, a++) { uint8_t b = *(volatile uint8_t *)a; out[n++] = hex[b >> 4]; out[n++] = hex[b & 15]; }
            out[n++] = '\r'; out[n++] = '\n'; out[n] = 0;
            con_puts(out); con_flush(); wdt_feed();
        }
        con_puts("end\r\n");
    }
#endif
    else { con_puts(line); con_puts("?\r\n"); }
}
