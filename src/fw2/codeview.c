// src/fw2/codeview.c — read-only, touch-scrollable cart source viewer (ST7796 + FT6336U).
//
// Renders Lua source as scale-1 text (top bar + body + UP/DOWN/BACK footer) and runs
// its own touch loop until BACK. Lines are located by scanning `src` for newlines on
// each redraw (cheap; carts are tens of KB at most) — no per-line index array, so no
// SRAM cost beyond a one-line scratch buffer.
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "codeview.h"
#include "st7796.h"
#include "ft6336.h"
#include "uartkbd.h"

static inline uint16_t be(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

// Layout (panel coords).
#define BAR_H     20
#define FOOT_H    38
#define FOOT_Y    (320 - FOOT_H)     // 282
#define BODY_Y    (BAR_H + 2)        // 22
#define ROW_H     8                  // scale-1 glyph cell height
#define VIS_ROWS  ((FOOT_Y - BODY_Y) / ROW_H)   // 32
#define COLS      78                 // scale-1 chars across (6px cells, ~480/6)
#define BACK_X    400                // BACK button spans x[400..479] in the top bar

// Colors (logical RGB565; be() -> panel big-endian).
#define C_BG    be(0x0841)   // near-black blue
#define C_BAR   be(0x028A)   // teal bar
#define C_TXT   be(0xCEDA)   // light text
#define C_BTN   be(0x4208)   // button gray
#define C_WHITE be(0xFFFF)

static int count_lines(const char *src, int len) {
    int n = 1;
    for (int i = 0; i < len; i++) if (src[i] == '\n') n++;
    return n;
}

// Byte offset where line `ln` (0-based) begins.
static int line_offset(const char *src, int len, int ln) {
    if (ln <= 0) return 0;
    int seen = 0;
    for (int i = 0; i < len; i++) {
        if (src[i] == '\n') {
            if (++seen == ln) return i + 1;
        }
    }
    return len;
}

static void draw_screen(const char *src, int len, int top, int total) {
    st7796_fill_screen(C_BG);
    // Top bar + BACK button.
    st7796_fill_rect(0, 0, 480, BAR_H, C_BAR);
    char hdr[40];
    snprintf(hdr, sizeof hdr, "CODE  ln %d/%d", top + 1, total);
    st7796_draw_text(6, (BAR_H - 8) / 2, 1, C_WHITE, C_BAR, hdr);
    st7796_fill_rect(BACK_X, 0, 480 - BACK_X, BAR_H, C_BTN);
    st7796_draw_text(BACK_X + 18, (BAR_H - 8) / 2, 1, C_WHITE, C_BTN, "< BACK");

    // Body: VIS_ROWS lines from `top`.
    int off = line_offset(src, len, top);
    for (int r = 0; r < VIS_ROWS; r++) {
        char line[COLS + 1];
        int n = 0;
        while (off < len && src[off] != '\n' && n < COLS) {
            char c = src[off++];
            line[n++] = (c == '\t') ? ' ' : c;   // expand tabs so indent survives
        }
        line[n] = 0;
        // skip the rest of an over-long line up to the newline
        while (off < len && src[off] != '\n') off++;
        if (off < len) off++;   // step over the newline
        if (n > 0) st7796_draw_text(2, BODY_Y + r * ROW_H, 1, C_TXT, C_BG, line);
    }

    // Footer: UP (left) / DOWN (right) scroll buttons.
    st7796_fill_rect(0, FOOT_Y, 480, FOOT_H, C_BG);
    st7796_fill_rect(0, FOOT_Y, 236, FOOT_H, C_BTN);
    st7796_draw_text(96, FOOT_Y + (FOOT_H - 16) / 2, 2, C_WHITE, C_BTN, "UP");
    st7796_fill_rect(244, FOOT_Y, 236, FOOT_H, C_BTN);
    st7796_draw_text(330, FOOT_Y + (FOOT_H - 16) / 2, 2, C_WHITE, C_BTN, "DOWN");
}

void codeview_show(const char *src, int len, void (*poll)(void)) {
    if (!src || len <= 0) { src = "(no source available)"; len = 21; }
    int total = count_lines(src, len);
    int maxtop = total - VIS_ROWS; if (maxtop < 0) maxtop = 0;
    int top = 0;
    int page = VIS_ROWS - 2; if (page < 1) page = 1;
    draw_screen(src, len, top, total);

    uint16_t tx = 0, ty = 0;
    bool prev_down = ft6336_poll(&tx, &ty);   // ignore a finger already down on entry

    while (true) {
        if (poll) poll();

        // Physical buttons: NAV_UP/NAV_DOWN page-scroll, PAGE = down, CANCEL = back.
        uartkbd_task();
        uartkbd_event_t ev;
        while (uartkbd_next_event(&ev)) {
            if (!ev.pressed) continue;
            if (ev.btn == UARTKBD_BTN_CANCEL) return;
            int nt = top;
            if (ev.btn == UARTKBD_BTN_NAV_UP) nt = top - page;
            else if (ev.btn == UARTKBD_BTN_NAV_DOWN || ev.btn == UARTKBD_BTN_PAGE) nt = top + page;
            else continue;
            if (nt < 0) nt = 0;
            if (nt > maxtop) nt = maxtop;
            if (nt != top) { top = nt; draw_screen(src, len, top, total); }
        }

        bool down = ft6336_poll(&tx, &ty);
        bool fresh = down && !prev_down;
        prev_down = down;
        if (!fresh) { sleep_ms(8); continue; }

        int x = tx, y = ty;
        if (y < BAR_H && x >= BACK_X) return;            // BACK
        if (y >= FOOT_Y) {                               // scroll
            int nt = top + ((x < 240) ? -page : page);
            if (nt < 0) nt = 0;
            if (nt > maxtop) nt = maxtop;
            if (nt != top) { top = nt; draw_screen(src, len, top, total); }
        }
    }
}
