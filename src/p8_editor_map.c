/*
 * PICO-8-style map editor (tab module).
 *  viewport y7-86   : 16x10 tiles (8px), window onto the 128x64 map
 *  tool strip y88-95: draw/pan/fill/select/stamp, coords, page, overview
 *  tile picker y96-127: one 64-sprite page of the sheet (16x4)
 * Edits the cart ROM map region directly; map()/run/save pick it up.
 */
#include "p8_editor_map.h"
#include "p8_editor_shell.h"
#include "p8_rom.h"
#include "p8_map_ops.h"
#include "p8_sheet_ops.h"
#include "gfx.h"
#include "input.h"

#include <stdio.h>
#include <string.h>

#define SHEET()   (p8_rom())          /* sprite sheet at rom+0 */
#define VIEW_X    0
#define VIEW_Y    7
#define VIEW_COLS 16
#define VIEW_ROWS 10
#define TILE      8
#define VIEW_Y1   (VIEW_Y + VIEW_ROWS * TILE)   /* 87 (exclusive) */
#define TOOL_Y    88
#define PICK_Y    96
#define PICK_COLS 16
#define PICK_ROWS 4

enum { TOOL_DRAW = 0, TOOL_PAN, TOOL_FILL, TOOL_SELECT, TOOL_STAMP, TOOL_COUNT };

static int  view_col = 0, view_row = 0;     /* viewport top-left (clamped) */
static int  cur_tile = 0;                   /* 0-255 */
static int  tool = TOOL_DRAW;
static int  sheet_page = 0;                 /* 0-3 (picker page) */
static bool overview = false;               /* Task 6 */
static int  cur_cx = 0, cur_cy = 0;         /* cursor map cell (readout) */
static unsigned char prev_btn = 0;

/* pan drag anchor (screen-anchor, avoids drift) */
static int pan_mx, pan_my, pan_vc, pan_vr;

/* map selection + clipboard (Task 4) */
static bool sel_active = false;
static int  sel_c = 0, sel_r = 0, sel_w = 0, sel_h = 0;
static bool sel_dragging = false;
static int  sel_anchor_c = 0, sel_anchor_r = 0;
static uint8_t clip[128 * 64];
static int  clip_w = 0, clip_h = 0;
static bool clip_full = false;

/* picker block for multi-sprite stamp (Task 5); 1x1 = single tile */
static int  blk_w = 1, blk_h = 1;
static bool blk_dragging = false;
static int  blk_anchor = 0;                 /* sprite index of drag start */

/* undo draw stroke flag (Task 7): push once per continuous mouse drag */
static bool draw_stroke = false;

static void clamp_view(void) {
    if (view_col < 0) view_col = 0;
    if (view_col > 128 - VIEW_COLS) view_col = 128 - VIEW_COLS;
    if (view_row < 0) view_row = 0;
    if (view_row > 64 - VIEW_ROWS) view_row = 64 - VIEW_ROWS;
}
static void mark_dirty(void) { p8_editor_shell_set_dirty(true); }

#ifndef MAP_UNDO_DEPTH
#define MAP_UNDO_DEPTH 32
#endif
#define MAP_SNAP 0x2000          /* 0x1000-0x2FFF, covers rows 0-63 */
static uint8_t m_undo[MAP_UNDO_DEPTH][MAP_SNAP];
static int m_head = 0, m_count = 0, m_redo = 0;

static void m_cap(uint8_t *d) { memcpy(d, p8_rom() + 0x1000, MAP_SNAP); }
static void m_res(const uint8_t *s) { memcpy(p8_rom() + 0x1000, s, MAP_SNAP); }

static void map_undo_push(void) {
    m_cap(m_undo[m_head]);
    m_head = (m_head + 1) % MAP_UNDO_DEPTH;
    if (m_count < MAP_UNDO_DEPTH) m_count++;
    m_redo = 0;
}
static void map_undo_do(void) {
    if (m_count == 0) return;
    static uint8_t cur[MAP_SNAP];
    m_cap(cur);
    m_head = (m_head + MAP_UNDO_DEPTH - 1) % MAP_UNDO_DEPTH;
    m_res(m_undo[m_head]);
    memcpy(m_undo[m_head], cur, MAP_SNAP);
    m_count--; m_redo++;
    mark_dirty();
}
static void map_undo_redo(void) {
    if (m_redo == 0) return;
    static uint8_t cur[MAP_SNAP];
    m_cap(cur);
    m_res(m_undo[m_head]);
    memcpy(m_undo[m_head], cur, MAP_SNAP);
    m_head = (m_head + 1) % MAP_UNDO_DEPTH;
    m_count++; m_redo--;
    mark_dirty();
}

