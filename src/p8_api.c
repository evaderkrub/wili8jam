/*
 * PICO-8 API Layer for wili8jam
 *
 * Registers all PICO-8 standard library functions as Lua globals.
 * Wraps existing gfx.c, input.c, audio.c hardware drivers.
 */

#include "p8_api.h"
#include "p8_cart.h"
#include "p8_console.h"
#include "p8_sfx.h"
#include "gfx.h"
#include "input.h"
#include "audio.h"

#include "lua.h"
#include "lauxlib.h"
#include "lualib.h"
#include "tlsf/tlsf.h"
#ifdef WILI8C_PROFILE
#include "host_prof.h"
#endif
#include "pico/stdlib.h"
#include "fatfs/ff.h"

#include <string.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

// PICO-8 is lenient about numeric API arguments: nil coerces to 0 and
// booleans to 0/1 (carts in the wild rely on this — e.g. spr(nil),
// srand(nil), bor(x,b)). Numeric strings still coerce via Lua's rules.
static lua_Number p8_num(lua_State *L, int idx) {
    if (lua_isnoneornil(L, idx)) return 0;
    if (lua_isboolean(L, idx)) return lua_toboolean(L, idx) ? 1 : 0;
    /* Non-numeric string: PICO-8 runs it through tonum → nil → 0 */
    if (lua_type(L, idx) == LUA_TSTRING && !lua_isnumber(L, idx)) return 0;
    return luaL_checknumber(L, idx);
}

// ============================================================
// PICO-8 Virtual Memory (32KB)
// ============================================================

#define P8_MEM_SIZE     0x10000   /* 64KB: 0x0000-0x7FFF std + 0x8000-0xFFFF user RAM (PICO-8 0.2.x) */

// Memory map offsets
#define P8_SPRITE_LO    0x0000  // 0x0000-0x0FFF: sprite sheet lower
#define P8_SPRITE_HI    0x1000  // 0x1000-0x1FFF: sprite sheet upper / map shared
#define P8_MAP_LO       0x2000  // 0x2000-0x2FFF: map lower
#define P8_FLAGS        0x3000  // 0x3000-0x307F: sprite flags (128 bytes)
#define P8_MUSIC        0x3100  // 0x3100-0x31FF: music patterns
#define P8_SFX          0x3200  // 0x3200-0x42FF: sfx data
#define P8_DRAWSTATE    0x5F00  // 0x5F00-0x5FFF: draw state
#define P8_SCREEN       0x6000  // 0x6000-0x7FFF: screen buffer

static uint8_t *p8_mem;
static tlsf_t p8_tlsf;

// ============================================================
// Draw state
// ============================================================

static int p8_draw_color = 6;
static int p8_cursor_x = 0;
static int p8_cursor_y = 0;
static int p8_camera_x = 0;
static int p8_camera_y = 0;
static int p8_clip_x = 0;
static int p8_clip_y = 0;
static int p8_clip_w = 128;
static int p8_clip_h = 128;

// Draw palette: maps PICO-8 color index to actual color drawn
static uint8_t p8_draw_pal[16];
// Display palette: maps framebuffer color to display color (applied at flip)
static uint8_t p8_display_pal[16];
// Transparency flags per color (bit = transparent)
static uint16_t p8_palt_mask = 0x0001; // color 0 transparent by default
// Fill pattern
static uint16_t p8_fill_pattern = 0;
static bool p8_fill_transparent = false;

// When true, flip() is lightweight (game loop handles timing/input)
static bool p8_gameloop_mode = false;

// Time tracking
static absolute_time_t p8_start_time;

// CPU usage tracking: fraction of frame time used by game logic (0.0-1.0+)
static float p8_cpu_usage = 0.0f;

// RNG state (simple xorshift32)
static uint32_t p8_rng_state = 0x12345678;

// Last printed string width (for stat(56))
static int p8_last_print_w = 0;

// Target FPS (30 or 60, set by cart loader)
static int p8_target_fps = 30;

// Cartdata
static bool p8_cartdata_open = false;
static char p8_cartdata_id[64];
static float p8_cartdata[64]; // using float since LUA_32BITS=1

// ============================================================
// Internal helpers
// ============================================================

static inline int p8_clamp(int v, int lo, int hi) {
    if (v < lo) return lo;
    if (v > hi) return hi;
    return v;
}

// Apply draw palette and check transparency. Returns -1 if transparent.
static inline int p8_resolve_color(int c) {
    c = p8_draw_pal[c & 0xF];
    if (p8_palt_mask & (1 << c)) return -1;
    return c;
}

// Fill-pattern bit for (x,y). PICO-8 reads the 16-bit pattern MSB-first,
// left-to-right, top-to-bottom: bit 15 = (0,0), bit 0 = (3,3).
static inline bool p8_fill_bit(int x, int y) {
    int bit = 15 - ((y & 3) * 4 + (x & 3));
    return (p8_fill_pattern >> bit) & 1;
}

// Check if fill pattern makes pixel transparent at (x,y) (transparent-fill mode).
static inline bool p8_fill_check(int x, int y) {
    if (p8_fill_pattern == 0) return false;
    return p8_fill_bit(x, y) && p8_fill_transparent;
}

// Resolve the fill color at (x,y) for a (possibly two-nibble) draw color c:
// low nibble = primary (where the pattern bit is 0), high nibble = secondary
// (where the pattern bit is 1). Returns the palette-resolved color, or -1 if
// the pixel is transparent (pattern bit set with fillp transparency enabled).
static inline int p8_fill_resolve(int x, int y, int c) {
    if (p8_fill_pattern == 0) return p8_draw_pal[c & 0xF];
    if (p8_fill_bit(x, y)) {
        if (p8_fill_transparent) return -1;
        return p8_draw_pal[(c >> 4) & 0xF];   // secondary color
    }
    return p8_draw_pal[c & 0xF];              // primary color
}

// Draw a single pixel with camera offset, clipping, palette, fill pattern
static inline void p8_pixel(int x, int y, int c) {
    x -= p8_camera_x;
    y -= p8_camera_y;
    if (x < p8_clip_x || x >= p8_clip_x + p8_clip_w) return;
    if (y < p8_clip_y || y >= p8_clip_y + p8_clip_h) return;
    if (p8_fill_check(x, y)) return;
    c = p8_draw_pal[c & 0xF];
    gfx_pset(x, y, c);
}

/* Spritesheet-source base: PICO-8 0.2.x lets carts repoint where spr/sspr/tline
 * read sprite pixels, via the high byte at 0x5f54 (value << 8). Default 0 →
 * 0x0000 (the normal sheet). Masked to the 64KB address space. */
static inline uint8_t p8_gfx_src_byte(int addr) {
    return p8_mem[((((int)p8_mem[0x5f54]) << 8) + addr) & 0xFFFF];
}

/* Draw-target redirect: PICO-8 0.2.x lets carts repoint where draw ops write,
 * via the high byte at 0x5f55 (value << 8) — used for offscreen rendering.
 * The screen is aliased into p8_mem at 0x6000 and every primitive writes
 * through the gfx framebuffer pointer, so a redirect is just repointing it.
 * Clamped so the 8KB framebuffer stays inside the 64KB pool (max base 0xe000;
 * a value of 0 keeps drawing to the screen, matching default behaviour). */
static void p8_apply_draw_target(void) {
    int base = (int)p8_mem[0x5f55] << 8;
    if (base == 0 || base > P8_MEM_SIZE - 0x2000) base = P8_SCREEN;
    gfx_set_fb(p8_mem + base);
}

/* P8SCII `\^@` command (gfx.c): poke `len` bytes into PICO-8 memory at `addr`, then
 * re-sync the cached draw-state for any hardware register the write covered. wili8c
 * keeps palette/clip/camera in C state (not p8_mem), and poke() only special-cases
 * 0x5f55, so carts that set the whole draw state via \^@ (e.g. hotel_for_sale-4 pokes
 * its title bitmap to 0x6000 and its palette to 0x5f10) need this sync. */
void p8_print_poke(int addr, const unsigned char *data, int len) {
    for (int i = 0; i < len; i++) {
        int a = addr + i;
        if (a >= 0 && a < P8_MEM_SIZE) p8_mem[a] = data[i];
    }
    int end = addr + len;
    if (addr < 0x5f10 && end > 0x5f00)              /* draw palette 0x5f00-0x5f0f */
        for (int a = 0x5f00; a <= 0x5f0f; a++)
            if (a >= addr && a < end) p8_draw_pal[a - 0x5f00] = p8_mem[a] & 0xF;
    if (addr < 0x5f20 && end > 0x5f10)              /* display palette (secret 128-143 -> 16-31) */
        for (int a = 0x5f10; a <= 0x5f1f; a++)
            if (a >= addr && a < end) {
                int v = p8_mem[a];
                p8_display_pal[a - 0x5f10] = (v >= 128 && v <= 143) ? (uint8_t)(v - 112) : (uint8_t)(v & 0xF);
            }
    if (addr <= 0x5f23 && end > 0x5f20) {           /* clip rect (x0,y0,x1,y1) */
        int x0 = p8_mem[0x5f20], y0 = p8_mem[0x5f21], x1 = p8_mem[0x5f22], y1 = p8_mem[0x5f23];
        p8_clip_x = x0; p8_clip_y = y0;
        p8_clip_w = (x1 > x0) ? (x1 - x0) : 0;
        p8_clip_h = (y1 > y0) ? (y1 - y0) : 0;
    }
    if (addr <= 0x5f2b && end > 0x5f28) {           /* camera (signed 16-bit x,y) */
        p8_camera_x = (int16_t)(p8_mem[0x5f28] | (p8_mem[0x5f29] << 8));
        p8_camera_y = (int16_t)(p8_mem[0x5f2a] | (p8_mem[0x5f2b] << 8));
    }
    if (0x5f55 >= addr && 0x5f55 < end) p8_apply_draw_target();
}

/* Byte-fill horizontal span helper.
 *   x0, x1: screen-space x range (caller has applied camera). Will be clipped.
 *   y:      screen-space row (caller has applied camera). Skipped if outside clip.
 *   col:    palette-resolved color (caller has done p8_draw_pal[]).
 *   c[xy][01]: cached clip bounds (caller hoisted once outside any loop).
 * Honors p8_fill_pattern via per-pixel check; otherwise byte-fills the
 * interior and RMW's the edge nibbles. */
static inline void p8_hspan_clipped(int x0, int x1, int y, int col,
                                    int cx0, int cx1, int cy0, int cy1) {
    if (y < cy0 || y >= cy1) return;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < cx0) x0 = cx0;
    if (x1 >= cx1) x1 = cx1 - 1;
    if (x0 > x1) return;
    uint8_t *fb = gfx_get_fb();
    const int stride = GFX_WIDTH / 2;
    uint8_t *row = fb + y * stride;
    if (p8_fill_pattern != 0) {
        for (int x = x0; x <= x1; x++) {
            if (!p8_fill_check(x, y)) {
                int idx = x >> 1;
                if (x & 1) row[idx] = (uint8_t)((row[idx] & 0x0F) | (col << 4));
                else       row[idx] = (uint8_t)((row[idx] & 0xF0) | col);
            }
        }
        return;
    }
    uint8_t pair = (uint8_t)((col << 4) | col);
    uint8_t low  = (uint8_t)col;
    uint8_t high = (uint8_t)(col << 4);
    int b0 = x0 >> 1, b1 = x1 >> 1;
    if (x0 & 1) { row[b0] = (uint8_t)((row[b0] & 0x0F) | high); b0++; }
    if ((x1 & 1) == 0 && b1 >= b0) { row[b1] = (uint8_t)((row[b1] & 0xF0) | low); b1--; }
    if (b1 >= b0) memset(row + b0, pair, (size_t)(b1 - b0 + 1));
}

// Horizontal line with clipping/camera/palette
static void p8_hline(int x0, int x1, int y, int c) {
    y -= p8_camera_y;
    if (y < p8_clip_y || y >= p8_clip_y + p8_clip_h) return;
    x0 -= p8_camera_x;
    x1 -= p8_camera_x;
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (x0 < p8_clip_x) x0 = p8_clip_x;
    if (x1 >= p8_clip_x + p8_clip_w) x1 = p8_clip_x + p8_clip_w - 1;
    c = p8_draw_pal[c & 0xF];
    for (int x = x0; x <= x1; x++) {
        if (!p8_fill_check(x, y))
            gfx_pset(x, y, c);
    }
}

// ============================================================
// Phase 1: Core globals
// ============================================================

// --- Graphics ---

static int p8_cls(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_CLS);
#endif
    int c = (int)luaL_optinteger(L, 1, 0);
    gfx_cls(c & 0xF);
    p8_cursor_x = 0;
    p8_cursor_y = 0;
    // In REPL mode, also clear the console so it doesn't overwrite the cls color
    if (!p8_gameloop_mode) {
        p8_console_clear();
        p8_console_set_bg(c & 0xF);
    }
    return 0;
}

