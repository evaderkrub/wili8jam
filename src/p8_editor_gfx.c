/*
 * PICO-8-style sprite editor (tab module).
 *
 * Edits the sprite-sheet region of the cart ROM (p8_rom() bytes
 * 0x0000-0x1FFF) and the flag region (0x3000-0x30FF) directly.
 *
 * Layout (128x128, y0-5 is the shell's tab bar):
 *   canvas    x 8..71,  y 12..75   (64x64 px)
 *   tools     x 8..71,  y 78..85   (4 icons, 14px apart)
 *   palette   x 80..111, y 12..43  (4x4 grid of 8px cells)
 *   sprite #  x 80,     y 46
 *   flags     x 80..,   y 54       (8 dots, 6px apart)
 *   page tabs x 96..,   y 84..87   (4 tabs)
 *   sheet     x 0..127, y 88..119  (16x4 sprites at 1:1)
 *   status    y 122..127
 */
#include "p8_editor_gfx.h"
#include "p8_editor_shell.h"
#include "p8_rom.h"
#include "p8_sheet_ops.h"
#include "gfx.h"
#include "input.h"

#include <stdio.h>
#include <string.h>

#define SHEET()         (p8_rom())            /* sprite sheet at rom+0 */
#define FLAGS(i)        (p8_rom()[0x3000 + (i)])

enum { TOOL_PENCIL, TOOL_FILL, TOOL_SELECT, TOOL_PAN, TOOL_COUNT };

/* --- state --- */
static int  cur_spr   = 0;          /* 0..255 */
static int  cur_color = 7;
static int  cur_tool  = TOOL_PENCIL;
static int  zoom      = 1;          /* 1/2/4 sprite cells (8/16/32 px) */
static int  view_x    = 0, view_y = 0;   /* sheet px of canvas top-left */
static int  sheet_page = 0;         /* 0..3 */

/* selection (sheet px coords) */
static bool sel_active = false;
static int  sel_x, sel_y, sel_w, sel_h;
static bool sel_dragging = false;
static int  drag_x0, drag_y0;

/* selection move: picked-up pixels being dragged */
static bool    sel_moving = false;
static uint8_t sel_pick[32 * 32];
static int     pick_w, pick_h;
static int     move_off_x, move_off_y;   /* grab offset within the selection */

/* pan anchor: screen coords + view snapshot at press */
static int pan_mx0, pan_my0, pan_vx0, pan_vy0;

/* clipboard — used from Task 7 onward; declared now for the struct layout */
static uint8_t clip_px[32 * 32];
static int clip_w = 0, clip_h = 0;

/* mouse edge state */
static unsigned char prev_btn = 0;

/* full-screen sheet view (Tab toggle) */
static bool fullscreen_sheet = false;
static int  fs_scroll = 0;          /* hidden rows: 0..6 (128 sheet rows, 122 visible) */

static void mark_dirty(void);   /* forward decl — defined after geometry */
static void set_sprite(int idx); /* forward decl — used by p8_editor_gfx_reset */

/* --- undo: snapshots of sheet (0x2000) + flags (0x100) ---
 * ~264 KB static on the host; device builds shrink via -DUNDO_DEPTH=4.
 * cur[] in undo_do/undo_redo is declared static (not on stack) to keep
 * stack usage small on device targets — safe because the editor is
 * single-threaded. */
#ifndef UNDO_DEPTH
#define UNDO_DEPTH 32
#endif
#define SNAP_SIZE  (0x2000 + 0x100)
static uint8_t undo_buf[UNDO_DEPTH][SNAP_SIZE];
static int undo_head = 0;   /* next write slot */
static int undo_count = 0;  /* valid entries behind head */
static int redo_count = 0;

static void snap_capture(uint8_t *dst) {
    memcpy(dst, p8_rom(), 0x2000);
    memcpy(dst + 0x2000, p8_rom() + 0x3000, 0x100);
}
static void snap_restore(const uint8_t *src) {
    memcpy(p8_rom(), src, 0x2000);
    memcpy(p8_rom() + 0x3000, src + 0x2000, 0x100);
}

/* push BEFORE a mutating operation */
static void undo_push(void) {
    snap_capture(undo_buf[undo_head]);
    undo_head = (undo_head + 1) % UNDO_DEPTH;
    if (undo_count < UNDO_DEPTH) undo_count++;
    redo_count = 0;
}