void p8_editor_map_reset(void) {
    view_col = view_row = 0;
    cur_tile = 0; tool = TOOL_DRAW; sheet_page = 0; overview = false;
    sel_active = sel_dragging = false; sel_w = sel_h = 0;
    clip_full = false; clip_w = clip_h = 0;
    blk_w = blk_h = 1; blk_dragging = false;
    m_count = m_redo = m_head = 0;
}

static void map_enter(void) { prev_btn = input_mouse_buttons(); }
static void map_leave(void) {}

/* blit sprite n (8x8) from the sheet to screen (sx,sy) */
static void draw_tile(int sx, int sy, int n) {
    int ox = (n % 16) * 8, oy = (n / 16) * 8;
    for (int y = 0; y < 8; y++)
        for (int x = 0; x < 8; x++)
            gfx_pset(sx + x, sy + y, sheet_get(SHEET(), ox + x, oy + y));
}

/* ===================== draw ===================== */

static void draw_viewport(void) {
    for (int r = 0; r < VIEW_ROWS; r++)
        for (int c = 0; c < VIEW_COLS; c++)
            draw_tile(VIEW_X + c * 8, VIEW_Y + r * 8,
                      map_get(p8_rom(), view_col + c, view_row + r));
    /* selection outline (Task 4) */
    if (sel_active && sel_w > 0 && sel_h > 0) {
        int x0 = (sel_c - view_col) * 8, y0 = VIEW_Y + (sel_r - view_row) * 8;
        gfx_rect(x0, y0, x0 + sel_w * 8 - 1, y0 + sel_h * 8 - 1, 11);
    }
    if (tool == TOOL_STAMP && (blk_w > 1 || blk_h > 1)) {
        int x0 = (cur_cx - view_col) * 8, y0 = VIEW_Y + (cur_cy - view_row) * 8;
        gfx_rect(x0, y0, x0 + blk_w * 8 - 1, y0 + blk_h * 8 - 1, 10);
    }
}

static const char tool_glyph[TOOL_COUNT] = { 'd', 'p', 'f', 's', 't' };

static void draw_tools(void) {
    gfx_rectfill(0, TOOL_Y, 127, 95, 5);
    for (int t = 0; t < TOOL_COUNT; t++) {
        int x0 = t * 10;
        gfx_rectfill(x0, TOOL_Y, x0 + 8, 95, t == tool ? 8 : 1);
        char g[2] = { tool_glyph[t], 0 };
        gfx_print_w(g, x0 + 2, TOOL_Y + 1, t == tool ? 7 : 6, 4);
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%d,%d", cur_cx, cur_cy);
    gfx_print_w(buf, 54, TOOL_Y + 1, 7, 4);
    snprintf(buf, sizeof(buf), "p%d", sheet_page + 1);
    gfx_print_w(buf, 96, TOOL_Y + 1, 7, 4);
    gfx_rectfill(112, TOOL_Y, 120, 95, overview ? 8 : 1);
    gfx_print_w("o", 114, TOOL_Y + 1, 7, 4);
}

static void draw_picker(void) {
    gfx_rectfill(0, PICK_Y, 127, 127, 0);
    int base = sheet_page * 64;
    for (int r = 0; r < PICK_ROWS; r++)
        for (int c = 0; c < PICK_COLS; c++)
            draw_tile(c * 8, PICK_Y + r * 8, base + r * 16 + c);
    /* highlight current tile / block if on this page */
    if (cur_tile / 64 == sheet_page) {
        int idx = cur_tile % 64, c = idx % 16, r = idx / 16;
        gfx_rect(c * 8, PICK_Y + r * 8,
                 c * 8 + blk_w * 8 - 1, PICK_Y + r * 8 + blk_h * 8 - 1, 7);
    }
}

/* zoomed whole-map view in the viewport area: 128 cols -> 128px (1px/col),
   64 rows -> VIEW_ROWS*TILE (80px) => ~1.25px/row; draw 1px per non-zero tile
   colored by the tile index; show the current viewport rectangle. */
static void draw_overview(void) {
    gfx_rectfill(0, VIEW_Y, 127, VIEW_Y1 - 1, 0);
    for (int r = 0; r < 64; r++) {
        int sy = VIEW_Y + r * (VIEW_ROWS * TILE) / 64;
        for (int c = 0; c < 128; c++) {
            int t = map_get(p8_rom(), c, r);
            if (t == 0) continue;
            gfx_pset(c, sy, 1 + (t % 15));     /* color 1-15 by tile */
        }
    }
    /* current viewport rectangle */
    int rx = view_col, ry = VIEW_Y + view_row * (VIEW_ROWS * TILE) / 64;
    int rw = VIEW_COLS, rh = VIEW_ROWS * (VIEW_ROWS * TILE) / 64;
    gfx_rect(rx, ry, rx + rw - 1, ry + rh - 1, 7);
}

static void map_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 0);
    if (overview) draw_overview();
    else          draw_viewport();
    draw_tools();
    draw_picker();
}