static int p8_pset(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_PSET);
#endif
    int x = (int)p8_num(L, 1);
    int y = (int)p8_num(L, 2);
    int c = lua_isnoneornil(L, 3) ? p8_draw_color : (int)p8_num(L, 3);
    if (!lua_isnoneornil(L, 3)) p8_draw_color = c & 0xF;

    /* Camera + clip + palette inline; direct nibble RMW; skip gfx_pset chain. */
    x -= p8_camera_x;
    y -= p8_camera_y;
    int cx0 = p8_clip_x, cy0 = p8_clip_y;
    int cx1 = p8_clip_x + p8_clip_w, cy1 = p8_clip_y + p8_clip_h;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > GFX_WIDTH)  cx1 = GFX_WIDTH;
    if (cy1 > GFX_HEIGHT) cy1 = GFX_HEIGHT;
    if (x < cx0 || x >= cx1 || y < cy0 || y >= cy1) return 0;
    if (p8_fill_check(x, y)) return 0;
    int col = p8_draw_pal[c & 0xF];
    uint8_t *fb = gfx_get_fb();
    int idx = y * (GFX_WIDTH / 2) + (x >> 1);
    if (x & 1) fb[idx] = (uint8_t)((fb[idx] & 0x0F) | (col << 4));
    else       fb[idx] = (uint8_t)((fb[idx] & 0xF0) | col);
    return 0;
}

static int p8_pget(lua_State *L) {
    int x = (int)p8_num(L, 1) - p8_camera_x;
    int y = (int)p8_num(L, 2) - p8_camera_y;
    lua_pushinteger(L, gfx_pget(x, y));
    return 1;
}

int p8_print(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_PRINT);
#endif
    const char *str = luaL_tolstring(L, 1, NULL);
    lua_pop(L, 1); // pop the tolstring result
    if (!str) str = "";

    int x, y, c;
    if (lua_gettop(L) >= 3) {
        x = (int)p8_num(L, 2);
        y = (int)p8_num(L, 3);
        c = lua_isnoneornil(L, 4) ? p8_draw_color : (int)p8_num(L, 4);
    } else {
        x = p8_cursor_x;
        y = p8_cursor_y;
        c = lua_isnoneornil(L, 2) ? p8_draw_color : (int)p8_num(L, 2);
    }

    if (!lua_isnoneornil(L, 4) || (lua_gettop(L) < 3 && !lua_isnoneornil(L, 2)))
        p8_draw_color = c & 0xF;

    int draw_x = x - p8_camera_x;
    int draw_y = y - p8_camera_y;
    int tw = gfx_text_width(str, 4);
    gfx_print(str, draw_x, draw_y, p8_draw_pal[c & 0xF]);
    p8_cursor_x = x;
    p8_cursor_y = y + 6;
    p8_last_print_w = tw;
    lua_pushinteger(L, draw_x + tw);
    return 1;
}

static int p8_color(lua_State *L) {
    int c = (int)luaL_optinteger(L, 1, 6);
    p8_draw_color = c & 0xF;
    return 0;
}

static int p8_cursor(lua_State *L) {
    p8_cursor_x = (int)luaL_optnumber(L, 1, 0);
    p8_cursor_y = (int)luaL_optnumber(L, 2, 0);
    if (!lua_isnoneornil(L, 3))
        p8_draw_color = (int)p8_num(L, 3) & 0xF;
    return 0;
}

static int p8_camera(lua_State *L) {
    p8_camera_x = (int)luaL_optnumber(L, 1, 0);
    p8_camera_y = (int)luaL_optnumber(L, 2, 0);
    /* Sync to memory-mapped draw state so peek2(0x5f28/0x5f2a) works */
    int16_t cx = (int16_t)p8_camera_x;
    int16_t cy = (int16_t)p8_camera_y;
    p8_mem[0x5f28] = (uint8_t)(cx & 0xFF);
    p8_mem[0x5f29] = (uint8_t)((cx >> 8) & 0xFF);
    p8_mem[0x5f2a] = (uint8_t)(cy & 0xFF);
    p8_mem[0x5f2b] = (uint8_t)((cy >> 8) & 0xFF);
    return 0;
}

static int p8_clip(lua_State *L) {
    if (lua_gettop(L) == 0) {
        p8_clip_x = 0;
        p8_clip_y = 0;
        p8_clip_w = 128;
        p8_clip_h = 128;
    } else {
        int x = (int)p8_num(L, 1);
        int y = (int)p8_num(L, 2);
        int w = (int)p8_num(L, 3);
        int h = (int)p8_num(L, 4);
        int clip_prev = lua_toboolean(L, 5);
        if (clip_prev) {
            // Intersect with current clip
            int nx = x > p8_clip_x ? x : p8_clip_x;
            int ny = y > p8_clip_y ? y : p8_clip_y;
            int nx2 = (x + w) < (p8_clip_x + p8_clip_w) ? (x + w) : (p8_clip_x + p8_clip_w);
            int ny2 = (y + h) < (p8_clip_y + p8_clip_h) ? (y + h) : (p8_clip_y + p8_clip_h);
            p8_clip_x = nx;
            p8_clip_y = ny;
            p8_clip_w = nx2 - nx > 0 ? nx2 - nx : 0;
            p8_clip_h = ny2 - ny > 0 ? ny2 - ny : 0;
        } else {
            p8_clip_x = x;
            p8_clip_y = y;
            p8_clip_w = w;
            p8_clip_h = h;
        }
    }
    return 0;
}

static int p8_line(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_LINE);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    int c = lua_isnoneornil(L, 5) ? p8_draw_color : (int)p8_num(L, 5);
    if (!lua_isnoneornil(L, 5)) p8_draw_color = c & 0xF;

    /* Hoist camera, palette LUT, and clip bounds out of the loop. */
    x0 -= p8_camera_x; x1 -= p8_camera_x;
    y0 -= p8_camera_y; y1 -= p8_camera_y;

    int cx0 = p8_clip_x;                  if (cx0 < 0) cx0 = 0;
    int cx1 = p8_clip_x + p8_clip_w;      if (cx1 > GFX_WIDTH)  cx1 = GFX_WIDTH;
    int cy0 = p8_clip_y;                  if (cy0 < 0) cy0 = 0;
    int cy1 = p8_clip_y + p8_clip_h;      if (cy1 > GFX_HEIGHT) cy1 = GFX_HEIGHT;

    int col = p8_draw_pal[c & 0xF];

    /* Vertical fast path: cast.p8's raycaster columns are 100% of this case. */
    if (x0 == x1) {
#ifdef WILI8C_PROFILE
        int pixel_count_kind = 0;
#endif
        if (x0 < cx0 || x0 >= cx1) {
#ifdef WILI8C_PROFILE
            wp_inc_line_kind(WP_LINE_VERTICAL, 0);
#endif
            return 0;
        }
        if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
        if (y0 < cy0) y0 = cy0;
        if (y1 >= cy1) y1 = cy1 - 1;
        if (y0 > y1) {
#ifdef WILI8C_PROFILE
            wp_inc_line_kind(WP_LINE_VERTICAL, 0);
#endif
            return 0;
        }
#ifdef WILI8C_PROFILE
        pixel_count_kind = y1 - y0 + 1;
        wp_inc_line_kind(WP_LINE_VERTICAL, pixel_count_kind);
#endif
        uint8_t *fb = gfx_get_fb();
        const int stride = GFX_WIDTH / 2;
        uint8_t *p = fb + y0 * stride + (x0 >> 1);
        if (p8_fill_pattern != 0) {
            /* Pattern path: per-pixel check, but with hoisted state. */
            for (int y = y0; y <= y1; y++) {
                if (!p8_fill_check(x0, y)) {
                    if (x0 & 1) *p = (uint8_t)((*p & 0x0F) | (col << 4));
                    else        *p = (uint8_t)((*p & 0xF0) | col);
                }
                p += stride;
            }
        } else if (x0 & 1) {
            uint8_t shifted = (uint8_t)(col << 4);
            for (int y = y0; y <= y1; y++) { *p = (uint8_t)((*p & 0x0F) | shifted); p += stride; }
        } else {
            uint8_t val = (uint8_t)col;
            for (int y = y0; y <= y1; y++) { *p = (uint8_t)((*p & 0xF0) | val); p += stride; }
        }
        return 0;
    }

    /* Horizontal fast path. */
    if (y0 == y1) {
        if (y0 < cy0 || y0 >= cy1) {
#ifdef WILI8C_PROFILE
            wp_inc_line_kind(WP_LINE_HORIZONTAL, 0);
#endif
            return 0;
        }
        if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
        if (x0 < cx0) x0 = cx0;
        if (x1 >= cx1) x1 = cx1 - 1;
        if (x0 > x1) {
#ifdef WILI8C_PROFILE
            wp_inc_line_kind(WP_LINE_HORIZONTAL, 0);
#endif
            return 0;
        }
#ifdef WILI8C_PROFILE
        wp_inc_line_kind(WP_LINE_HORIZONTAL, x1 - x0 + 1);
#endif
        uint8_t *fb = gfx_get_fb();
        const int stride = GFX_WIDTH / 2;
        uint8_t *row = fb + y0 * stride;
        if (p8_fill_pattern != 0) {
            for (int x = x0; x <= x1; x++) {
                if (!p8_fill_check(x, y0)) {
                    int idx = x >> 1;
                    if (x & 1) row[idx] = (uint8_t)((row[idx] & 0x0F) | (col << 4));
                    else       row[idx] = (uint8_t)((row[idx] & 0xF0) | col);
                }
            }
        } else {
            uint8_t pair = (uint8_t)((col << 4) | col);
            uint8_t low  = (uint8_t)col;
            uint8_t high = (uint8_t)(col << 4);
            int b0 = x0 >> 1, b1 = x1 >> 1;
            if (x0 & 1) { row[b0] = (uint8_t)((row[b0] & 0x0F) | high); b0++; }
            if ((x1 & 1) == 0 && b1 >= b0) { row[b1] = (uint8_t)((row[b1] & 0xF0) | low); b1--; }
            if (b1 >= b0) memset(row + b0, pair, (size_t)(b1 - b0 + 1));
        }
        return 0;
    }

    /* General Bresenham, but with hoisted state and a single-pixel write
     * inlined when in-bounds. Pattern check stays per-pixel. */
#ifdef WILI8C_PROFILE
    /* Approximate pixel count = max(|dx|,|dy|) + 1 for tracking. */
    {
        int adx = x1 > x0 ? x1 - x0 : x0 - x1;
        int ady = y1 > y0 ? y1 - y0 : y0 - y1;
        wp_inc_line_kind(WP_LINE_GENERAL, (adx > ady ? adx : ady) + 1);
    }
#endif
    uint8_t *fb = gfx_get_fb();
    const int stride = GFX_WIDTH / 2;
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;
    int err = dx - dy;
    int x = x0, y = y0;
    for (;;) {
        if (x >= cx0 && x < cx1 && y >= cy0 && y < cy1 &&
            !p8_fill_check(x, y)) {
            int idx = y * stride + (x >> 1);
            if (x & 1) fb[idx] = (uint8_t)((fb[idx] & 0x0F) | (col << 4));
            else       fb[idx] = (uint8_t)((fb[idx] & 0xF0) | col);
        }
        if (x == x1 && y == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
    }
    return 0;
}

static int p8_rect(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_RECT);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    int c = lua_isnoneornil(L, 5) ? p8_draw_color : (int)p8_num(L, 5);
    if (!lua_isnoneornil(L, 5)) p8_draw_color = c & 0xF;
    // Top and bottom
    p8_hline(x0, x1, y0, c);
    p8_hline(x0, x1, y1, c);
    // Left and right
    for (int y = y0 + 1; y < y1; y++) {
        p8_pixel(x0, y, c);
        p8_pixel(x1, y, c);
    }
    return 0;
}