static void undo_do(void) {
    if (undo_count == 0) return;
    static uint8_t cur[SNAP_SIZE];
    snap_capture(cur);
    undo_head = (undo_head + UNDO_DEPTH - 1) % UNDO_DEPTH;
    snap_restore(undo_buf[undo_head]);
    memcpy(undo_buf[undo_head], cur, SNAP_SIZE);
    undo_count--;
    redo_count++;
    mark_dirty();
}

static void undo_redo(void) {
    if (redo_count == 0) return;
    static uint8_t cur[SNAP_SIZE];
    snap_capture(cur);
    snap_restore(undo_buf[undo_head]);
    memcpy(undo_buf[undo_head], cur, SNAP_SIZE);
    undo_head = (undo_head + 1) % UNDO_DEPTH;
    undo_count++;
    redo_count--;
    mark_dirty();
}

void p8_editor_gfx_reset(void) {
    undo_count = 0;
    redo_count = 0;
    undo_head = 0;
    sel_active = false;
    sel_dragging = false;
    sel_moving = false;
    clip_w = clip_h = 0;
    set_sprite(0);
    fullscreen_sheet = false;
}

/* --- geometry helpers --- */
#define CANVAS_X 8
#define CANVAS_Y 12
#define CANVAS_PX 64
#define SHEET_Y  88

static int view_size(void) { return 8 * zoom; }          /* px shown */
static int cell_px(void)   { return CANVAS_PX / view_size(); }

static void clamp_view(void) {
    int vs = view_size();
    if (view_x < 0) view_x = 0;
    if (view_y < 0) view_y = 0;
    if (view_x > 128 - vs) view_x = 128 - vs;
    if (view_y > 128 - vs) view_y = 128 - vs;
}

static void set_sprite(int idx) {
    if (idx < 0) idx = 0;
    if (idx > 255) idx = 255;
    /* drop any in-progress move: stamp picked pixels at current position */
    if (sel_moving) {
        sheet_write_region(SHEET(), sel_x, sel_y, pick_w, pick_h, sel_pick);
        sel_moving = false;
    }
    cur_spr = idx;
    view_x = (idx % 16) * 8;
    view_y = (idx / 16) * 8;
    clamp_view();
    sheet_page = (idx / 64) & 3;
    sel_active = false;
}

/* canvas px -> sheet px; returns false if outside the canvas */
static bool canvas_hit(int mx, int my, int *sx, int *sy) {
    if (mx < CANVAS_X || mx >= CANVAS_X + CANVAS_PX) return false;
    if (my < CANVAS_Y || my >= CANVAS_Y + CANVAS_PX) return false;
    int cp = cell_px();
    *sx = view_x + (mx - CANVAS_X) / cp;
    *sy = view_y + (my - CANVAS_Y) / cp;
    return true;
}

static void mark_dirty(void) { p8_editor_shell_set_dirty(true); }

static void gfx_ed_enter(void) {
    prev_btn = input_mouse_buttons();
}

/* ====================== input ====================== */

static void handle_canvas_press(int sx, int sy, bool fresh_press) {
    switch (cur_tool) {
    case TOOL_PENCIL:
        if (sheet_get(SHEET(), sx, sy) != cur_color) {
            sheet_set(SHEET(), sx, sy, cur_color);
            mark_dirty();
        }
        break;
    case TOOL_FILL:
        if (fresh_press) {
            int vs = view_size();
            sheet_fill(SHEET(), view_x, view_y, vs, vs, sx, sy, cur_color);
            mark_dirty();
        }
        break;
    case TOOL_SELECT:
        if (fresh_press) {
            if (sel_active &&
                sx >= sel_x && sx < sel_x + sel_w &&
                sy >= sel_y && sy < sel_y + sel_h) {
                /* pick up the selection: cut it from the sheet and drag */
                undo_push();
                pick_w = sel_w > 32 ? 32 : sel_w;
                pick_h = sel_h > 32 ? 32 : sel_h;
                sheet_read_region(SHEET(), sel_x, sel_y, pick_w, pick_h, sel_pick);
                for (int y = 0; y < pick_h; y++)
                    for (int x = 0; x < pick_w; x++)
                        sheet_set(SHEET(), sel_x + x, sel_y + y, 0);
                move_off_x = sx - sel_x;
                move_off_y = sy - sel_y;
                sel_moving = true;
                mark_dirty();
            } else {
                drag_x0 = sx; drag_y0 = sy;
                sel_dragging = true;
            }
        }
        if (sel_moving) {
            sel_x = sx - move_off_x;
            sel_y = sy - move_off_y;
        } else if (sel_dragging) {
            sel_x = drag_x0 < sx ? drag_x0 : sx;
            sel_y = drag_y0 < sy ? drag_y0 : sy;
            sel_w = (drag_x0 < sx ? sx - drag_x0 : drag_x0 - sx) + 1;
            sel_h = (drag_y0 < sy ? sy - drag_y0 : drag_y0 - sy) + 1;
            if (sel_w > 32) sel_w = 32;
            if (sel_h > 32) sel_h = 32;
            sel_active = true;
        }
        break;
    }
}