/* ===================== input ===================== */

static void paint_at(int mx, int my, bool erase) {
    int c = view_col + mx / 8, r = view_row + (my - VIEW_Y) / 8;
    int t = erase ? 0 : cur_tile;
    if (map_get(p8_rom(), c, r) == t) return;
    map_set(p8_rom(), c, r, t);
    mark_dirty();
}

static void map_input(void) {
    unsigned char btn = input_mouse_buttons();
    bool l_now = (btn & 1) != 0, r_now = (btn & 2) != 0;
    bool l_fresh = l_now && !(prev_btn & 1);
    int mx = input_mouse_x(), my = input_mouse_y();

    if (my <= 5) { prev_btn = btn; return; }           /* shell tab bar */

    if (my >= VIEW_Y && my < VIEW_Y1) {                /* cursor readout */
        cur_cx = view_col + mx / 8;
        cur_cy = view_row + (my - VIEW_Y) / 8;
    }

    /* tool strip */
    if (l_fresh && my >= TOOL_Y && my < PICK_Y) {
        if (mx < TOOL_COUNT * 10) { int t = mx / 10; if (t < TOOL_COUNT) tool = t; }
        if (mx >= 96 && mx < 108)  sheet_page = (sheet_page + 1) & 3;
        if (mx >= 112 && mx < 121) overview = !overview;
    }

    /* tile picker: click = single tile, drag = NxM block */
    if (my >= PICK_Y) {
        int c = mx / 8, r = (my - PICK_Y) / 8;
        bool in = (c >= 0 && c < PICK_COLS && r >= 0 && r < PICK_ROWS);
        if (l_fresh && in) {
            blk_dragging = true;
            blk_anchor = sheet_page * 64 + r * 16 + c;
            cur_tile = blk_anchor; blk_w = blk_h = 1;
        }
        if (blk_dragging && l_now && in) {
            int ac = blk_anchor % 16, ar = (blk_anchor % 64) / 16;
            int c0 = c < ac ? c : ac, r0 = r < ar ? r : ar;
            blk_w = (c > ac ? c - ac : ac - c) + 1;
            blk_h = (r > ar ? r - ar : ar - r) + 1;
            cur_tile = sheet_page * 64 + r0 * 16 + c0;
        }
        if (blk_dragging && !l_now) blk_dragging = false;
    }

    /* overview mode: click navigates viewport, then returns to edit */
    if (overview && my >= VIEW_Y && my < VIEW_Y1) {
        if (l_fresh) {
            int c = mx;                                   /* 1px/col */
            int r = (my - VIEW_Y) * 64 / (VIEW_ROWS * TILE);
            view_col = c - VIEW_COLS / 2;
            view_row = r - VIEW_ROWS / 2;
            clamp_view();
            overview = false;                             /* return to edit */
        }
        prev_btn = btn;
        return;                                           /* skip edit tools */
    }

    /* viewport tools */
    if (my >= VIEW_Y && my < VIEW_Y1) {
        if (tool == TOOL_DRAW) {
            if (l_now || r_now) {
                if (!draw_stroke) { map_undo_push(); draw_stroke = true; }
                paint_at(mx, my, r_now && !l_now);
            }
        } else if (tool == TOOL_PAN) {
            if (l_fresh) { pan_mx = mx; pan_my = my; pan_vc = view_col; pan_vr = view_row; }
            else if (l_now) {
                view_col = pan_vc - (mx - pan_mx) / 8;
                view_row = pan_vr - (my - pan_my) / 8;
                clamp_view();
            }
        }
        else if (tool == TOOL_FILL) {
            if (l_fresh) {
                int c = view_col + mx / 8, r = view_row + (my - VIEW_Y) / 8;
                map_undo_push();
                map_fill(p8_rom(), c, r, cur_tile);
                mark_dirty();
            }
        } else if (tool == TOOL_SELECT) {
            int c = view_col + mx / 8, r = view_row + (my - VIEW_Y) / 8;
            if (l_fresh) { sel_dragging = true; sel_anchor_c = c; sel_anchor_r = r; sel_active = true; }
            if (sel_dragging && l_now) {
                sel_c = c < sel_anchor_c ? c : sel_anchor_c;
                sel_r = r < sel_anchor_r ? r : sel_anchor_r;
                sel_w = (c > sel_anchor_c ? c - sel_anchor_c : sel_anchor_c - c) + 1;
                sel_h = (r > sel_anchor_r ? r - sel_anchor_r : sel_anchor_r - r) + 1;
            }
            if (sel_dragging && !l_now) sel_dragging = false;
        }
        else if (tool == TOOL_STAMP) {
            if (l_fresh) {
                int c = view_col + mx / 8, r = view_row + (my - VIEW_Y) / 8;
                /* the picker block is a w x h run of sprite indices starting
                   at cur_tile, laid out row-major in the sheet (16/row) */
                map_undo_push();
                for (int y = 0; y < blk_h; y++)
                    for (int x = 0; x < blk_w; x++)
                        map_set(p8_rom(), c + x, r + y, cur_tile + y * 16 + x);
                mark_dirty();
            }
        }
    }

    /* keyboard */
    if (ed_kp(K_LEFT))  { view_col--; clamp_view(); }
    if (ed_kp(K_RIGHT)) { view_col++; clamp_view(); }
    if (ed_kp(K_UP))    { view_row--; clamp_view(); }
    if (ed_kp(K_DOWN))  { view_row++; clamp_view(); }
    if (ed_kp(K_Q)) cur_tile = (cur_tile + 255) & 255;
    if (ed_kp(K_W)) cur_tile = (cur_tile + 1) & 255;
    if (ed_kp_once(K_LBRACKET)) sheet_page = (sheet_page + 3) & 3;
    if (ed_kp_once(K_RBRACKET)) sheet_page = (sheet_page + 1) & 3;
    if (ed_kp_once(K_TAB)) overview = !overview;

    bool ctrl = ed_ctrl_held();
    if (ctrl && ed_kp_once(K_C) && sel_active && sel_w > 0 && sel_h > 0) {
        clip_w = sel_w; clip_h = sel_h;
        map_read_region(p8_rom(), sel_c, sel_r, sel_w, sel_h, clip);
        clip_full = true;
    }
    if (ctrl && ed_kp_once(K_X) && sel_active && sel_w > 0 && sel_h > 0) {
        clip_w = sel_w; clip_h = sel_h;
        map_read_region(p8_rom(), sel_c, sel_r, sel_w, sel_h, clip);
        clip_full = true;
        map_undo_push();
        for (int y = 0; y < sel_h; y++)
            for (int x = 0; x < sel_w; x++)
                map_set(p8_rom(), sel_c + x, sel_r + y, 0);
        mark_dirty();
    }
    if (ctrl && ed_kp_once(K_V) && clip_full) {
        map_undo_push();
        map_write_region(p8_rom(), cur_cx, cur_cy, clip_w, clip_h, clip);
        mark_dirty();
    }
    if (ctrl && ed_kp(K_Z)) map_undo_do();
    if (ctrl && ed_kp(K_Y)) map_undo_redo();

    if (!l_now) { sel_dragging = false; blk_dragging = false; }
    if (!l_now && !r_now) draw_stroke = false;
    prev_btn = btn;
}

static const p8_ed_module map_module = {
    .enter = map_enter, .leave = map_leave,
    .handle_input = map_input, .draw = map_draw,
};
const p8_ed_module *p8_editor_map_module(void) { return &map_module; }
