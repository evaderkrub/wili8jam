/*
 * On-screen console for wili8jam
 *
 * Ring buffer of text lines rendered on the 128x128 DVI framebuffer.
 * Provides a PICO-8-like boot/REPL experience without serial connection.
 */

#include "p8_console.h"
#include "p8_console_scroll.h"
#include "p8_api.h"
#include "gfx.h"
#include "lua.h"
#include "lauxlib.h"

#include <string.h>
#include <stdio.h>
#include <stdarg.h>

// Console dimensions (using 4x6 font)
#define CON_COLS 32    // 128 / 4 = 32 chars per line (4px = 3px glyph + 1px gap)
#define CON_ROWS 20    // 120px / 6 = 20 lines, leaving room for input line
#define CON_BUF_ROWS 256 // ring buffer size (keep scrollback)

static char con_buf[CON_BUF_ROWS][CON_COLS + 1];
static int con_head = 0;    // next row to write
static int con_count = 0;   // total rows written (for scroll position)
static int con_cursor_x = 0; // cursor X within current line
static int con_scroll = 0;       /* rows scrolled up from live bottom (0 = latest) */
#define CON_TRACK_Y0 0
#define CON_TRACK_H  120         /* console text area y0..119 */
static int con_total_rows(void) {
    int t = con_count + 1;       /* committed newlines + current line */
    return t < CON_BUF_ROWS ? t : CON_BUF_ROWS;
}

// Console colors
static int con_bg_color = 0;   // black (can be changed by cls)
#define CON_FG_COLOR 6   // light grey
#define CON_PROMPT_COLOR 12 // blue

void p8_console_init(void) {
    memset(con_buf, 0, sizeof(con_buf));
    con_head = 0;
    con_count = 0;
    con_cursor_x = 0;
    con_scroll = 0;
}

static void con_newline(void) {
    con_head = (con_head + 1) % CON_BUF_ROWS;
    con_count++;
    con_cursor_x = 0;
    memset(con_buf[con_head], 0, CON_COLS + 1);
}

void p8_console_print(const char *str) {
    if (!str) return;
    con_scroll = 0;

    while (*str) {
        if (*str == '\n') {
            con_newline();
            str++;
            continue;
        }
        if (con_cursor_x >= CON_COLS) {
            con_newline();
        }
        con_buf[con_head][con_cursor_x++] = *str++;
        con_buf[con_head][con_cursor_x] = '\0';
    }
}

void p8_console_printf(const char *fmt, ...) {
    char tmp[256];
    va_list args;
    va_start(args, fmt);
    vsnprintf(tmp, sizeof(tmp), fmt, args);
    va_end(args);
    p8_console_print(tmp);
}

void p8_console_clear(void) {
    memset(con_buf, 0, sizeof(con_buf));
    con_head = 0;
    con_count = 0;
    con_cursor_x = 0;
    con_scroll = 0;
}

void p8_console_set_bg(int color) {
    con_bg_color = color & 0xF;
}

void p8_console_scroll(int delta) {
    con_scroll = con_scroll_clamp(con_scroll + delta, con_total_rows(), CON_ROWS);
}
void p8_console_scroll_page(int dir) {
    /* dir -1 = PgUp (older), +1 = PgDn (newer) */
    p8_console_scroll(-dir * (CON_ROWS - 1));
}
void p8_console_scroll_home(void) {
    con_scroll = con_scroll_clamp(CON_BUF_ROWS, con_total_rows(), CON_ROWS); /* oldest */
}
void p8_console_scroll_end(void) { con_scroll = 0; }

bool p8_console_scrollbar_rect(int *x0, int *y0, int *x1, int *y1) {
    con_sb_geom g = con_scrollbar_geom(con_total_rows(), CON_ROWS, con_scroll,
                                       CON_TRACK_Y0, CON_TRACK_H);
    if (!g.visible) return false;
    if (x0) *x0 = 122; if (x1) *x1 = 127;
    if (y0) *y0 = g.y0; if (y1) *y1 = g.y1;
    return true;
}
void p8_console_drag_to(int mouse_y) {
    con_scroll = con_scroll_from_drag(mouse_y, con_total_rows(), CON_ROWS,
                                      CON_TRACK_Y0, CON_TRACK_H);
}

void p8_console_draw(void) {
    gfx_cls(con_bg_color);

    int total = con_total_rows();
    int visible = total < CON_ROWS ? total : CON_ROWS;

    for (int i = 0; i < visible; i++) {
        /* bottom visible row is (con_head - con_scroll) */
        int row_idx = con_head - con_scroll - (visible - 1 - i);
        row_idx = ((row_idx % CON_BUF_ROWS) + CON_BUF_ROWS) % CON_BUF_ROWS;
        int y = i * 6;
        if (con_buf[row_idx][0] != '\0')
            gfx_print_w(con_buf[row_idx], 0, y, CON_FG_COLOR, 4);
    }

    con_sb_geom g = con_scrollbar_geom(total, CON_ROWS, con_scroll,
                                       CON_TRACK_Y0, CON_TRACK_H);
    if (g.visible) {
        gfx_rectfill(122, 0, 127, 119, 1);          /* track (dark blue), 6px wide */
        gfx_rectfill(122, g.y0, 127, g.y1, 6);      /* thumb (light grey) */
    }
}

// Smart print: if called with (str) or (str, color) → console output.
// If called with (str, x, y, [c]) → screen draw (PICO-8 style).
// This replaces the p8_print from p8_api.c in REPL mode.
static int console_print(lua_State *L) {
    int nargs = lua_gettop(L);

    // If 3+ args and args 2,3 are numbers → PICO-8 screen print.
    // Delegate to the one true screen-print so the draw palette, camera and
    // cursor are applied identically. Carts that capture `print` as a value
    // (e.g. multi_print = string_caller(print, split)) hold THIS function, so
    // it must match p8_print exactly once given screen-draw arguments —
    // otherwise pal()/camera() are silently ignored for indirect print calls.
    if (nargs >= 3 && lua_isnumber(L, 2) && lua_isnumber(L, 3)) {
        return p8_print(L);
    }

    // Console mode: print all args separated by tabs (like standard Lua print)
    int n = lua_gettop(L);
    for (int i = 1; i <= n; i++) {
        if (i > 1) p8_console_print("\t");
        const char *s = luaL_tolstring(L, i, NULL);
        if (s) p8_console_print(s);
        lua_pop(L, 1);
    }
    p8_console_print("\n");

    // Mirror to serial (USB CDC)
    for (int i = 1; i <= n; i++) {
        if (i > 1) printf("\t");
        const char *s = luaL_tolstring(L, i, NULL);
        if (s) printf("%s", s);
        lua_pop(L, 1);
    }
    printf("\n");

    return 0;
}

void p8_console_register(lua_State *L) {
    lua_register(L, "print", console_print);
}