static void gfx_ed_input(void) {
    if (ed_kp_once(K_TAB)) fullscreen_sheet = !fullscreen_sheet;
    if (fullscreen_sheet) {
        /* Full sheet at 1:1 in y 6..127 (122 of 128 rows visible; wheel
           scrolls the hidden band). Pencil edits at 1:1; any other tool
           click selects that sprite and returns to the normal view. */
        unsigned char btn2 = input_mouse_buttons();
        bool l_now2 = (btn2 & 0x01) != 0;
        bool l_fresh2 = l_now2 && !(prev_btn & 0x01);
        int mx2 = input_mouse_x(), my2 = input_mouse_y();
        if (l_now2 && my2 >= 6) {
            int sx2 = mx2, sy2 = my2 - 6 + fs_scroll;
            if (cur_tool == TOOL_PENCIL) {
                if (l_fresh2) undo_push();
                if (sheet_get(SHEET(), sx2, sy2) != cur_color) {
                    sheet_set(SHEET(), sx2, sy2, cur_color);
                    mark_dirty();
                }
            } else if (l_fresh2) {
                set_sprite((sy2 / 8) * 16 + (sx2 / 8));
                fullscreen_sheet = false;
            }
        }
        int wz2 = input_mouse_wheel();
        fs_scroll -= wz2 * 8;
        if (fs_scroll < 0) fs_scroll = 0;
        if (fs_scroll > 6) fs_scroll = 6;
        bool ctrl2 = ed_ctrl_held();
        if (ctrl2 && ed_kp(K_Z)) undo_do();
        if (ctrl2 && ed_kp(K_Y)) undo_redo();
        prev_btn = btn2;
        return;                              /* swallow normal input */
    }

    unsigned char btn = input_mouse_buttons();
    bool l_now = (btn & 0x01) != 0;
    bool l_fresh = l_now && !(prev_btn & 0x01);
    bool r_fresh = (btn & 0x02) && !(prev_btn & 0x02);
    int mx = input_mouse_x(), my = input_mouse_y();
    int sx, sy;

    /* the shell owns y<=5 (tab bar) — never react to clicks there */
    if (my <= 5) { prev_btn = btn; return; }

    /* right-click on canvas: eyedropper, any tool */
    if (r_fresh && canvas_hit(mx, my, &sx, &sy))
        cur_color = sheet_get(SHEET(), sx, sy);

    if (l_now && cur_tool == TOOL_PAN && canvas_hit(mx, my, &sx, &sy)) {
        if (l_fresh) {
            pan_mx0 = mx; pan_my0 = my;
            pan_vx0 = view_x; pan_vy0 = view_y;
        } else {
            int cp = cell_px();
            view_x = pan_vx0 - (mx - pan_mx0) / cp;
            view_y = pan_vy0 - (my - pan_my0) / cp;
            clamp_view();
        }
    } else if (l_now && canvas_hit(mx, my, &sx, &sy)) {
        if (l_fresh && (cur_tool == TOOL_PENCIL || cur_tool == TOOL_FILL)) undo_push();
        handle_canvas_press(sx, sy, l_fresh);
    } else if (l_fresh) {
        /* palette */
        if (mx >= 80 && mx < 112 && my >= 12 && my < 44) {
            int col = (mx - 80) / 8, row = (my - 12) / 8;
            cur_color = row * 4 + col;
        }
        /* tools */
        if (my >= 78 && my <= 85 && mx >= CANVAS_X && mx < CANVAS_X + TOOL_COUNT * 14) {
            cur_tool = (mx - CANVAS_X) / 14;
        }
        /* flags */
        if (my >= 54 && my <= 60 && mx >= 80 && mx < 80 + 8 * 6) {
            int f = (mx - 80) / 6;
            undo_push();
            FLAGS(cur_spr) ^= (unsigned char)(1 << f);
            mark_dirty();
        }
        /* page tabs */
        if (my >= 84 && my <= 87 && mx >= 96) {
            int pg = (mx - 96) / 8;
            if (pg >= 0 && pg < 4) {
                sheet_page = pg;
                set_sprite(pg * 64 + (cur_spr % 64));
            }
        }
        /* sheet click: jump to sprite */
        if (my >= SHEET_Y && my < SHEET_Y + 32) {
            int col = mx / 8;
            int row = (my - SHEET_Y) / 8;
            set_sprite(sheet_page * 64 + row * 16 + col);
        }
    }

    if (!l_now) {
        if (sel_moving) {
            sheet_write_region(SHEET(), sel_x, sel_y, pick_w, pick_h, sel_pick);
            sel_moving = false;
            mark_dirty();
        }
        sel_dragging = false;
    }

    /* wheel zoom */
    int wz = input_mouse_wheel();
    if (wz > 0 && zoom > 1) { zoom >>= 1; clamp_view(); }
    if (wz < 0 && zoom < 4) { zoom <<= 1; clamp_view(); }

    /* --- keyboard --- */
    bool ctrl = ed_ctrl_held(), shift = ed_shift_held();

    /* while a move is in flight, region ops would act on the cut (empty) area;
       skip the entire keyboard block until the move is stamped on release */
    if (!sel_moving) {

    /* region for ops: the selection, else the whole current view */
    int rx = sel_active ? sel_x : view_x;
    int ry = sel_active ? sel_y : view_y;
    int rw = sel_active ? sel_w : view_size();
    int rh = sel_active ? sel_h : view_size();

    if (ctrl && ed_kp_once(K_C)) {              /* copy — no mutation, no push */
        clip_w = rw > 32 ? 32 : rw;
        clip_h = rh > 32 ? 32 : rh;
        sheet_read_region(SHEET(), rx, ry, clip_w, clip_h, clip_px);
    }
    if (ctrl && ed_kp_once(K_X)) {              /* cut = copy + clear */
        clip_w = rw > 32 ? 32 : rw;
        clip_h = rh > 32 ? 32 : rh;
        sheet_read_region(SHEET(), rx, ry, clip_w, clip_h, clip_px);
        undo_push();
        for (int y = 0; y < clip_h; y++)
            for (int x = 0; x < clip_w; x++)
                sheet_set(SHEET(), rx + x, ry + y, 0);
        mark_dirty();
    }
    /* K_V is dual-bound: Ctrl+V = paste, plain V = flip-y.
       The if/else-if ensures exactly one branch consumes khold[K_V] per frame,
       preventing the modifier-race where releasing Ctrl while holding V would
       fire flip-y on subsequent repeat ticks. */
    if (ctrl && ed_kp_once(K_V)) {          /* paste at selection/view origin */
        if (clip_w > 0) {
            undo_push();
            sheet_write_region(SHEET(), rx, ry, clip_w, clip_h, clip_px);
            mark_dirty();
        }
    } else if (!ctrl && ed_kp_once(K_V)) {  /* flip-y */
        undo_push();
        sheet_flip_y(SHEET(), rx, ry, rw, rh);
        mark_dirty();
    }

    if (!ctrl && ed_kp_once(K_F)) { undo_push(); sheet_flip_x(SHEET(), rx, ry, rw, rh); mark_dirty(); }
    if (!ctrl && ed_kp_once(K_R)) { undo_push(); sheet_rot90 (SHEET(), rx, ry, rw, rh); mark_dirty(); }

    if (shift) {
        if (ed_kp(K_LEFT))  { undo_push(); sheet_shift(SHEET(), rx, ry, rw, rh, -1, 0); mark_dirty(); }
        if (ed_kp(K_RIGHT)) { undo_push(); sheet_shift(SHEET(), rx, ry, rw, rh,  1, 0); mark_dirty(); }
        if (ed_kp(K_UP))    { undo_push(); sheet_shift(SHEET(), rx, ry, rw, rh, 0, -1); mark_dirty(); }
        if (ed_kp(K_DOWN))  { undo_push(); sheet_shift(SHEET(), rx, ry, rw, rh, 0,  1); mark_dirty(); }
    }

    if (ed_kp(K_Q)) set_sprite(cur_spr - 1);
    if (ed_kp(K_W)) set_sprite(cur_spr + 1);

    if (ctrl && ed_kp(K_Z)) undo_do();
    if (ctrl && ed_kp(K_Y)) undo_redo();

    } /* end !sel_moving keyboard guard */

    prev_btn = btn;
}

