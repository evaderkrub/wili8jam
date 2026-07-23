// src/fw2/picker.c — full-screen touch cart picker (ST7796 + FT6336U).
//
// A paged list: a title bar, up to ROWS_PER_PAGE tappable cart rows, and a
// PREV / page / NEXT footer. A fresh touch (press edge) in a row launches that
// cart; in the footer it pages. Drawn with the ST7796 native primitives over
// the whole 480x320 panel (the picker owns the screen — no engine framebuffer).
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "pico/stdlib.h"
#include "picker.h"
#include "st7796.h"
#include "ft6336.h"
#include "uartkbd.h"
#include "diag.h"

static inline uint16_t be(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

// Layout (panel coords, 0..479 x 0..319).
#define TITLE_H        40
#define ROW_H          34
#define FOOT_H         40
#define FOOT_Y         (320 - FOOT_H)                 // 280
#define ROWS_PER_PAGE  ((FOOT_Y - TITLE_H) / ROW_H)   // 7
#define FOOT_BTN_W     120
#define ROW_CODE_X     412     // x >= this within a row = the CODE (view source) zone

// Colors (logical RGB565; be() swaps to the panel's big-endian wire order).
#define C_BG       be(0x0000)
#define C_TITLE_BG be(0x28A8)   // dark teal
#define C_ROW_A    be(0x10A2)   // dark blue-gray
#define C_ROW_B    be(0x2104)   // lighter blue-gray
#define C_HILITE   be(0xFD20)   // orange (tap feedback)
#define C_FOCUS    be(0x034A)   // teal-green (the last-used cart, on re-entry)
#define C_MARK     be(0xFFE0)   // yellow (focus left-stripe)
#define C_SEL      be(0x4A69)   // gray-blue (button-nav selection cursor)
#define C_BTN_ON   be(0x4208)   // active footer button
#define C_BTN_OFF  be(0x1082)   // disabled footer button
#define C_WHITE    be(0xFFFF)
#define C_BLACK    be(0x0000)
#define C_DIM      be(0x8410)   // index tag

// Strip directory + .p8/.p8.png extension to a short display name.
static void disp_name(const char *path, char *out, size_t cap) {
    const char *base = strrchr(path, '/');
    base = base ? base + 1 : path;
    size_t l = strlen(base);
    if (l >= 7 && strcasecmp(base + l - 7, ".p8.png") == 0) l -= 7;
    else if (l >= 3 && strcasecmp(base + l - 3, ".p8") == 0) l -= 3;
    if (l > 30) l = 30;            // keep clear of the right-side index tag
    if (l >= cap) l = cap - 1;
    memcpy(out, base, l);
    out[l] = 0;
}

static int npages_of(int n) { return (n + ROWS_PER_PAGE - 1) / ROWS_PER_PAGE; }

static void draw_row(const char (*paths)[80], int idx, int r, uint16_t bg, uint16_t fg) {
    int y = TITLE_H + r * ROW_H;
    st7796_fill_rect(0, y, 480, ROW_H, bg);
    char nm[40];
    disp_name(paths[idx], nm, sizeof nm);
    st7796_draw_text(12, y + (ROW_H - 16) / 2, 2, fg, bg, nm);
}

static void draw_page(const char (*paths)[80], int n, int page, int focus, int sel) {
    st7796_fill_screen(C_BG);

    st7796_fill_rect(0, 0, 480, TITLE_H, C_TITLE_BG);
    st7796_draw_text(10, (TITLE_H - 16) / 2, 2, C_WHITE, C_TITLE_BG, "WILI8  SELECT CART");

    int start = page * ROWS_PER_PAGE;
    for (int r = 0; r < ROWS_PER_PAGE; r++) {
        int idx = start + r;
        if (idx >= n) break;
        int ry = TITLE_H + r * ROW_H;
        uint16_t bg = (idx == sel) ? C_SEL
                    : (idx == focus) ? C_FOCUS
                    : ((r & 1) ? C_ROW_B : C_ROW_A);
        draw_row(paths, idx, r, bg, C_WHITE);
        if (idx == sel)
            st7796_fill_rect(0, ry, 5, ROW_H, C_WHITE);  // white stripe = nav cursor
        else if (idx == focus)
            st7796_fill_rect(0, ry, 5, ROW_H, C_MARK);   // left stripe = last-used cart
        // Right-edge CODE marker (tap here to view source instead of launching).
        st7796_fill_rect(ROW_CODE_X, ry, 480 - ROW_CODE_X, ROW_H, be(0x0208));
        st7796_draw_text(ROW_CODE_X + 12, ry + (ROW_H - 16) / 2, 2, be(0x9E7F), be(0x0208), "<>");
    }

    int npages = npages_of(n);
    bool has_prev = page > 0, has_next = page < npages - 1;
    st7796_fill_rect(0, FOOT_Y, 480, FOOT_H, C_BLACK);
    uint16_t pbg = has_prev ? C_BTN_ON : C_BTN_OFF;
    uint16_t nbg = has_next ? C_BTN_ON : C_BTN_OFF;
    st7796_fill_rect(0, FOOT_Y, FOOT_BTN_W, FOOT_H, pbg);
    st7796_draw_text(20, FOOT_Y + (FOOT_H - 16) / 2, 2, C_WHITE, pbg, "<PREV");
    st7796_fill_rect(480 - FOOT_BTN_W, FOOT_Y, FOOT_BTN_W, FOOT_H, nbg);
    st7796_draw_text(480 - FOOT_BTN_W + 20, FOOT_Y + (FOOT_H - 16) / 2, 2, C_WHITE, nbg, "NEXT>");
    char pg[16];
    snprintf(pg, sizeof pg, "%d/%d", page + 1, npages);
    st7796_draw_text(210, FOOT_Y + (FOOT_H - 16) / 2, 2, C_WHITE, C_BLACK, pg);
}

int picker_run(const char (*paths)[80], int *pn, bool (*poll)(void), bool *out_view_code,
               int focus) {
    // Open on the page holding the last-used cart so exiting a cart lands you back
    // where you were; the nav cursor starts there too (focus<0 or out of range = top).
    int page = (focus >= 0 && focus < *pn) ? focus / ROWS_PER_PAGE : 0;
    int sel  = (focus >= 0 && focus < *pn) ? focus : 0;
    if (out_view_code) *out_view_code = false;
    draw_page(paths, *pn, page, focus, sel);
    DIAG("picker: %d carts, %d page(s), focus %d\n", *pn, npages_of(*pn), focus);

    // Treat a finger already down on entry as the prior state so only a fresh
    // press registers.
    uint16_t tx = 0, ty = 0;
    bool prev_down = ft6336_poll(&tx, &ty);

    while (true) {
        if (poll && poll()) {                      // USB hotplug -> list changed
            int np = npages_of(*pn);
            if (page >= np) page = np ? np - 1 : 0; // clamp if the list shrank
            if (sel >= *pn) sel = *pn ? *pn - 1 : 0;
            draw_page(paths, *pn, page, focus, sel);
        }
        int n = *pn;                               // current count (may change between passes)

        // ---- Physical buttons: nav moves the cursor, OK/CENTER launches, ----
        // ---- HOME views source, LEFT/RIGHT/PAGE page.                     ----
        uartkbd_task();
        uartkbd_event_t ev;
        while (uartkbd_next_event(&ev)) {
            if (!ev.pressed || n <= 0) continue;
            int npages = npages_of(n);
            switch (ev.btn) {
            case UARTKBD_BTN_NAV_UP:
                if (sel > 0) { sel--; page = sel / ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
                break;
            case UARTKBD_BTN_NAV_DOWN:
                if (sel < n - 1) { sel++; page = sel / ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
                break;
            case UARTKBD_BTN_NAV_LEFT:
                if (page > 0) { page--; sel = page * ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
                break;
            case UARTKBD_BTN_NAV_RIGHT:
            case UARTKBD_BTN_PAGE:
                if (page < npages - 1) { page++; sel = page * ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
                break;
            case UARTKBD_BTN_OK:
            case UARTKBD_BTN_NAV_CENTER:
                DIAG("picker: launch [%d] %s (button)\n", sel, paths[sel]);
                return sel;
            case UARTKBD_BTN_HOME:
                if (out_view_code) *out_view_code = true;
                DIAG("picker: code [%d] %s (button)\n", sel, paths[sel]);
                return sel;
            default: break;
            }
        }

        bool down = ft6336_poll(&tx, &ty);
        bool fresh = down && !prev_down;
        prev_down = down;
        if (!fresh) { sleep_ms(8); continue; }

        int x = tx, y = ty;
        if (y >= FOOT_Y) {                         // footer
            if (x < FOOT_BTN_W) {
                if (page > 0) { page--; sel = page * ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
            } else if (x >= 480 - FOOT_BTN_W) {
                if (page < npages_of(n) - 1) { page++; sel = page * ROWS_PER_PAGE; draw_page(paths, n, page, focus, sel); }
            }
            continue;
        }
        if (y >= TITLE_H && y < TITLE_H + ROWS_PER_PAGE * ROW_H) {   // a cart row
            int r = (y - TITLE_H) / ROW_H;
            int idx = page * ROWS_PER_PAGE + r;
            if (idx < n) {
                bool code = (x >= ROW_CODE_X);   // right-edge CODE zone vs body
                if (out_view_code) *out_view_code = code;
                draw_row(paths, idx, r, code ? be(0x0410) : C_HILITE, C_WHITE);  // tap feedback
                DIAG("picker: %s [%d] %s\n", code ? "code" : "launch", idx, paths[idx]);
                return idx;
            }
        }
    }
}