static int p8_rectfill(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_RECTFILL);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    int c = lua_isnoneornil(L, 5) ? p8_draw_color : (int)p8_num(L, 5);
    if (!lua_isnoneornil(L, 5)) p8_draw_color = c & 0xF;

    /* Normalize corner order, apply camera, then intersect with clip + screen. */
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    x0 -= p8_camera_x; x1 -= p8_camera_x;
    y0 -= p8_camera_y; y1 -= p8_camera_y;

    int cx0 = p8_clip_x;                  if (cx0 < 0) cx0 = 0;
    int cx1 = p8_clip_x + p8_clip_w;      if (cx1 > GFX_WIDTH)  cx1 = GFX_WIDTH;
    int cy0 = p8_clip_y;                  if (cy0 < 0) cy0 = 0;
    int cy1 = p8_clip_y + p8_clip_h;      if (cy1 > GFX_HEIGHT) cy1 = GFX_HEIGHT;

    if (x0 < cx0) x0 = cx0;
    if (y0 < cy0) y0 = cy0;
    if (x1 >= cx1) x1 = cx1 - 1;
    if (y1 >= cy1) y1 = cy1 - 1;
    if (x0 > x1 || y0 > y1) return 0;

    int col = p8_draw_pal[c & 0xF];

    /* Fill-pattern fallback: per-pixel path so two-color patterns render.
     * c may carry a secondary color in its high nibble (e.g. rectfill(...,0x76)). */
    if (p8_fill_pattern != 0) {
        for (int y = y0; y <= y1; y++)
            for (int x = x0; x <= x1; x++) {
                int fc = p8_fill_resolve(x, y, c);
                if (fc >= 0) gfx_pset(x, y, fc);
            }
        return 0;
    }

    /* Fast path: bypass per-pixel RMW. The 4-bit framebuffer is two pixels per
     * byte (low nibble = even x, high nibble = odd x). Within each row we
     * RMW the left edge if x0 is odd, memset the byte-aligned interior, then
     * RMW the right edge if x1 is even. Full-screen calls collapse to a
     * single memset of the entire buffer. */
    uint8_t *fb     = gfx_get_fb();
    const int stride = GFX_WIDTH / 2;
    uint8_t pair    = (uint8_t)((col << 4) | col);
    uint8_t low     = (uint8_t)col;            /* even x: low nibble */
    uint8_t high    = (uint8_t)(col << 4);     /* odd  x: high nibble */

    /* Full-screen special case: one big memset instead of per-row loop. */
    if (x0 == 0 && y0 == 0 && x1 == GFX_WIDTH - 1 && y1 == GFX_HEIGHT - 1) {
        memset(fb, pair, (size_t)(stride * GFX_HEIGHT));
        return 0;
    }

    int xb0 = x0 >> 1;                         /* first byte index in the row */
    int xb1 = x1 >> 1;                         /* last  byte index in the row */
    bool left_partial  = (x0 & 1) != 0;        /* x0 odd:  only high nibble of xb0 */
    bool right_partial = (x1 & 1) == 0;        /* x1 even: only low nibble of xb1 */

    for (int y = y0; y <= y1; y++) {
        uint8_t *row = fb + y * stride;
        int b0 = xb0, b1 = xb1;
        if (left_partial) {
            row[b0] = (uint8_t)((row[b0] & 0x0F) | high);
            b0++;
        }
        if (right_partial && b1 >= b0) {
            row[b1] = (uint8_t)((row[b1] & 0xF0) | low);
            b1--;
        }
        if (b1 >= b0)
            memset(row + b0, pair, (size_t)(b1 - b0 + 1));
    }
    return 0;
}

static int p8_circ(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_CIRC);
#endif
    int cx = (int)p8_num(L, 1);
    int cy = (int)p8_num(L, 2);
    int r = (int)luaL_optnumber(L, 3, 4);
    int c = lua_isnoneornil(L, 4) ? p8_draw_color : (int)p8_num(L, 4);
    if (!lua_isnoneornil(L, 4)) p8_draw_color = c & 0xF;
    if (r < 0) return 0;
    int x = r, y = 0, d = 1 - r;
    while (x >= y) {
        p8_pixel(cx+x, cy+y, c); p8_pixel(cx-x, cy+y, c);
        p8_pixel(cx+x, cy-y, c); p8_pixel(cx-x, cy-y, c);
        p8_pixel(cx+y, cy+x, c); p8_pixel(cx-y, cy+x, c);
        p8_pixel(cx+y, cy-x, c); p8_pixel(cx-y, cy-x, c);
        y++;
        if (d < 0) d += 2*y + 1;
        else { x--; d += 2*(y - x) + 1; }
    }
    return 0;
}

static int p8_circfill(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_CIRCFILL);
#endif
    int cx = (int)p8_num(L, 1);
    int cy = (int)p8_num(L, 2);
    int r  = (int)luaL_optnumber(L, 3, 4);
    int c  = lua_isnoneornil(L, 4) ? p8_draw_color : (int)p8_num(L, 4);
    if (!lua_isnoneornil(L, 4)) p8_draw_color = c & 0xF;
    if (r < 0) return 0;

    /* PICO-8 0.2.x inverted fill: with (peek(0x5f34)&2) and the color carrying
     * the enable (0x1000) + invert (0x0800) bits, the fill is complemented —
     * pixels OUTSIDE the circle (within clip) are drawn instead of inside.
     * Carts use this to mask a circular region (e.g. a snow globe). */
    bool inverted = (p8_mem[0x5f34] & 0x2) && (c & 0x1000) && (c & 0x0800);

    /* Hoist camera + palette + clip out of the per-row Bresenham loop. */
    cx -= p8_camera_x;
    cy -= p8_camera_y;
    int cx0 = p8_clip_x, cy0 = p8_clip_y;
    int cx1 = p8_clip_x + p8_clip_w, cy1 = p8_clip_y + p8_clip_h;
    if (cx0 < 0) cx0 = 0;
    if (cy0 < 0) cy0 = 0;
    if (cx1 > GFX_WIDTH)  cx1 = GFX_WIDTH;
    if (cy1 > GFX_HEIGHT) cy1 = GFX_HEIGHT;
    int col = p8_draw_pal[c & 0xF];

    if (inverted) {
        uint8_t *fb = gfx_get_fb();
        long long r2 = (long long)r * r;
        for (int py = cy0; py < cy1; py++) {
            long long dy = py - cy;
            long long dy2 = dy * dy;
            for (int px = cx0; px < cx1; px++) {
                long long dx = px - cx;
                if (dx * dx + dy2 <= r2) continue;   /* inside circle → keep */
                if (p8_fill_check(px, py)) continue;
                int idx = py * (GFX_WIDTH / 2) + (px >> 1);
                if (px & 1) fb[idx] = (uint8_t)((fb[idx] & 0x0F) | (col << 4));
                else        fb[idx] = (uint8_t)((fb[idx] & 0xF0) | col);
            }
        }
        return 0;
    }

    if (r == 0) {
        if (cx >= cx0 && cx < cx1 && cy >= cy0 && cy < cy1 && !p8_fill_check(cx, cy)) {
            uint8_t *fb = gfx_get_fb();
            int idx = cy * (GFX_WIDTH/2) + (cx >> 1);
            if (cx & 1) fb[idx] = (uint8_t)((fb[idx] & 0x0F) | (col << 4));
            else        fb[idx] = (uint8_t)((fb[idx] & 0xF0) | col);
        }
        return 0;
    }

    int x = r, y = 0, d = 1 - r;
    while (x >= y) {
        p8_hspan_clipped(cx - x, cx + x, cy + y, col, cx0, cx1, cy0, cy1);
        if (y != 0)
            p8_hspan_clipped(cx - x, cx + x, cy - y, col, cx0, cx1, cy0, cy1);
        if (x != y) {
            p8_hspan_clipped(cx - y, cx + y, cy + x, col, cx0, cx1, cy0, cy1);
            p8_hspan_clipped(cx - y, cx + y, cy - x, col, cx0, cx1, cy0, cy1);
        }
        y++;
        if (d < 0) d += 2*y + 1;
        else { x--; d += 2*(y - x) + 1; }
    }
    return 0;
}

static int p8_oval(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_OVAL);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    int c = lua_isnoneornil(L, 5) ? p8_draw_color : (int)p8_num(L, 5);
    if (!lua_isnoneornil(L, 5)) p8_draw_color = c & 0xF;
    // Midpoint ellipse algorithm
    float cx = (x0 + x1) / 2.0f, cy = (y0 + y1) / 2.0f;
    float rx = (x1 - x0) / 2.0f, ry = (y1 - y0) / 2.0f;
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    if (rx < 0.5f && ry < 0.5f) { p8_pixel((int)cx, (int)cy, c); return 0; }
    float rx2 = rx*rx, ry2 = ry*ry;
    float x = 0, y = ry;
    float px = 0, py = 2*rx2*y;
    // Region 1
    float d1 = ry2 - rx2*ry + 0.25f*rx2;
    while (px < py) {
        p8_pixel((int)(cx+x), (int)(cy+y), c);
        p8_pixel((int)(cx-x), (int)(cy+y), c);
        p8_pixel((int)(cx+x), (int)(cy-y), c);
        p8_pixel((int)(cx-x), (int)(cy-y), c);
        x++; px += 2*ry2;
        if (d1 < 0) { d1 += ry2 + px; }
        else { y--; py -= 2*rx2; d1 += ry2 + px - py; }
    }
    // Region 2
    float d2 = ry2*(x+0.5f)*(x+0.5f) + rx2*(y-1)*(y-1) - rx2*ry2;
    while (y >= 0) {
        p8_pixel((int)(cx+x), (int)(cy+y), c);
        p8_pixel((int)(cx-x), (int)(cy+y), c);
        p8_pixel((int)(cx+x), (int)(cy-y), c);
        p8_pixel((int)(cx-x), (int)(cy-y), c);
        y--; py -= 2*rx2;
        if (d2 > 0) { d2 += rx2 - py; }
        else { x++; px += 2*ry2; d2 += rx2 - py + px; }
    }
    return 0;
}

static int p8_ovalfill(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_OVALFILL);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    int c = lua_isnoneornil(L, 5) ? p8_draw_color : (int)p8_num(L, 5);
    if (!lua_isnoneornil(L, 5)) p8_draw_color = c & 0xF;
    float cxf = (x0 + x1) / 2.0f, cyf = (y0 + y1) / 2.0f;
    float rx = (x1 - x0) / 2.0f, ry = (y1 - y0) / 2.0f;
    if (rx < 0) rx = -rx;
    if (ry < 0) ry = -ry;
    int iy0 = (int)(cyf - ry), iy1 = (int)(cyf + ry);
    for (int iy = iy0; iy <= iy1; iy++) {
        float dy = (iy - cyf) / (ry > 0 ? ry : 1);
        if (dy*dy > 1.0f) continue;
        float dx = rx * sqrtf(1.0f - dy*dy);
        int lx = (int)(cxf - dx);
        int hx = (int)(cxf + dx);
        p8_hline(lx, hx, iy, c);
    }
    return 0;
}

static int p8_flip(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_FLIP);
#endif
    (void)L;
    gfx_flip();
    if (!p8_gameloop_mode) {
        // REPL mode: flip handles timing
        sleep_ms(33);
    } else {
        // Explicit flip inside _init/_update/_draw (e.g. a blocking
        // `repeat flip() until btnp(5)` title loop): wait roughly a frame
        // so the loop doesn't spin at full speed.
        sleep_ms(16);
    }
    // PICO-8's flip() always advances input — title-screen wait loops
    // (`repeat flip() until btnp(...)`) depend on it.
    input_update();
    return 0;
}

void p8_set_gameloop_mode(bool enabled) {
    p8_gameloop_mode = enabled;
}

void p8_set_cpu_usage(float usage) {
    p8_cpu_usage = usage;
}

void p8_set_target_fps(int fps) {
    p8_target_fps = fps;
}

void p8_register_print(lua_State *L) {
    lua_register(L, "print", p8_print);
}

// --- Sprite drawing ---

static int p8_spr(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_SPR);
#endif
    int n = (int)p8_num(L, 1);
    int dx = (int)luaL_optnumber(L, 2, 0);
    int dy = (int)luaL_optnumber(L, 3, 0);
    float w = (float)luaL_optnumber(L, 4, 1);
    float h = (float)luaL_optnumber(L, 5, 1);
    int flip_x = lua_toboolean(L, 6);
    int flip_y = lua_toboolean(L, 7);

    int pw = (int)(w * 8), ph = (int)(h * 8);
    // Sprite sheet is 16 sprites wide (128px / 8px)
    int sx = (n % 16) * 8;
    int sy = (n / 16) * 8;

    for (int py = 0; py < ph; py++) {
        for (int px = 0; px < pw; px++) {
            int src_x = sx + (flip_x ? (pw - 1 - px) : px);
            int src_y = sy + (flip_y ? (ph - 1 - py) : py);
            // Read pixel from sprite sheet in virtual memory
            // Sprite sheet: 2 pixels per byte, row-major, 64 bytes per row
            if (src_x < 0 || src_x >= 128 || src_y < 0 || src_y >= 128) continue;
            int addr = (src_y * 64) + (src_x / 2);
            uint8_t byte = p8_gfx_src_byte(addr);
            int c = (src_x & 1) ? ((byte >> 4) & 0xF) : (byte & 0xF);
            // Check transparency
            if (p8_palt_mask & (1 << c)) continue;
            p8_pixel(dx + px, dy + py, c);
        }
    }
    return 0;
}