/* ====================== draw ====================== */

static void draw_canvas(void) {
    int cp = cell_px(), vs = view_size();
    for (int y = 0; y < vs; y++) {
        for (int x = 0; x < vs; x++) {
            int c = sheet_get(SHEET(), view_x + x, view_y + y);
            int px = CANVAS_X + x * cp, py = CANVAS_Y + y * cp;
            if (c == 0) {
                int chk = ((x + y) & 1) ? 0 : 1;     /* checkboard for color 0 */
                gfx_rectfill(px, py, px + cp - 1, py + cp - 1, chk);
            } else {
                gfx_rectfill(px, py, px + cp - 1, py + cp - 1, c);
            }
        }
    }
    gfx_rect(CANVAS_X - 1, CANVAS_Y - 1, CANVAS_X + CANVAS_PX, CANVAS_Y + CANVAS_PX, 0);
    if (sel_moving) {
        int cp3 = cell_px();
        for (int y = 0; y < pick_h; y++)
            for (int x = 0; x < pick_w; x++) {
                int sxp = sel_x + x, syp = sel_y + y;
                if (sxp < view_x || sxp >= view_x + view_size()) continue;
                if (syp < view_y || syp >= view_y + view_size()) continue;
                int px = CANVAS_X + (sxp - view_x) * cp3;
                int py = CANVAS_Y + (syp - view_y) * cp3;
                gfx_rectfill(px, py, px + cp3 - 1, py + cp3 - 1, sel_pick[y * pick_w + x]);
            }
    }
    if (sel_active) {
        int cp2 = cell_px();
        int x0 = CANVAS_X + (sel_x - view_x) * cp2;
        int y0 = CANVAS_Y + (sel_y - view_y) * cp2;
        gfx_rect(x0, y0, x0 + sel_w * cp2 - 1, y0 + sel_h * cp2 - 1, 7);
    }
}

