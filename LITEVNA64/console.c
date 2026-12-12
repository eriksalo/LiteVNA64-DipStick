/*
 * DipStick for the LiteVNA 64: the USB console (a serial port, plain text).
 * AetherVNA's usb.c hands each line typed to console_line(). Only what a
 * DipStick user or tester needs is here; AetherVNA's measurement commands
 * belong to AetherVNA's own firmware.
 * GPL v3 or later, like DipStick and AetherVNA.
 */
#include "aether/hw.h"
#include "board.h"

#ifndef DT_BUILD
#define DT_BUILD "unknown"
#endif

static int streq(const char *a, const char *b) { while (*a && *a == *b) a++, b++; return *a == *b; }

void console_line(char *line)
{
    while (*line == ' ') line++;
    char *e = line;
    while (*e && *e != ' ') e++;
    *e = 0;
    if (!*line) return;
    if (streq(line, "help")) {
        con_puts("version     what is running\r\n"
                 "capture     the screen as text (AetherVNA's host/screenshot.py makes a PNG)\r\n"
                 "erase       forget every DipStick setting and calibration\r\n"
                 "bootloader  restart ready for a firmware file\r\n"
                 "reset       restart\r\n");
    }
    else if (streq(line, "version")) con_puts("DipStick for LiteVNA 64 " DT_BUILD " " __DATE__ " " __TIME__ " (hardware layer: AetherVNA)\r\n");
    else if (streq(line, "capture")) dipstick_screenshot();
    else if (streq(line, "erase")) { dipstick_erase_all(); con_puts("erased; restart to begin afresh\r\n"); }
    else if (streq(line, "bootloader") || streq(line, "reset")) {
        if (jog_pressed()) { con_puts("error: the jog is pressed; a reset now would start the ROM bootloader\r\n"); return; }
        if (streq(line, "bootloader")) { con_puts("entering bootloader\r\n"); enter_bootloader(); }
        con_flush(); SCB_AIRCR = 0x05FA0004;
    }
    else { con_puts(line); con_puts("?\r\n"); }
}