static int p8_sspr(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_SSPR);
#endif
    int sx = (int)p8_num(L, 1);
    int sy = (int)p8_num(L, 2);
    int sw = (int)p8_num(L, 3);
    int sh = (int)p8_num(L, 4);
    int dx = (int)p8_num(L, 5);
    int dy = (int)p8_num(L, 6);
    int dw = (int)luaL_optnumber(L, 7, sw);
    int dh = (int)luaL_optnumber(L, 8, sh);
    int flip_x = lua_toboolean(L, 9);
    int flip_y = lua_toboolean(L, 10);

    for (int py = 0; py < dh; py++) {
        for (int px = 0; px < dw; px++) {
            int src_x = sx + (flip_x ? (sw - 1 - px * sw / dw) : (px * sw / dw));
            int src_y = sy + (flip_y ? (sh - 1 - py * sh / dh) : (py * sh / dh));
            if (src_x < 0 || src_x >= 128 || src_y < 0 || src_y >= 128) continue;
            int addr = (src_y * 64) + (src_x / 2);
            uint8_t byte = p8_gfx_src_byte(addr);
            int c = (src_x & 1) ? ((byte >> 4) & 0xF) : (byte & 0xF);
            if (p8_palt_mask & (1 << c)) continue;
            p8_pixel(dx + px, dy + py, c);
        }
    }
    return 0;
}

// --- Map ---

/* Row-base table for mget/mset. Index 0..31 → P8_MAP_LO row (0x2000-0x2FFF),
 * index 32..63 → P8_SPRITE_HI row (0x1000-0x1FFF, shared with sprite upper).
 * Initialized once by p8_init_map_row_base(). */
static uint16_t p8_map_row_base[64];
static void p8_init_map_row_base(void) {
    for (int i = 0; i < 32; i++) p8_map_row_base[i] = (uint16_t)(P8_MAP_LO   + i * 128);
    for (int i = 32; i < 64; i++) p8_map_row_base[i] = (uint16_t)(P8_SPRITE_HI + (i - 32) * 128);
}

static int p8_mget(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_MGET);
#endif
    int cx = (int)p8_num(L, 1);
    int cy = (int)p8_num(L, 2);
    if ((unsigned)cx >= 128u || (unsigned)cy >= 64u) {
        lua_pushinteger(L, 0);
        return 1;
    }
    lua_pushinteger(L, p8_mem[p8_map_row_base[cy] + cx]);
    return 1;
}

static int p8_mset(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_MSET);
#endif
    int cx = (int)p8_num(L, 1);
    int cy = (int)p8_num(L, 2);
    int v = (int)p8_num(L, 3);
    if ((unsigned)cx >= 128u || (unsigned)cy >= 64u) return 0;
    p8_mem[p8_map_row_base[cy] + cx] = (uint8_t)v;
    return 0;
}

static int p8_map(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_MAP);
#endif
    int cx = (int)luaL_optnumber(L, 1, 0);
    int cy = (int)luaL_optnumber(L, 2, 0);
    int sx = (int)luaL_optnumber(L, 3, 0);
    int sy = (int)luaL_optnumber(L, 4, 0);
    int cw = (int)luaL_optnumber(L, 5, 128);
    int ch = (int)luaL_optnumber(L, 6, 64);
    int layer = (int)luaL_optnumber(L, 7, 0);

    for (int ty = 0; ty < ch; ty++) {
        for (int tx = 0; tx < cw; tx++) {
            int mcx = cx + tx, mcy = cy + ty;
            if (mcx < 0 || mcx >= 128 || mcy < 0 || mcy >= 64) continue;
            int addr;
            if (mcy < 32)
                addr = P8_MAP_LO + mcy * 128 + mcx;
            else
                addr = P8_SPRITE_HI + (mcy - 32) * 128 + mcx;
            int tile = p8_mem[addr];
            if (tile == 0) continue;  // tile 0 = empty (PICO-8 convention)
            // Layer filter: if layer != 0, check sprite flags
            if (layer != 0) {
                uint8_t flags = p8_mem[P8_FLAGS + tile];
                if (!(flags & layer)) continue;
            }
            // Draw the sprite at tile position
            int draw_x = sx + tx * 8;
            int draw_y = sy + ty * 8;
            int spr_sx = (tile % 16) * 8;
            int spr_sy = (tile / 16) * 8;
            for (int py = 0; py < 8; py++) {
                for (int px = 0; px < 8; px++) {
                    int src_x = spr_sx + px;
                    int src_y = spr_sy + py;
                    int a = (src_y * 64) + (src_x / 2);
                    uint8_t byte = p8_mem[a];
                    int c = (src_x & 1) ? ((byte >> 4) & 0xF) : (byte & 0xF);
                    if (p8_palt_mask & (1 << c)) continue;
                    p8_pixel(draw_x + px, draw_y + py, c);
                }
            }
        }
    }
    return 0;
}

// --- Input ---

static int p8_btn(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_BTN);
#endif
    if (lua_isnoneornil(L, 1)) {
        // Return bitmask of all buttons for player 0
        int mask = 0;
        for (int i = 0; i < 6; i++)
            if (input_btn(i, 0)) mask |= (1 << i);
        lua_pushinteger(L, mask);
        return 1;
    }
    int i = (int)p8_num(L, 1);
    int p = (int)luaL_optnumber(L, 2, 0);
    lua_pushboolean(L, input_btn(i, p));
    return 1;
}

static int p8_btnp(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_BTNP);
#endif
    if (lua_isnoneornil(L, 1)) {
        int mask = 0;
        for (int i = 0; i < 6; i++)
            if (input_btnp(i, 0)) mask |= (1 << i);
        lua_pushinteger(L, mask);
        return 1;
    }
    int i = (int)p8_num(L, 1);
    int p = (int)luaL_optnumber(L, 2, 0);
    lua_pushboolean(L, input_btnp(i, p));
    return 1;
}

// --- Math (PICO-8 conventions) ---

static int p8_flr(lua_State *L) {
    lua_pushnumber(L, floorf((float)p8_num(L, 1)));
    return 1;
}

static int p8_ceil(lua_State *L) {
    lua_pushnumber(L, ceilf((float)p8_num(L, 1)));
    return 1;
}

static int p8_abs(lua_State *L) {
    lua_Number x = p8_num(L, 1);
    lua_pushnumber(L, x < 0 ? -x : x);
    return 1;
}

static int p8_max(lua_State *L) {
    lua_Number a = p8_num(L, 1);
    lua_Number b = luaL_optnumber(L, 2, 0);
    lua_pushnumber(L, a > b ? a : b);
    return 1;
}

static int p8_min(lua_State *L) {
    lua_Number a = p8_num(L, 1);
    lua_Number b = luaL_optnumber(L, 2, 0);
    lua_pushnumber(L, a < b ? a : b);
    return 1;
}

static int p8_mid(lua_State *L) {
    lua_Number x = p8_num(L, 1);
    lua_Number y = p8_num(L, 2);
    lua_Number z = p8_num(L, 3);
    lua_Number result;
    if (x > y) { lua_Number t = x; x = y; y = t; }
    // now x <= y
    if (z < x) result = x;
    else if (z > y) result = y;
    else result = z;
    lua_pushnumber(L, result);
    return 1;
}

// PICO-8 sin: sin(0.25) = -1, uses 0-1 turns
static int p8_sin(lua_State *L) {
    float x = (float)p8_num(L, 1);
    lua_pushnumber(L, -sinf(x * 2.0f * (float)M_PI));
    return 1;
}

// PICO-8 cos: cos(0) = 1, uses 0-1 turns
static int p8_cos(lua_State *L) {
    float x = (float)p8_num(L, 1);
    lua_pushnumber(L, cosf(x * 2.0f * (float)M_PI));
    return 1;
}

// PICO-8 atan2: returns 0-1 turns
static int p8_atan2(lua_State *L) {
    float dx = (float)p8_num(L, 1);
    float dy = (float)p8_num(L, 2);
    // PICO-8 atan2 takes (dx,dy) and returns 0-1
    // PICO-8 convention: atan2(1,0)=0.25, atan2(0,-1)=0.25 (up)
    // Standard atan2(y,x) but PICO-8 inverts y
    float a = atan2f(-dy, dx) / (2.0f * (float)M_PI);
    if (a < 0) a += 1.0f;
    lua_pushnumber(L, a);
    return 1;
}

static int p8_sqrt(lua_State *L) {
    lua_pushnumber(L, sqrtf((float)p8_num(L, 1)));
    return 1;
}

static int p8_sgn(lua_State *L) {
    lua_Number x = p8_num(L, 1);
    lua_pushnumber(L, x < 0 ? -1 : 1); // sgn(0) = 1 in PICO-8
    return 1;
}

static uint32_t p8_rng_next(void) {
    uint32_t x = p8_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    p8_rng_state = x;
    return x;
}

static int p8_rnd(lua_State *L) {
    if (lua_istable(L, 1)) {
        // Pick random element from table
        lua_Integer len = luaL_len(L, 1);
        if (len <= 0) { lua_pushnil(L); return 1; }
        int idx = (int)(p8_rng_next() % (uint32_t)len) + 1;
        lua_rawgeti(L, 1, idx);
        return 1;
    }
    float x = lua_isnoneornil(L, 1) ? 1.0f : (float)p8_num(L, 1);
    float r = (float)(p8_rng_next() & 0xFFFF) / 65536.0;
    lua_pushnumber(L, r * x);
    return 1;
}

static int p8_srand(lua_State *L) {
    uint32_t s = (uint32_t)p8_num(L, 1);
    if (s == 0) s = 1;
    p8_rng_state = s;
    return 0;
}

// --- Table functions ---

// add(t, v, [i]) â€” insert v into table t
static int p8_add(lua_State *L) {
    /* PICO-8: add(nil, ...) is a no-op returning nil rather than an error. */
    if (lua_type(L, 1) != LUA_TTABLE) { lua_pushnil(L); return 1; }
    int n = (int)luaL_len(L, 1);
    if (lua_isnoneornil(L, 3)) {
        // Append
        lua_pushvalue(L, 2);
        lua_rawseti(L, 1, n + 1);
    } else {
        int i = (int)luaL_checkinteger(L, 3);
        // Shift elements up
        for (int j = n; j >= i; j--) {
            lua_rawgeti(L, 1, j);
            lua_rawseti(L, 1, j + 1);
        }
        lua_pushvalue(L, 2);
        lua_rawseti(L, 1, i);
    }
    lua_pushvalue(L, 2); // return the added value
    return 1;
}

// del(t, v) — delete first occurrence of v
static int p8_del(lua_State *L) {
    if (lua_type(L, 1) != LUA_TTABLE) return 0;
    int n = (int)luaL_len(L, 1);
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        if (lua_rawequal(L, -1, 2)) {
            lua_pop(L, 1);
            // Shift elements down
            for (int j = i; j < n; j++) {
                lua_rawgeti(L, 1, j + 1);
                lua_rawseti(L, 1, j);
            }
            lua_pushnil(L);
            lua_rawseti(L, 1, n);
            lua_pushvalue(L, 2); // return deleted value
            return 1;
        }
        lua_pop(L, 1);
    }
    return 0;
}

// deli(t, [i]) — delete by index
static int p8_deli(lua_State *L) {
    if (lua_type(L, 1) != LUA_TTABLE) return 0;
    int n = (int)luaL_len(L, 1);
    int i = (int)luaL_optinteger(L, 2, n);
    if (i < 1 || i > n) return 0;
    lua_rawgeti(L, 1, i); // return value
    for (int j = i; j < n; j++) {
        lua_rawgeti(L, 1, j + 1);
        lua_rawseti(L, 1, j);
    }
    lua_pushnil(L);
    lua_rawseti(L, 1, n);
    return 1;
}

// count(t, [v]) — count elements or occurrences
static int p8_count(lua_State *L) {
    if (lua_type(L, 1) != LUA_TTABLE) { lua_pushinteger(L, 0); return 1; }
    int n = (int)luaL_len(L, 1);
    if (lua_isnoneornil(L, 2)) {
        lua_pushinteger(L, n);
        return 1;
    }
    int cnt = 0;
    for (int i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        if (lua_rawequal(L, -1, 2)) cnt++;
        lua_pop(L, 1);
    }
    lua_pushinteger(L, cnt);
    return 1;
}

// all(t) â€” iterator safe for deletion during iteration
// Returns an iterator function that captures the table and an index upvalue
static int p8_all_iter(lua_State *L) {
    int i = (int)lua_tointeger(L, lua_upvalueindex(2));
    int n = (int)luaL_len(L, lua_upvalueindex(1));
    i++;
    if (i > n) return 0;
    lua_pushinteger(L, i);
    lua_replace(L, lua_upvalueindex(2)); // update index
    lua_rawgeti(L, lua_upvalueindex(1), i);
    return 1;
}

/* Empty iterator used when all() is called with a non-table (e.g. nil). */
static int p8_empty_iter(lua_State *L) { (void)L; return 0; }

static int p8_all(lua_State *L) {
    if (lua_type(L, 1) != LUA_TTABLE) {
        lua_pushcfunction(L, p8_empty_iter);
        return 1;
    }
    lua_pushvalue(L, 1);       // table as upvalue 1
    lua_pushinteger(L, 0);     // index as upvalue 2
    lua_pushcclosure(L, p8_all_iter, 2);
    return 1;
}