static void draw_sidebar(void) {
    for (int i = 0; i < 16; i++) {
        int px = 80 + (i % 4) * 8, py = 12 + (i / 4) * 8;
        gfx_rectfill(px, py, px + 7, py + 7, i);
        if (i == cur_color) gfx_rect(px, py, px + 7, py + 7, 7);
    }
    gfx_rect(79, 11, 112, 44, 0);
    char num[8];
    snprintf(num, sizeof(num), "%03d", cur_spr);
    gfx_print_w(num, 80, 46, 7, 4);
    for (int f = 0; f < 8; f++) {
        int fx = 80 + f * 6;
        int on = (FLAGS(cur_spr) >> f) & 1;
        gfx_circfill(fx + 2, 57, 2, on ? (8 + f) : 5);
    }
}

static void draw_tools(void) {
    static const char *icons[TOOL_COUNT] = { "p", "f", "s", "h" };
    for (int t = 0; t < TOOL_COUNT; t++) {
        int x0 = CANVAS_X + t * 14;
        gfx_rectfill(x0, 78, x0 + 12, 85, t == cur_tool ? 8 : 5);
        gfx_print_w(icons[t], x0 + 4, 79, 7, 4);
    }
}

static void draw_sheet(void) {
    for (int pg = 0; pg < 4; pg++) {
        int x0 = 96 + pg * 8;
        gfx_rectfill(x0, 84, x0 + 6, 87, pg == sheet_page ? 8 : 5);
    }
    int base_y = sheet_page * 32;
    for (int y = 0; y < 32; y++)
        for (int x = 0; x < 128; x++)
            gfx_pset(x, SHEET_Y + y, sheet_get(SHEET(), x, base_y + y));
    if (cur_spr / 64 == sheet_page) {
        int r = (cur_spr % 64) / 16, c = cur_spr % 16;
        gfx_rect(c * 8, SHEET_Y + r * 8, c * 8 + 7, SHEET_Y + r * 8 + 7, 7);
    }
}

static void gfx_ed_draw(void) {
    if (fullscreen_sheet) {
        for (int y = 0; y < 122; y++)
            for (int x = 0; x < 128; x++)
                gfx_pset(x, 6 + y, sheet_get(SHEET(), x, y + fs_scroll));
        return;
    }
    gfx_rectfill(0, 6, 127, 127, 5);    /* grey workspace */
    draw_canvas();
    draw_tools();
    draw_sidebar();
    draw_sheet();
    gfx_rectfill(0, 120, 127, 127, 2);
    char st[32];
    snprintf(st, sizeof(st), "%dx%d", view_size(), view_size());
    gfx_print_w(st, 1, 122, 7, 4);
}

static void noop2(void) {}
static const p8_ed_module gfx_module = {
    .enter = gfx_ed_enter, .leave = noop2,
    .handle_input = gfx_ed_input, .draw = gfx_ed_draw,
};
const p8_ed_module *p8_editor_gfx_module(void) { return &gfx_module; }
