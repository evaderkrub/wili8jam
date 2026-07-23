// src/fw2/panel_status.c — side-panel status: cart name (left) + battery (right).
//
// The panels flank the centered 256x256 game image (left x[0..111], right
// x[368..479]). Battery data rides the button coprocessor's charger telemetry
// (hw_buttons_battery); redrawn at most 1 Hz and only on change, so the cart
// frame budget is untouched.
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "panel_status.h"
#include "hw_buttons.h"
#include "st7796.h"
#include "display_fw2.h"

static inline uint16_t be(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

#define LEFT_W     FW2_DST_X                 // 112
#define RIGHT_X    (FW2_DST_X + FW2_DST_W)   // 368
#define NAME_CHARS 9                         // scale-2 cell 12 px: 9*12=108 <= 112
#define C_DIMTXT   be(0x8410)                // mid gray
#define C_BLACK    be(0x0000)

static char s_batt_last[24];                 // last drawn battery text ("" = none)
static absolute_time_t s_batt_next;

// Strip dirs + .p8/.p8.png (same rule as the picker) and wrap the name into
// NAME_CHARS-wide scale-2 lines down the left panel.
static void draw_name(const char *path) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t l = strlen(base);
    if (l >= 7 && strcasecmp(base + l - 7, ".p8.png") == 0) l -= 7;
    else if (l >= 3 && strcasecmp(base + l - 3, ".p8") == 0) l -= 3;
    int y = 8;
    for (size_t off = 0; off < l && y <= 320 - 16; off += NAME_CHARS, y += 18) {
        char line[NAME_CHARS + 1];
        size_t n = l - off;
        if (n > NAME_CHARS) n = NAME_CHARS;
        memcpy(line, base + off, n);
        line[n] = 0;
        st7796_draw_text(4, y, 2, C_DIMTXT, C_BLACK, line);
    }
}

void panel_status_draw(const char *cart_path) {
    st7796_fill_rect(0, 0, LEFT_W, 320, C_BLACK);
    st7796_fill_rect(RIGHT_X, 0, 480 - RIGHT_X, 320, C_BLACK);
    if (cart_path) draw_name(cart_path);
    s_batt_last[0] = 0;                      // force repaint on the next tick
    s_batt_next = get_absolute_time();       // tick immediately
}

void panel_status_battery_tick(void) {
    if (absolute_time_diff_us(get_absolute_time(), s_batt_next) > 0) return;
    s_batt_next = make_timeout_time_ms(1000);
    uartkbd_charger_t c;
    if (!hw_buttons_battery(&c)) return;
    const char *st = "BATT";
    if (c.charge_status == UARTKBD_CHG_PRECHARGE ||
        c.charge_status == UARTKBD_CHG_FASTCHARGE) st = "CHRG";
    else if (c.charge_status == UARTKBD_CHG_DONE)  st = "DONE";
    char txt[24];
    snprintf(txt, sizeof txt, "%u.%02uV %s",
             c.vbatt_mv / 1000, (c.vbatt_mv % 1000) / 10, st);
    if (strcmp(txt, s_batt_last) == 0) return;
    strncpy(s_batt_last, txt, sizeof s_batt_last - 1);
    s_batt_last[sizeof s_batt_last - 1] = 0;
    // Two scale-2 lines ("4.02V" then "CHRG"): each <= 5 chars = 60 px, fits 112.
    char volts[12];
    snprintf(volts, sizeof volts, "%u.%02uV", c.vbatt_mv / 1000, (c.vbatt_mv % 1000) / 10);
    st7796_fill_rect(RIGHT_X, 8, 480 - RIGHT_X, 44, C_BLACK);
    st7796_draw_text(RIGHT_X + 4, 8, 2, C_DIMTXT, C_BLACK, volts);
    st7796_draw_text(RIGHT_X + 4, 28, 2, C_DIMTXT, C_BLACK, st);
}