// foreach(t, f) — re-check length each iteration (table may be modified by callback)
static int p8_foreach(lua_State *L) {
    if (lua_type(L, 1) != LUA_TTABLE) return 0;
    if (lua_type(L, 2) != LUA_TFUNCTION) return 0;
    int i = 1;
    while (i <= (int)luaL_len(L, 1)) {
        lua_pushvalue(L, 2);
        lua_rawgeti(L, 1, i);
        lua_call(L, 1, 0);
        i++;
    }
    return 0;
}

// --- String functions ---

static int p8_sub(lua_State *L) {
    size_t len;
    const char *s = luaL_checklstring(L, 1, &len);
    int i = (int)luaL_checkinteger(L, 2);
    int j = (int)luaL_optinteger(L, 3, -1);
    // Convert PICO-8 1-based indices, negative wraps
    if (i < 0) i = (int)len + i + 1;
    if (j < 0) j = (int)len + j + 1;
    if (i < 1) i = 1;
    if (j > (int)len) j = (int)len;
    if (i > j) { lua_pushliteral(L, ""); return 1; }
    lua_pushlstring(L, s + i - 1, j - i + 1);
    return 1;
}

static int p8_chr(lua_State *L) {
    int n = (int)luaL_checkinteger(L, 1);
    char c = (char)(n & 0xFF);
    lua_pushlstring(L, &c, 1);
    return 1;
}

static int p8_ord(lua_State *L) {
    size_t len;
    const char *s;
    /* PICO-8: ord(nil) returns nil rather than erroring */
    if (lua_isnoneornil(L, 1)) {
        lua_pushnil(L);
        return 1;
    }
    s = luaL_checklstring(L, 1, &len);
    int i = (int)luaL_optinteger(L, 2, 1);
    int n = (int)luaL_optinteger(L, 3, 1);
    if (i < 1) i = 1;
    /* Bulk ord (carts decode KB-sized data strings with one call) pushes n
     * values — without luaL_checkstack that overflows the Lua stack and
     * corrupts memory (advent2025 crash). */
    if (n > (int)len - (i - 1)) n = (int)len - (i - 1);
    if (n <= 0) return 0;
    luaL_checkstack(L, n, "ord");
    int count = 0;
    for (int k = 0; k < n; k++) {
        int idx = i + k - 1;
        if (idx < 0 || idx >= (int)len) break;
        lua_pushinteger(L, (unsigned char)s[idx]);
        count++;
    }
    return count;
}

static int p8_tostr(lua_State *L) {
    if (lua_isnoneornil(L, 1)) {
        lua_pushliteral(L, "[nil]");
        return 1;
    }
    /* PICO-8 legacy: tostr(v, true) means hex format */
    int flags;
    if (lua_isboolean(L, 2)) flags = lua_toboolean(L, 2) ? 0x1 : 0;
    else flags = (int)luaL_optinteger(L, 2, 0);
    if (lua_isboolean(L, 1)) {
        lua_pushstring(L, lua_toboolean(L, 1) ? "true" : "false");
        return 1;
    }
    if (lua_isnumber(L, 1)) {
        lua_Number v = lua_tonumber(L, 1);
        char buf[32];
        if (flags & 0x1) {
            // Hex format
            int iv = (int)v;
            snprintf(buf, sizeof(buf), "0x%04x", (unsigned)(iv & 0xFFFF));
        } else {
            snprintf(buf, sizeof(buf), "%g", (double)v);
        }
        lua_pushstring(L, buf);
        return 1;
    }
    // Default: use Lua's tostring
    luaL_tolstring(L, 1, NULL);
    return 1;
}

static int p8_tonum(lua_State *L) {
    /* Only pass through values that are *already* the number type. NOT
     * lua_isnumber(), which is also true for numeric STRINGS ("1", "0.25")
     * — lua_pushvalue would then return the string verbatim, so tonum("1")
     * yields the string "1" instead of the number 1. Real PICO-8 always
     * returns a number; a string result breaks comparisons like tonum(x)>0.5
     * (no string->number coercion in comparisons) — mouse_required-1. */
    if (lua_type(L, 1) == LUA_TNUMBER) {
        lua_pushvalue(L, 1);
        return 1;
    }
    /* PICO-8 0.2.2+: tonum(true)=1, tonum(false)=0 */
    if (lua_isboolean(L, 1)) {
        lua_pushinteger(L, lua_toboolean(L, 1) ? 1 : 0);
        return 1;
    }
    const char *s = luaL_optstring(L, 1, NULL);
    if (!s) { lua_pushnil(L); return 1; }
    int flags;
    if (lua_isboolean(L, 2)) flags = lua_toboolean(L, 2) ? 0x1 : 0;
    else flags = (int)luaL_optinteger(L, 2, 0);
    char *end;
    double v;
    if (flags & 0x1) {
        v = strtol(s, &end, 16);
    } else {
        v = strtod(s, &end);
    }
    if (end == s) { lua_pushnil(L); return 1; }
    lua_pushnumber(L, (lua_Number)v);
    return 1;
}

static int p8_split(lua_State *L) {
    size_t slen;
    const char *str;
    /* PICO-8 split(nil) → empty table */
    if (lua_isnoneornil(L, 1)) {
        lua_newtable(L);
        return 1;
    }
    str = luaL_checklstring(L, 1, &slen);
    const char *sep = luaL_optstring(L, 2, ",");
    int convert = lua_isnoneornil(L, 3) ? 1 : lua_toboolean(L, 3);
    size_t seplen = strlen(sep);

    lua_newtable(L);
    int idx = 1;
    const char *p = str;
    const char *end = str + slen;

    if (seplen == 0) {
        // Split into individual characters
        for (size_t i = 0; i < slen; i++) {
            lua_pushlstring(L, str + i, 1);
            lua_rawseti(L, -2, idx++);
        }
        return 1;
    }

    while (p <= end) {
        const char *found = NULL;
        for (const char *s = p; s <= end - seplen; s++) {
            if (memcmp(s, sep, seplen) == 0) { found = s; break; }
        }
        size_t toklen = found ? (size_t)(found - p) : (size_t)(end - p);
        if (convert) {
            // Try to convert to number
            char *nend;
            double v = strtod(p, &nend);
            if (nend == p + toklen && toklen > 0) {
                lua_pushnumber(L, (lua_Number)v);
            } else {
                lua_pushlstring(L, p, toklen);
            }
        } else {
            lua_pushlstring(L, p, toklen);
        }
        lua_rawseti(L, -2, idx++);
        if (!found) break;
        p = found + seplen;
    }
    return 1;
}

// type() â€” same as Lua's type(), but registered as global
static int p8_type(lua_State *L) {
    luaL_checkany(L, 1);
    lua_pushstring(L, luaL_typename(L, 1));
    return 1;
}

// --- System ---

static int p8_time(lua_State *L) {
    (void)L;
    int64_t us = absolute_time_diff_us(p8_start_time, get_absolute_time());
    lua_pushnumber(L, (lua_Number)(us / 1000000.0));
    return 1;
}

static int p8_stat(lua_State *L) {
    /* PICO-8's stat() is lenient about its index. Carts use
     * `(obj.type.update or stat)(obj)` as a throwaway no-op when an object has
     * no update/init method — so stat() is called with a table and the result
     * discarded. A non-numeric index must not error; return 0 (matching the
     * unknown-index default below). */
    if (!lua_isnumber(L, 1)) { lua_pushinteger(L, 0); return 1; }
    int n = (int)luaL_checkinteger(L, 1);
    switch (n) {
    case 0: // Memory usage (KB)
        lua_pushnumber(L, (lua_Number)(lua_gc(L, LUA_GCCOUNT, 0)));
        break;
    case 1: // CPU usage (fraction of frame)
        lua_pushnumber(L, (lua_Number)p8_cpu_usage);
        break;
    case 4: // Clipboard (not supported on bare metal)
        lua_pushstring(L, "");
        break;
    case 5: // PICO-8 version
        lua_pushinteger(L, 42); // approximate PICO-8 0.2.5
        break;
    case 6: // Parameter string
        lua_pushstring(L, "");
        break;
    case 7: // Current framerate target
        lua_pushinteger(L, p8_target_fps);
        break;
    case 8: // Target FPS
        lua_pushinteger(L, p8_target_fps);
        break;
    // stat(16-19): SFX playing on channel 0-3
    case 16: case 17: case 18: case 19:
        lua_pushinteger(L, p8_sfx_get_current(n - 16));
        break;
    // stat(20-23): Note index on channel 0-3
    case 20: case 21: case 22: case 23:
        lua_pushinteger(L, p8_sfx_get_note(n - 20));
        break;
    case 24: // Current music pattern
        lua_pushinteger(L, p8_music_get_pattern());
        break;
    case 25: // Music pattern count
        lua_pushinteger(L, p8_music_get_count());
        break;
    case 26: // Ticks played on current music pattern
        lua_pushinteger(L, 0);
        break;
    // stat(32-36): Mouse input via USB mouse on PIO-USB host
    case 32: lua_pushinteger(L, input_mouse_x()); break;
    case 33: lua_pushinteger(L, input_mouse_y()); break;
    case 34: lua_pushinteger(L, input_mouse_buttons()); break;
    case 35: lua_pushinteger(L, 0); break; // mouse wheel X (USB mice only have Y)
    case 36: lua_pushinteger(L, input_mouse_wheel()); break;
    // stat(46-49): SFX playing on channel (alternative query)
    case 46: case 47: case 48: case 49:
        lua_pushinteger(L, p8_sfx_get_current(n - 46));
        break;
    case 56: // Width of last printed string
        lua_pushinteger(L, p8_last_print_w);
        break;
    case 57: // Height of last printed string
        lua_pushinteger(L, 6);
        break;
    case 100: // Breadcrumb / cart ID (not supported)
        lua_pushstring(L, "");
        break;
    // Devkit keyboard (not tracked). These are BOOLEAN queries — they must
    // return false, not 0: in Lua 0 is truthy, so a cart gating on
    // `if stat(28,key)` / `if stat(30)` would misfire. (baba_demake checks
    // `stat(28,23)` ["t" to return to title] every game frame; returning 0
    // made it bounce straight back to the title the instant a level started.)
    case 28: // is raw key (arg2) currently held
    case 30: // keyboard key available
        lua_pushboolean(L, 0);
        break;
    case 31: // read next typed character (none)
        lua_pushstring(L, "");
        break;
    default:
        lua_pushinteger(L, 0);
        break;
    }
    return 1;
}

static int p8_printh(lua_State *L) {
    const char *s = luaL_tolstring(L, 1, NULL);
    lua_pop(L, 1);
    if (s) printf("%s\n", s);
    return 0;
}

static int p8_stop(lua_State *L) {
    const char *msg = luaL_optstring(L, 1, NULL);
    if (msg) printf("%s\n", msg);
    return luaL_error(L, "cart stopped");
}

// sfx(n, [channel], [offset], [length])
// n=-1: stop all, n=-2: stop music channels
static int p8_sfx(lua_State *L) {
    int n = (int)p8_num(L, 1);
    if (n < 0) {
        p8_sfx_stop(n);
        return 0;
    }
    int channel = (int)luaL_optnumber(L, 2, -1);
    int offset  = (int)luaL_optnumber(L, 3, 0);
    int length  = (int)luaL_optnumber(L, 4, 0);
    p8_sfx_play(n, channel, offset, length);
    return 0;
}

// music(n, [fade_len], [channel_mask])
// n=-1: stop music
static int p8_music(lua_State *L) {
    int n = (int)p8_num(L, 1);
    int fade_len = (int)luaL_optnumber(L, 2, 0);
    int channel_mask = (int)luaL_optnumber(L, 3, 0xF);
    if (n < 0) {
        p8_music_stop();
    } else {
        p8_music_play(n, fade_len, channel_mask);
    }
    return 0;
}
// menuitem(idx, [label], [callback]) â€” store menu items for pause menu
// idx: 1-5, label: string, callback: function or nil to remove
static int p8_menuitem_refs[5] = { LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF, LUA_NOREF };
static int p8_menuitem(lua_State *L) {
    int idx = (int)luaL_checkinteger(L, 1);
    if (idx < 1 || idx > 5) return 0;
    // Free old ref
    if (p8_menuitem_refs[idx-1] != LUA_NOREF) {
        luaL_unref(L, LUA_REGISTRYINDEX, p8_menuitem_refs[idx-1]);
        p8_menuitem_refs[idx-1] = LUA_NOREF;
    }
    // Store callback if provided
    if (lua_isfunction(L, 3)) {
        lua_pushvalue(L, 3);
        p8_menuitem_refs[idx-1] = luaL_ref(L, LUA_REGISTRYINDEX);
    }
    return 0;
}

// extcmd(cmd) â€” system commands (screenshot, video, etc.)
static int p8_extcmd(lua_State *L) {
    const char *cmd = luaL_optstring(L, 1, "");
    if (strcmp(cmd, "reset") == 0) {
        // Software reset â€” same as reboot REPL command
        // Can't easily reboot from here, just print
        printf("extcmd(\"reset\"): use reboot command\n");
    }
    // screenshot, video, rec, label, etc. â€” silently ignore
    return 0;
}

// serial(channel, address, len) â€” GPIO/SPI serial interface (not supported)
static int p8_serial(lua_State *L) {
    (void)L;
    lua_pushinteger(L, 0);
    return 1;
}
static int p8_reload(lua_State *L) {
    int dest = (int)luaL_optnumber(L, 1, 0);
    int src = (int)luaL_optnumber(L, 2, 0);
    int len = (int)luaL_optnumber(L, 3, 0x4300);
    const char *filename = luaL_optstring(L, 4, NULL);
    p8_cart_reload(dest, src, len, filename);
    return 0;
}
static int p8_cstore(lua_State *L) {
    int dest = (int)luaL_optnumber(L, 1, 0);
    int src = (int)luaL_optnumber(L, 2, 0);
    int len = (int)luaL_optnumber(L, 3, 0x4300);
    const char *filename = luaL_optstring(L, 4, NULL);
    p8_cart_cstore(dest, src, len, filename);
    return 0;
}
static int p8_tline(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_TLINE);
#endif
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    float mx = (float)luaL_optnumber(L, 5, 0);
    float my = (float)luaL_optnumber(L, 6, 0);
    float mdx = (float)luaL_optnumber(L, 7, 0.125f); // 1/8 tile per pixel
    float mdy = (float)luaL_optnumber(L, 8, 0);
    int layers = (int)luaL_optnumber(L, 9, 0);

    // Bresenham line walk from (x0,y0) to (x1,y1) in screen space
    int dx = x1 - x0, dy = y1 - y0;
    int sx = dx > 0 ? 1 : -1, sy = dy > 0 ? 1 : -1;
    dx = dx < 0 ? -dx : dx;
    dy = dy < 0 ? -dy : dy;
    int err = dx - dy;
    int x = x0, y = y0;

    for (;;) {
        // Convert texture coords to sprite sheet pixel
        int tx, ty;
        int cell_x = (int)floorf(mx);
        int cell_y = (int)floorf(my);
        float fx = mx - (float)cell_x;
        float fy = my - (float)cell_y;
        int px = (int)(fx * 8.0f) & 7;
        int py = (int)(fy * 8.0f) & 7;

        int tile;
        if (layers & 0x1000) {
            // Direct sprite sheet mode: treat spritesheet as 16x16 grid of tiles
            tile = (((cell_y & 0xF) * 16) + (cell_x & 0xF));
        } else {
            // Map mode: look up tile from map
            int mcx = ((cell_x % 128) + 128) % 128;
            int mcy = ((cell_y % 64) + 64) % 64;
            int addr;
            if (mcy < 32)
                addr = P8_MAP_LO + mcy * 128 + mcx;
            else
                addr = P8_SPRITE_HI + (mcy - 32) * 128 + mcx;
            tile = p8_mem[addr];

            // Layer filter (excluding the 0x1000 flag)
            if ((layers & 0xFF) != 0) {
                uint8_t flags = p8_mem[P8_FLAGS + tile];
                if (!(flags & (layers & 0xFF)))
                    goto tline_next;
            }
        }

        // Read pixel from sprite sheet
        tx = (tile % 16) * 8 + px;
        ty = (tile / 16) * 8 + py;
        {
            int saddr = ty * 64 + tx / 2;
            uint8_t byte = p8_gfx_src_byte(saddr);
            int c = (tx & 1) ? ((byte >> 4) & 0xF) : (byte & 0xF);
            if (!(p8_palt_mask & (1 << c)))
                p8_pixel(x, y, c);
        }

    tline_next:
        if (x == x1 && y == y1) break;
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x += sx; }
        if (e2 < dx) { err += dx; y += sy; }
        mx += mdx;
        my += mdy;
    }
    return 0;
}

// rrect / rrectfill â€” rounded rectangle (draws as regular rect, radius ignored for now)
static int p8_rrect(lua_State *L) {
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int max_r = ((x1 - x0) < (y1 - y0) ? (x1 - x0) : (y1 - y0)) / 2;
    int r = lua_gettop(L) >= 5 ? (int)p8_num(L, 5) : max_r;
    if (r > max_r) r = max_r;
    if (r < 0) r = 0;
    int c = lua_gettop(L) >= 6 ? (int)lua_tonumber(L, 6) : p8_draw_color;
    p8_draw_color = c & 0xF;
    c &= 0xF;

    // Straight edges (inset by radius)
    p8_hline(x0 + r, x1 - r, y0, c); // top
    p8_hline(x0 + r, x1 - r, y1, c); // bottom
    for (int y = y0 + r; y <= y1 - r; y++) {
        p8_pixel(x0, y, c); // left
        p8_pixel(x1, y, c); // right
    }

    // Quarter-circle corners (midpoint algorithm)
    if (r > 0) {
        int cx0 = x0 + r, cy0 = y0 + r; // top-left center
        int cx1 = x1 - r, cy1 = y1 - r; // bottom-right center
        int px = r, py = 0, d = 1 - r;
        while (px >= py) {
            p8_pixel(cx1 + px, cy1 + py, c); // BR
            p8_pixel(cx1 + py, cy1 + px, c);
            p8_pixel(cx0 - px, cy1 + py, c); // BL
            p8_pixel(cx0 - py, cy1 + px, c);
            p8_pixel(cx1 + px, cy0 - py, c); // TR
            p8_pixel(cx1 + py, cy0 - px, c);
            p8_pixel(cx0 - px, cy0 - py, c); // TL
            p8_pixel(cx0 - py, cy0 - px, c);
            py++;
            if (d < 0) {
                d += 2 * py + 1;
            } else {
                px--;
                d += 2 * (py - px) + 1;
            }
        }
    }
    return 0;
}

static int p8_rrectfill(lua_State *L) {
    int x0 = (int)p8_num(L, 1);
    int y0 = (int)p8_num(L, 2);
    int x1 = (int)p8_num(L, 3);
    int y1 = (int)p8_num(L, 4);
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; }
    if (y0 > y1) { int t = y0; y0 = y1; y1 = t; }
    int max_r = ((x1 - x0) < (y1 - y0) ? (x1 - x0) : (y1 - y0)) / 2;
    int r = lua_gettop(L) >= 5 ? (int)p8_num(L, 5) : max_r;
    if (r > max_r) r = max_r;
    if (r < 0) r = 0;
    int c = lua_gettop(L) >= 6 ? (int)lua_tonumber(L, 6) : p8_draw_color;
    p8_draw_color = c & 0xF;
    c &= 0xF;

    // Fill the center rectangle (between corner rows)
    for (int y = y0 + r; y <= y1 - r; y++)
        p8_hline(x0, x1, y, c);

    // Fill top and bottom bands with rounded corners
    if (r > 0) {
        int cx0 = x0 + r, cx1 = x1 - r;
        int px = r, py = 0, d = 1 - r;
        while (px >= py) {
            // Top rounded rows
            p8_hline(cx0 - px, cx1 + px, y0 + r - py, c);
            if (px != py)
                p8_hline(cx0 - py, cx1 + py, y0 + r - px, c);
            // Bottom rounded rows
            p8_hline(cx0 - px, cx1 + px, y1 - r + py, c);
            if (px != py)
                p8_hline(cx0 - py, cx1 + py, y1 - r + px, c);
            py++;
            if (d < 0) {
                d += 2 * py + 1;
            } else {
                px--;
                d += 2 * (py - px) + 1;
            }
        }
    }
    return 0;
}

// --- Coroutine wrappers ---

static int p8_cocreate(lua_State *L) {
    lua_getglobal(L, "coroutine");
    lua_getfield(L, -1, "create");
    lua_remove(L, -2);
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    return 1;
}

static int p8_coresume(lua_State *L) {
    /* Capture nargs BEFORE pushing coroutine.resume — taking it after
     * counted the function itself, garbling args and return count. */
    int nargs = lua_gettop(L);
    lua_getglobal(L, "coroutine");
    lua_getfield(L, -1, "resume");
    lua_remove(L, -2);
    for (int i = 1; i <= nargs; i++)
        lua_pushvalue(L, i);
    lua_call(L, nargs, LUA_MULTRET);
    /* Stack: [original nargs values][results] — return just the results */
    return lua_gettop(L) - nargs;
}

static int p8_costatus(lua_State *L) {
    lua_getglobal(L, "coroutine");
    lua_getfield(L, -1, "status");
    lua_remove(L, -2);
    lua_pushvalue(L, 1);
    lua_call(L, 1, 1);
    return 1;
}

static int p8_yield(lua_State *L) {
    return lua_yield(L, lua_gettop(L));
}

// --- Bitwise operations ---
// PICO-8 bitwise ops work on the full 32-bit integer representation

/* PICO-8 16.16 fixed-point conversion helpers */
#define P8_TO_FX(n)    ((int32_t)((n) * 65536.0))
#define P8_FROM_FX(fx) ((lua_Number)(fx) / 65536.0)

static int p8_band(lua_State *L) {
    int32_t a = P8_TO_FX(p8_num(L, 1));
    int32_t b = P8_TO_FX(p8_num(L, 2));
    lua_pushnumber(L, P8_FROM_FX(a & b));
    return 1;
}

static int p8_bor(lua_State *L) {
    int32_t a = P8_TO_FX(p8_num(L, 1));
    int32_t b = P8_TO_FX(p8_num(L, 2));
    lua_pushnumber(L, P8_FROM_FX(a | b));
    return 1;
}

static int p8_bxor(lua_State *L) {
    int32_t a = P8_TO_FX(p8_num(L, 1));
    int32_t b = P8_TO_FX(p8_num(L, 2));
    lua_pushnumber(L, P8_FROM_FX(a ^ b));
    return 1;
}

static int p8_bnot(lua_State *L) {
    int32_t a = P8_TO_FX(p8_num(L, 1));
    lua_pushnumber(L, P8_FROM_FX(~a));
    return 1;
}

static int p8_shl(lua_State *L) {
    int32_t fx = P8_TO_FX(p8_num(L, 1));
    int n = (int)p8_num(L, 2);
    if (n >= 32 || n <= -32) fx = 0;
    else if (n >= 0) fx <<= n;
    else fx = (int32_t)((uint32_t)fx >> (-n));
    lua_pushnumber(L, P8_FROM_FX(fx));
    return 1;
}

static int p8_shr(lua_State *L) {
    int32_t fx = P8_TO_FX(p8_num(L, 1));
    int n = (int)p8_num(L, 2);
    if (n >= 32 || n <= -32) fx = (fx < 0) ? -1 : 0;
    else if (n >= 0) fx >>= n;  /* arithmetic (signed) right shift */
    else fx <<= (-n);
    lua_pushnumber(L, P8_FROM_FX(fx));
    return 1;
}

static int p8_lshr(lua_State *L) {
    uint32_t fx = (uint32_t)P8_TO_FX(p8_num(L, 1));
    int n = (int)p8_num(L, 2);
    if (n >= 32 || n <= -32) fx = 0;
    else if (n >= 0) fx >>= n;  /* logical (unsigned) right shift */
    else fx <<= (-n);
    lua_pushnumber(L, P8_FROM_FX((int32_t)fx));
    return 1;
}

static int p8_rotl(lua_State *L) {
    uint32_t fx = (uint32_t)P8_TO_FX(p8_num(L, 1));
    int n = (int)p8_num(L, 2) & 31;
    fx = (fx << n) | (fx >> (32 - n));
    lua_pushnumber(L, P8_FROM_FX((int32_t)fx));
    return 1;
}

static int p8_rotr(lua_State *L) {
    uint32_t fx = (uint32_t)P8_TO_FX(p8_num(L, 1));
    int n = (int)p8_num(L, 2) & 31;
    fx = (fx >> n) | (fx << (32 - n));
    lua_pushnumber(L, P8_FROM_FX((int32_t)fx));
    return 1;
}

// ============================================================
// Phase 2: Sprite sheet, flags, palette
// ============================================================

static int p8_sget(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_SGET);
#endif
    int x = (int)p8_num(L, 1);
    int y = (int)p8_num(L, 2);
    if (x < 0 || x >= 128 || y < 0 || y >= 128) {
        lua_pushinteger(L, 0);
        return 1;
    }
    int addr = (y * 64) + (x / 2);
    uint8_t byte = p8_mem[addr];
    int c = (x & 1) ? ((byte >> 4) & 0xF) : (byte & 0xF);
    lua_pushinteger(L, c);
    return 1;
}

static int p8_sset(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_SSET);
#endif
    int x = (int)p8_num(L, 1);
    int y = (int)p8_num(L, 2);
    int c = (int)luaL_optnumber(L, 3, p8_draw_color) & 0xF;
    if (x < 0 || x >= 128 || y < 0 || y >= 128) return 0;
    int addr = (y * 64) + (x / 2);
    if (x & 1)
        p8_mem[addr] = (p8_mem[addr] & 0x0F) | (c << 4);
    else
        p8_mem[addr] = (p8_mem[addr] & 0xF0) | c;
    return 0;
}

static int p8_fget(lua_State *L) {
    int n = (int)p8_num(L, 1);
    if (n < 0 || n >= 256) { lua_pushinteger(L, 0); return 1; }
    uint8_t flags = p8_mem[P8_FLAGS + n];
    if (lua_isnoneornil(L, 2)) {
        lua_pushinteger(L, flags);
    } else {
        int f = (int)p8_num(L, 2);
        lua_pushboolean(L, (flags >> f) & 1);
    }
    return 1;
}

static int p8_fset(lua_State *L) {
    int n = (int)p8_num(L, 1);
    if (n < 0 || n >= 256) return 0;
    if (lua_isboolean(L, 3)) {
        int f = (int)p8_num(L, 2);
        int v = lua_toboolean(L, 3);
        if (v)
            p8_mem[P8_FLAGS + n] |= (1 << f);
        else
            p8_mem[P8_FLAGS + n] &= ~(1 << f);
    } else {
        p8_mem[P8_FLAGS + n] = (uint8_t)(int)p8_num(L, 2);
    }
    return 0;
}

static int p8_pal(lua_State *L) {
    if (lua_isnoneornil(L, 1)) {
        // Reset all palettes
        for (int i = 0; i < 16; i++) {
            p8_draw_pal[i] = i;
            p8_display_pal[i] = i;
        }
        p8_palt_mask = 0x0001;
        return 0;
    }
    if (lua_istable(L, 1)) {
        // Table form: pal(tbl, [p])
        int p = (int)luaL_optnumber(L, 2, 0);
        uint8_t *target = (p == 1) ? p8_display_pal : p8_draw_pal;
        for (int i = 0; i < 16; i++) {
            lua_rawgeti(L, 1, i);
            if (!lua_isnil(L, -1)) {
                int v = (int)lua_tointeger(L, -1);
                // Secret colors (128-143) are valid only for the DISPLAY palette
                // (p==1); store them as 16-31. Draw palette stays 0-15.
                target[i] = (p == 1 && v >= 128 && v <= 143)
                              ? (uint8_t)(v - 112)
                              : (uint8_t)(v & 0xF);
            }
            lua_pop(L, 1);
        }
        return 0;
    }
    int c0 = (int)p8_num(L, 1) & 0xF;
    int c1 = (int)luaL_optnumber(L, 2, 0);
    int p = (int)luaL_optnumber(L, 3, 0);
    if (p == 1)
        p8_display_pal[c0] = (c1 >= 128 && c1 <= 143)
                               ? (uint8_t)(c1 - 112)   // secret 128-143 -> 16-31
                               : (uint8_t)(c1 & 0xF);
    else
        p8_draw_pal[c0] = (uint8_t)(c1 & 0xF);
    return 0;
}

static int p8_palt(lua_State *L) {
    if (lua_isnoneornil(L, 1)) {
        p8_palt_mask = 0x0001; // reset: only color 0 transparent
        return 0;
    }
    int c = (int)p8_num(L, 1) & 0xF;
    int t = lua_toboolean(L, 2);
    if (t)
        p8_palt_mask |= (1 << c);
    else
        p8_palt_mask &= ~(1 << c);
    return 0;
}

static int p8_fillp(lua_State *L) {
    if (lua_isnoneornil(L, 1)) {
        p8_fill_pattern = 0;
        p8_fill_transparent = false;
        return 0;
    }
    lua_Number p = p8_num(L, 1);
    // PICO-8 convention: fillp(pattern + 0.5) enables transparency.
    // Threshold 0.25 instead of 0.5 to tolerate 32-bit float rounding.
    int ip = (int)p;
    if (p < 0) ip = (int)(p - 1); // floor for negative values
    p8_fill_pattern = (uint16_t)(ip & 0xFFFF);
    double frac = p - (double)ip;
    if (frac < 0) frac = -frac;
    p8_fill_transparent = (frac >= 0.25);
    return 0;
}

// ============================================================
// Phase 3: Memory access
// ============================================================

static int p8_peek(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_PEEK);
#endif
    int addr = (int)p8_num(L, 1);
    int n = (int)luaL_optnumber(L, 2, 1);
    if (n == 1) {
        if (addr < 0 || addr >= P8_MEM_SIZE) { lua_pushinteger(L, 0); return 1; }
        lua_pushinteger(L, p8_mem[addr]);
        return 1;
    }
    if (n <= 0) return 0;
    if (n > 8192) n = 8192;
    luaL_checkstack(L, n, "peek");
    for (int i = 0; i < n; i++) {
        int a = addr + i;
        if (a < 0 || a >= P8_MEM_SIZE)
            lua_pushinteger(L, 0);
        else
            lua_pushinteger(L, p8_mem[a]);
    }
    return n;
}

static int p8_poke(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_POKE);
#endif
    int addr = (int)p8_num(L, 1);
    int nargs = lua_gettop(L);
    for (int i = 2; i <= nargs; i++) {
        int a = addr + (i - 2);
        if (a >= 0 && a < P8_MEM_SIZE) {
            p8_mem[a] = (uint8_t)(int)p8_num(L, i);
            if (a == 0x5f55) p8_apply_draw_target();   /* repoint framebuffer */
        }
    }
    return 0;
}

static int p8_peek2(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_PEEK2);
#endif
    int addr = (int)p8_num(L, 1);
    int n = (int)luaL_optnumber(L, 2, 1);
    if (n <= 0) return 0;
    if (n > 8192) n = 8192;
    luaL_checkstack(L, n, "peek2");
    for (int i = 0; i < n; i++) {
        int a = addr + i * 2;
        if (a < 0 || a + 1 >= P8_MEM_SIZE) {
            lua_pushnumber(L, 0);
        } else {
            /* Return as signed 16-bit to match PICO-8 fixed-point range */
            int16_t val = (int16_t)(uint16_t)(p8_mem[a] | (p8_mem[a+1] << 8));
            lua_pushnumber(L, (lua_Number)val);
        }
    }
    return n;
}

static int p8_poke2(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_POKE2);
#endif
    int addr = (int)p8_num(L, 1);
    int nargs = lua_gettop(L);
    for (int i = 2; i <= nargs; i++) {
        int a = addr + (i - 2) * 2;
        if (a >= 0 && a + 1 < P8_MEM_SIZE) {
            int16_t val = (int16_t)(int)p8_num(L, i);
            uint16_t uval = (uint16_t)val;
            p8_mem[a] = uval & 0xFF;
            p8_mem[a+1] = (uval >> 8) & 0xFF;
        }
    }
    return 0;
}

static int p8_peek4(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_PEEK4);
#endif
    int addr = (int)p8_num(L, 1);
    int n = (int)luaL_optnumber(L, 2, 1);
    /* PICO-8 caps multi-peek at 8192 values; without luaL_checkstack a big
     * n silently overflows the Lua stack → memory corruption → crash. */
    if (n <= 0) return 0;
    if (n > 8192) n = 8192;
    luaL_checkstack(L, n, "peek4");
    for (int i = 0; i < n; i++) {
        int a = addr + i * 4;
        if (a < 0 || a + 3 >= P8_MEM_SIZE) {
            lua_pushnumber(L, 0);
        } else {
            /* Read raw 32-bit and convert from 16.16 fixed-point to float */
            int32_t v = (int32_t)(p8_mem[a] | (p8_mem[a+1]<<8) | (p8_mem[a+2]<<16) | (p8_mem[a+3]<<24));
            lua_pushnumber(L, (lua_Number)v / 65536.0);
        }
    }
    return n;
}

static int p8_poke4(lua_State *L) {
#ifdef WILI8C_PROFILE
    wp_inc_api(WP_API_POKE4);
#endif
    int addr = (int)p8_num(L, 1);
    int nargs = lua_gettop(L);
    for (int i = 2; i <= nargs; i++) {
        int a = addr + (i - 2) * 4;
        if (a >= 0 && a + 3 < P8_MEM_SIZE) {
            /* Convert from float to the raw 16.16 fixed-point 32-bit pattern.
             * The pattern can exceed INT32 range (e.g. 0x8180.208 -> 0x81802080),
             * so go through int64 and wrap to 32 bits; a direct (int32_t) cast is
             * signed-overflow UB and produced 0x80000000 (broke poke4 to 0x5f55/
             * 0x5f58 for offscreen-font carts like cattlecrisis-1). */
            uint32_t val = (uint32_t)(int64_t)(p8_num(L, i) * 65536.0);
            p8_mem[a]   = val & 0xFF;
            p8_mem[a+1] = (val >> 8) & 0xFF;
            p8_mem[a+2] = (val >> 16) & 0xFF;
            p8_mem[a+3] = (val >> 24) & 0xFF;
            // If this 4-byte write covered the draw-target byte (0x5f55), repoint
            // the framebuffer — matches p8_poke (carts set it via poke4, e.g.
            // poke4(0x5f55,...) for offscreen logo rendering).
            if (a <= 0x5f55 && a + 3 >= 0x5f55) p8_apply_draw_target();
        }
    }
    return 0;
}

static int p8_memcpy(lua_State *L) {
    int dest = (int)p8_num(L, 1);
    int src = (int)p8_num(L, 2);
    int len = (int)p8_num(L, 3);
    /* dest/src past the end made the clamp below go NEGATIVE → huge size_t
     * in memmove → access violation. */
    if (dest < 0 || src < 0 || len <= 0 ||
        dest >= P8_MEM_SIZE || src >= P8_MEM_SIZE) return 0;
    if (dest + len > P8_MEM_SIZE) len = P8_MEM_SIZE - dest;
    if (src + len > P8_MEM_SIZE) len = P8_MEM_SIZE - src;
    memmove(&p8_mem[dest], &p8_mem[src], len);
    return 0;
}

static int p8_memset(lua_State *L) {
    int dest = (int)p8_num(L, 1);
    int val = (int)p8_num(L, 2);
    int len = (int)p8_num(L, 3);
    if (dest < 0 || len <= 0 || dest >= P8_MEM_SIZE) return 0;
    if (dest + len > P8_MEM_SIZE) len = P8_MEM_SIZE - dest;
    memset(&p8_mem[dest], val & 0xFF, len);
    return 0;
}

// ============================================================
// Phase 4: Cartridge data persistence
// ============================================================

static void cartdata_save(void) {
    if (!p8_cartdata_open) return;
    static char cd_path[128];
    snprintf(cd_path, sizeof(cd_path), "/cartdata/%s.dat", p8_cartdata_id);
    static FIL cd_fil;  // static to avoid ~600 bytes on stack
    if (f_open(&cd_fil, cd_path, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
        UINT bw;
        f_write(&cd_fil, p8_cartdata, sizeof(p8_cartdata), &bw);
        f_close(&cd_fil);
    }
}

static int p8_cartdata_fn(lua_State *L) {
    const char *id = luaL_checkstring(L, 1);
    snprintf(p8_cartdata_id, sizeof(p8_cartdata_id), "%s", id);
    memset(p8_cartdata, 0, sizeof(p8_cartdata));

    // Try to load existing data
    char path[128];
    snprintf(path, sizeof(path), "/cartdata/%s.dat", id);
    FIL fil;
    if (f_open(&fil, path, FA_READ) == FR_OK) {
        UINT br;
        f_read(&fil, p8_cartdata, sizeof(p8_cartdata), &br);
        f_close(&fil);
    } else {
        // Ensure directory exists
        f_mkdir("/cartdata");
    }
    p8_cartdata_open = true;
    lua_pushboolean(L, 1);
    return 1;
}

static int p8_dget(lua_State *L) {
    int i = (int)p8_num(L, 1);
    if (i < 0 || i >= 64 || !p8_cartdata_open) {
        lua_pushnumber(L, 0);
        return 1;
    }
    lua_pushnumber(L, p8_cartdata[i]);
    return 1;
}

static int p8_dset(lua_State *L) {
    int i = (int)p8_num(L, 1);
    float v = (float)p8_num(L, 2);
    if (i >= 0 && i < 64 && p8_cartdata_open) {
        p8_cartdata[i] = v;
        cartdata_save();
    }
    return 0;
}

// ============================================================
// Initialization and registration
// ============================================================

void p8_init(tlsf_t tlsf) {
    p8_init_map_row_base();
    p8_tlsf = tlsf;
    p8_mem = (uint8_t *)tlsf_malloc(tlsf, P8_MEM_SIZE);
    if (p8_mem)
        memset(p8_mem, 0, P8_MEM_SIZE);

    // Point gfx framebuffer at PICO-8 screen memory (0x6000-0x7FFF)
    // so that pset/pget and memcpy/peek/poke share the same buffer
    if (p8_mem)
        gfx_set_fb(p8_mem + P8_SCREEN);

    // Init palettes to identity
    for (int i = 0; i < 16; i++) {
        p8_draw_pal[i] = i;
        p8_display_pal[i] = i;
    }
    // Connect display palette to gfx_flip() for screen-level palette swaps
    gfx_set_display_pal(p8_display_pal);
    // Let the text renderer read the custom-font sheet (0x5600) + flag (0x5f58)
    gfx_set_p8_mem(p8_mem);
    p8_palt_mask = 0x0001; // color 0 transparent
    p8_fill_pattern = 0;
    p8_fill_transparent = false;

    p8_start_time = get_absolute_time();
    p8_rng_state = 0x12345678;
    p8_cartdata_open = false;
}

void p8_reset_draw_state(void) {
    p8_draw_color = 6;
    p8_cursor_x = 0;
    p8_cursor_y = 0;
    p8_camera_x = 0;
    p8_camera_y = 0;
    /* Clear memory-mapped draw state for camera */
    p8_mem[0x5f28] = 0; p8_mem[0x5f29] = 0;
    p8_mem[0x5f2a] = 0; p8_mem[0x5f2b] = 0;
    /* Reset spritesheet-source (0x5f54) and draw-target (0x5f55) redirects so
     * a fresh cart draws to/from the normal sheet and screen. */
    p8_mem[0x5f54] = 0; p8_mem[0x5f55] = 0;
    gfx_set_fb(p8_mem + P8_SCREEN);
    p8_clip_x = 0;
    p8_clip_y = 0;
    p8_clip_w = 128;
    p8_clip_h = 128;
    for (int i = 0; i < 16; i++) {
        p8_draw_pal[i] = i;
        p8_display_pal[i] = i;
    }
    p8_palt_mask = 0x0001;
    p8_fill_pattern = 0;
    p8_fill_transparent = false;
    // Clear menuitem refs
    for (int i = 0; i < 5; i++)
        p8_menuitem_refs[i] = LUA_NOREF;
}

uint8_t *p8_get_memory(void) {
    return p8_mem;
}

void p8_register_api(lua_State *L) {
    // Phase 1: Core globals

    // Graphics
    lua_register(L, "cls", p8_cls);
    lua_register(L, "pset", p8_pset);
    lua_register(L, "pget", p8_pget);
    lua_register(L, "print", p8_print);   // Override Lua's print for PICO-8 screen drawing
    lua_register(L, "color", p8_color);
    lua_register(L, "cursor", p8_cursor);
    lua_register(L, "camera", p8_camera);
    lua_register(L, "clip", p8_clip);
    lua_register(L, "line", p8_line);
    lua_register(L, "rect", p8_rect);
    lua_register(L, "rectfill", p8_rectfill);
    lua_register(L, "circ", p8_circ);
    lua_register(L, "circfill", p8_circfill);
    lua_register(L, "oval", p8_oval);
    lua_register(L, "ovalfill", p8_ovalfill);
    lua_register(L, "spr", p8_spr);
    lua_register(L, "sspr", p8_sspr);
    lua_register(L, "flip", p8_flip);

    // Map
    lua_register(L, "map", p8_map);
    lua_register(L, "mget", p8_mget);
    lua_register(L, "mset", p8_mset);

    // Input
    lua_register(L, "btn", p8_btn);
    lua_register(L, "btnp", p8_btnp);

    // Math
    lua_register(L, "flr", p8_flr);
    lua_register(L, "ceil", p8_ceil);
    lua_register(L, "abs", p8_abs);
    lua_register(L, "max", p8_max);
    lua_register(L, "min", p8_min);
    lua_register(L, "mid", p8_mid);
    lua_register(L, "sin", p8_sin);
    lua_register(L, "cos", p8_cos);
    lua_register(L, "atan2", p8_atan2);
    lua_register(L, "sqrt", p8_sqrt);
    lua_register(L, "sgn", p8_sgn);
    lua_register(L, "rnd", p8_rnd);
    lua_register(L, "srand", p8_srand);

    // Table
    lua_register(L, "add", p8_add);
    lua_register(L, "del", p8_del);
    lua_register(L, "deli", p8_deli);
    lua_register(L, "count", p8_count);
    lua_register(L, "all", p8_all);
    lua_register(L, "foreach", p8_foreach);

    // String
    lua_register(L, "sub", p8_sub);
    lua_register(L, "chr", p8_chr);
    lua_register(L, "ord", p8_ord);
    lua_register(L, "tostr", p8_tostr);
    lua_register(L, "tonum", p8_tonum);
    lua_register(L, "split", p8_split);
    lua_register(L, "type", p8_type);

    // System
    lua_register(L, "time", p8_time);
    lua_register(L, "t", p8_time);
    lua_register(L, "stat", p8_stat);
    lua_register(L, "printh", p8_printh);
    lua_register(L, "stop", p8_stop);
    lua_register(L, "sfx", p8_sfx);
    lua_register(L, "music", p8_music);
    lua_register(L, "menuitem", p8_menuitem);
    lua_register(L, "extcmd", p8_extcmd);
    lua_register(L, "serial", p8_serial);
    lua_register(L, "reload", p8_reload);
    lua_register(L, "cstore", p8_cstore);

    // Drawing extras
    lua_register(L, "rrect", p8_rrect);
    lua_register(L, "rrectfill", p8_rrectfill);
    lua_register(L, "tline", p8_tline);

    // Coroutines
    lua_register(L, "cocreate", p8_cocreate);
    lua_register(L, "coresume", p8_coresume);
    lua_register(L, "costatus", p8_costatus);
    lua_register(L, "yield", p8_yield);

    // Bitwise
    lua_register(L, "band", p8_band);
    lua_register(L, "bor", p8_bor);
    lua_register(L, "bxor", p8_bxor);
    lua_register(L, "bnot", p8_bnot);
    lua_register(L, "shl", p8_shl);
    lua_register(L, "shr", p8_shr);
    lua_register(L, "lshr", p8_lshr);
    lua_register(L, "rotl", p8_rotl);
    lua_register(L, "rotr", p8_rotr);

    // Phase 2: Sprite sheet, flags, palette
    lua_register(L, "sget", p8_sget);
    lua_register(L, "sset", p8_sset);
    lua_register(L, "fget", p8_fget);
    lua_register(L, "fset", p8_fset);
    lua_register(L, "pal", p8_pal);
    lua_register(L, "palt", p8_palt);
    lua_register(L, "fillp", p8_fillp);

    // Phase 3: Memory access
    lua_register(L, "peek", p8_peek);
    lua_register(L, "poke", p8_poke);
    lua_register(L, "peek2", p8_peek2);
    lua_register(L, "poke2", p8_poke2);
    lua_register(L, "peek4", p8_peek4);
    lua_register(L, "poke4", p8_poke4);
    lua_register(L, "memcpy", p8_memcpy);
    lua_register(L, "memset", p8_memset);

    // Phase 4: Cartridge data
    lua_register(L, "cartdata", p8_cartdata_fn);
    lua_register(L, "dget", p8_dget);
    lua_register(L, "dset", p8_dset);

    // Predefined P8SCII glyph globals (preprocessor converts glyphs to _PG_XXXX)
    luaL_dostring(L,
        "_PG_2B05=0 "    /* â¬…ï¸ */
        "_PG_27A1=1 "    /* âž¡ï¸ */
        "_PG_2B06=2 "    /* â¬†ï¸ */
        "_PG_2B07=3 "    /* â¬‡ï¸ */
        "_PG_1F17E=4 "   /* ðŸ…¾ï¸ */
        "_PG_274E=5 "    /* âŽ */
        "_PG_2591=23130.5 "  /* â–‘ fill pattern + transparency */
        "_PG_2592=42405.5 "  /* â–’ inverse fill + transparency */
        "_PG_2593=23130.0 "  /* â–“ fill pattern, no transparency */
        "_PG_2588=0 "        /* â–ˆ solid fill pattern */
    );

    // Misc compatibility globals: undocumented no-ops + table helpers
    luaL_dostring(L,
        "function holdframe() end "       /* devkit frame-hold no-op */
        "function _set_fps(n) end "       /* internal fps setter no-op */
        "pack = pack or table.pack "
        "unpack = unpack or table.unpack "
        /* inext: undocumented PICO-8 builtin — ipairs-style next */
        "function inext(t,i) i=(i or 0)+1 local v=t[i] if v~=nil then return i,v end end "
    );

    // PICO-8 nil-safe pairs/ipairs: return empty iterator instead of error
    luaL_dostring(L,
        "do "
        "  local _pairs = pairs "
        "  function pairs(t) "
        "    if t == nil then return function() end end "
        "    return _pairs(t) "
        "  end "
        "  local _ipairs = ipairs "
        "  function ipairs(t) "
        "    if t == nil then return function() end, nil, 0 end "
        "    return _ipairs(t) "
        "  end "
        "end"
    );

    /* PICO-8 0.2.x string character indexing: s[i] returns the i-th character
     * (1-based) as a 1-char string. Standard Lua leaves __index pointing at the
     * string library, so numeric keys yield nil; carts use s[i] to walk a
     * string (e.g. baba_demake reads a packed pixel string). Extend the string
     * metatable's __index to map numbers to sub(s,i,i) while still resolving
     * method names (s:sub(), #s, etc.) through the string library. */
    luaL_dostring(L,
        "do "
        "  local strlib = string "
        "  local sub = string.sub "
        "  getmetatable('').__index = function(s, k) "
        "    if type(k) == 'number' then return sub(s, k, k) end "
        "    return strlib[k] "
        "  end "
        "end"
    );
}

// ============================================================
// Global snapshot / cleanup for cart switching
// ============================================================

// Registry key for the snapshot table
static const char *P8_GLOBALS_KEY = "p8_builtin_globals";

void p8_snapshot_globals(lua_State *L) {
    // Create a table that stores all current _G keys as keys with value=true
    lua_newtable(L);

    // Iterate _G
    lua_pushglobaltable(L);
    lua_pushnil(L);
    while (lua_next(L, -2) != 0) {
        // Stack: snapshot_table, _G, key, value
        // Store snapshot[key] = value (the builtin itself), so cleanup can both
        // detect builtins (non-nil lookup) AND restore one a cart overwrote.
        lua_pushvalue(L, -2); // copy key
        lua_pushvalue(L, -2); // copy value
        lua_settable(L, -6);  // snapshot[key] = value
        lua_pop(L, 1);        // pop value, keep key for next lua_next
    }
    lua_pop(L, 1); // pop _G

    // Store snapshot in registry
    lua_setfield(L, LUA_REGISTRYINDEX, P8_GLOBALS_KEY);
}

void p8_cleanup_globals(lua_State *L) {
    // Get snapshot table from registry
    lua_getfield(L, LUA_REGISTRYINDEX, P8_GLOBALS_KEY);
    if (!lua_istable(L, -1)) {
        lua_pop(L, 1);
        return; // no snapshot taken
    }
    int snap_idx = lua_gettop(L);

    lua_pushglobaltable(L);
    int g_idx = lua_gettop(L);

    // Collect keys to nil in a temp table (can't modify during lua_next)
    lua_newtable(L);
    int collect_idx = lua_gettop(L);
    int count = 0;

    lua_pushnil(L);
    while (lua_next(L, g_idx) != 0) {
        lua_pop(L, 1); // pop value, keep key
        lua_pushvalue(L, -1); // copy key
        lua_gettable(L, snap_idx);
        if (lua_isnil(L, -1)) {
            // Not in snapshot â€” collect for removal
            lua_pop(L, 1); // pop nil
            count++;
            lua_pushvalue(L, -1); // copy key
            lua_pushboolean(L, 1);
            lua_settable(L, collect_idx); // collect[key] = true
        } else {
            lua_pop(L, 1); // pop true
        }
    }

    // Now nil collected keys from _G
    if (count > 0) {
        lua_pushnil(L);
        while (lua_next(L, collect_idx) != 0) {
            lua_pop(L, 1); // pop value (true)
            lua_pushvalue(L, -1); // copy key
            lua_pushnil(L);
            lua_settable(L, g_idx); // _G[key] = nil
        }
    }

    // Restore every builtin to its snapshot value. A cart may OVERWRITE a builtin
    // global (e.g. using `t` as a number clobbers the builtin t()/time(), or `add`,
    // `del`, etc.) — those keys are in the snapshot, so the removal pass above leaves
    // the cart's bad value in place. Without this, the next cart inherits it and dies
    // ("attempt to call a number value (global 't')"). PICO-8 resets the whole
    // environment between carts; restoring builtins emulates that. (Modifying values
    // of existing keys in the snapshot table during traversal is permitted by Lua.)
    lua_pushnil(L);
    while (lua_next(L, snap_idx) != 0) {
        // stack: ... key value
        lua_pushvalue(L, -2);   // copy key
        lua_pushvalue(L, -2);   // copy value
        lua_settable(L, g_idx); // _G[key] = snapshot[key]
        lua_pop(L, 1);          // pop value, keep key for next lua_next
    }

    lua_pop(L, 3); // pop collect, _G, snapshot
}
