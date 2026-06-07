/*
 * PICO-8-style SFX editor (tab module). Task 3: pitch mode.
 *
 * Edits the cart ROM (p8_rom() + 0x3200) via p8_sfx_ops; preview syncs the
 * audio region into PICO-8 RAM and plays through the normal engine.
 *
 * Layout (y0-5 = shell tab bar):
 *   row1   y6-12   sfx <NN>  spd NNN  loop SS EE  play
 *   row2   y13-19  mode  w:0-7  fx:0-7  oct:N
 *   pitch  y22-85  32 cols x 4px, 1px per pitch step (0-63)
 *   vol    y92-107 32 cols, 2px per volume step (0-7)
 *   status y122-127
 */
#include "p8_editor_sfx.h"
#include "p8_editor_shell.h"
#include "p8_rom.h"
#include "p8_sfx_ops.h"
#include "p8_sfx.h"
#include "p8_api.h"
#include "gfx.h"
#include "input.h"

#include <stdio.h>
#include <string.h>

static int  cur_sfx   = 0;          /* 0-63 */
static int  cur_wave  = 0;          /* 0-7  */
static int  cur_fx    = 0;          /* 0-7  */
static int  cur_oct   = 2;          /* 0-4, tracker entry (Task 4) */
static bool tracker_mode = false;   /* Task 4 flips this */
static bool playing   = false;
static unsigned char prev_btn = 0;

/* tracker cursor */
static int trk_row = 0;     /* 0-31 */
static int trk_col = 0;     /* 0=note 1=wave 2=vol 3=fx */

static const char *note_names[12] =
    { "c ", "c#", "d ", "d#", "e ", "f ", "f#", "g ", "g#", "a ", "a#", "b " };

/* piano keys: HID code -> semitone offset from C at cur_oct */
typedef struct { unsigned char key; int semi; } piano_key;
static const piano_key piano[] = {
    { K_Z, 0 },  { K_S, 1 },  { K_X, 2 },  { K_D, 3 },  { K_C, 4 },
    { K_V, 5 },  { K_G, 6 },  { K_B, 7 },  { K_H, 8 },  { K_N, 9 },
    { K_J, 10 }, { K_M, 11 },
    { K_Q, 12 }, { K_2, 13 }, { K_W, 14 }, { K_3, 15 }, { K_E, 16 },
    { K_R, 17 }, { K_5, 18 }, { K_T, 19 }, { K_6, 20 }, { K_Y, 21 },
    { K_7, 22 }, { K_U, 23 },
};

/* waveform -> PICO-8 color (spec table) */
static const uint8_t wave_color[8] = { 12, 9, 10, 11, 14, 15, 8, 13 };

#define ROW1_Y   6
#define ROW2_Y   13
#define PITCH_Y  22
#define PITCH_H  64
#define VOL_Y    92
#define VOL_H    16
#define COL_W    4

static void sync_audio_ram(void) {
    uint8_t *mem = p8_get_memory();
    if (mem) memcpy(mem + 0x3100, p8_rom() + 0x3100, 0x1200);
}

static void mark_dirty(void) { p8_editor_shell_set_dirty(true); }

/* --- undo: snapshots of the audio region 0x3100-0x42FF --- */
#ifndef SFX_UNDO_DEPTH
#define SFX_UNDO_DEPTH 32
#endif
#define AUDIO_SNAP 0x1200
static uint8_t a_undo_buf[SFX_UNDO_DEPTH][AUDIO_SNAP];
static int a_undo_head = 0, a_undo_count = 0, a_redo_count = 0;

static void a_snap_capture(uint8_t *dst) { memcpy(dst, p8_rom() + 0x3100, AUDIO_SNAP); }
static void a_snap_restore(const uint8_t *src) { memcpy(p8_rom() + 0x3100, src, AUDIO_SNAP); }

void p8_sfx_undo_push(void) {
    a_snap_capture(a_undo_buf[a_undo_head]);
    a_undo_head = (a_undo_head + 1) % SFX_UNDO_DEPTH;
    if (a_undo_count < SFX_UNDO_DEPTH) a_undo_count++;
    a_redo_count = 0;
}
void p8_sfx_undo_do(void) {
    if (a_undo_count == 0) return;
    static uint8_t cur[AUDIO_SNAP];
    a_snap_capture(cur);
    a_undo_head = (a_undo_head + SFX_UNDO_DEPTH - 1) % SFX_UNDO_DEPTH;
    a_snap_restore(a_undo_buf[a_undo_head]);
    memcpy(a_undo_buf[a_undo_head], cur, AUDIO_SNAP);
    a_undo_count--; a_redo_count++;
    sync_audio_ram(); mark_dirty();
}
void p8_sfx_undo_redo(void) {
    if (a_redo_count == 0) return;
    static uint8_t cur[AUDIO_SNAP];
    a_snap_capture(cur);
    a_snap_restore(a_undo_buf[a_undo_head]);
    memcpy(a_undo_buf[a_undo_head], cur, AUDIO_SNAP);
    a_undo_head = (a_undo_head + 1) % SFX_UNDO_DEPTH;
    a_undo_count++; a_redo_count--;
    sync_audio_ram(); mark_dirty();
}

/* --- clipboard (whole sfx, 68 bytes) --- */
static uint8_t sfx_clip[68];
static bool sfx_clip_full = false;

static void preview_toggle(void) {
    if (playing) {
        p8_sfx_stop(-1);
        playing = false;
    } else {
        sync_audio_ram();
        p8_sfx_play(cur_sfx, -1, 0, 0);
        playing = true;
    }
}

static void set_sfx(int n) {
    if (n < 0) n = 0;
    if (n > 63) n = 63;
    if (n != cur_sfx && playing) { p8_sfx_stop(-1); playing = false; }
    cur_sfx = n;
}

void p8_editor_sfx_focus(int sfx) { set_sfx(sfx); }

void p8_editor_sfx_reset(void) {
    p8_sfx_stop(-1);
    playing = false;
    cur_sfx = 0;
    cur_wave = 0;
    cur_fx = 0;
    cur_oct = 2;
    tracker_mode = false;
    trk_row = 0;
    trk_col = 0;
    a_undo_count = a_redo_count = a_undo_head = 0;
    sfx_clip_full = false;
}

static void sfx_enter(void) {
    prev_btn = input_mouse_buttons();
    sync_audio_ram();
}

static void sfx_leave(void) {
    p8_sfx_stop(-1);
    playing = false;
}

/* ====================== input ====================== */

static void pitch_lane_edit(int mx, int my, bool erase) {
    int col = mx / COL_W;
    if (col < 0 || col > 31) return;
    p8_note n = sfx_note_get(p8_rom(), cur_sfx, col);
    if (erase) {
        if (n.volume == 0) return;
        n.volume = 0;
    } else {
        int pitch = (PITCH_Y + PITCH_H - 1) - my;     /* bottom = 0 */
        if (pitch < 0) pitch = 0;
        if (pitch > 63) pitch = 63;
        n.pitch = (uint8_t)pitch;
        n.wave = (uint8_t)cur_wave;
        n.effect = (uint8_t)cur_fx;
        if (n.volume == 0) n.volume = 5;
    }
    sfx_note_set(p8_rom(), cur_sfx, col, n);
    sync_audio_ram();
    mark_dirty();
}

static void vol_lane_edit(int mx, int my) {
    int col = mx / COL_W;
    if (col < 0 || col > 31) return;
    int vol = (VOL_Y + VOL_H - 1 - my) / 2;           /* 2px per step, bottom=0 */
    if (vol < 0) vol = 0;
    if (vol > 7) vol = 7;
    p8_note n = sfx_note_get(p8_rom(), cur_sfx, col);
    if (n.volume == vol) return;
    n.volume = (uint8_t)vol;
    sfx_note_set(p8_rom(), cur_sfx, col, n);
    sync_audio_ram();
    mark_dirty();
}

static void sfx_input(void) {
    unsigned char btn = input_mouse_buttons();
    bool l_now = (btn & 0x01) != 0;
    bool l_fresh = l_now && !(prev_btn & 0x01);
    bool r_now = (btn & 0x02) != 0;
    bool r_fresh = r_now && !(prev_btn & 0x02);
    int mx = input_mouse_x(), my = input_mouse_y();

    if (my <= 5) { prev_btn = btn; return; }          /* shell's tab bar */

    /* row1 controls (click) */
    if (l_fresh && my >= ROW1_Y && my < ROW2_Y) {
        if (mx >= 12 && mx < 20)  set_sfx(cur_sfx - 1);   /* < arrow */
        if (mx >= 32 && mx < 40)  set_sfx(cur_sfx + 1);   /* > arrow */
        /* speed: left-click +1, right handled below */
        if (mx >= 44 && mx < 64) {
            p8_sfx_undo_push();
            sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) + 1) & 0xFF);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 68 && mx < 80) {                        /* loop start +1 wrap 0-31 */
            p8_sfx_undo_push();
            sfx_loop_start_set(p8_rom(), cur_sfx, (sfx_loop_start_get(p8_rom(), cur_sfx) + 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 82 && mx < 94) {                        /* loop end +1 */
            p8_sfx_undo_push();
            sfx_loop_end_set(p8_rom(), cur_sfx, (sfx_loop_end_get(p8_rom(), cur_sfx) + 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 100 && mx < 116) preview_toggle();      /* play/stop */
    }
    /* right-click decrements on the same controls */
    if (r_fresh && my >= ROW1_Y && my < ROW2_Y) {
        if (mx >= 44 && mx < 64) {
            p8_sfx_undo_push();
            sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) - 1) & 0xFF);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 68 && mx < 80) {
            p8_sfx_undo_push();
            sfx_loop_start_set(p8_rom(), cur_sfx, (sfx_loop_start_get(p8_rom(), cur_sfx) - 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 82 && mx < 94) {
            p8_sfx_undo_push();
            sfx_loop_end_set(p8_rom(), cur_sfx, (sfx_loop_end_get(p8_rom(), cur_sfx) - 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
    }

    /* row2: mode toggle, wave picker, fx picker */
    if (l_fresh && my >= ROW2_Y && my < PITCH_Y) {
        if (mx >= 0 && mx < 24)  tracker_mode = !tracker_mode;
        if (mx >= 30 && mx < 62) cur_wave = (mx - 30) / 4;
        if (mx >= 72 && mx < 104) cur_fx = (mx - 72) / 4;
    }

    if (!tracker_mode && (l_fresh || r_fresh) &&
        ((my >= PITCH_Y && my < PITCH_Y + PITCH_H) ||
         (my >= VOL_Y && my < VOL_Y + VOL_H)))
        p8_sfx_undo_push();

    if (!tracker_mode) {
        /* pitch lane: left draw, right erase */
        if ((l_now || r_now) && my >= PITCH_Y && my < PITCH_Y + PITCH_H)
            pitch_lane_edit(mx, my, r_now && !l_now);
        /* volume lane */
        if (l_now && my >= VOL_Y && my < VOL_Y + VOL_H)
            vol_lane_edit(mx, my);
    } else {
        /* tracker: click to move the cell cursor */
        if (l_fresh && my >= PITCH_Y && my < 118) {
            int half = mx / 64;
            int r = (my - PITCH_Y) / 6;
            if (r >= 0 && r < 16) trk_row = half * 16 + r;
            int lx = mx - (2 + half * 64);
            if (lx >= 12 && lx < 32)      trk_col = 0;
            else if (lx >= 32 && lx < 40) trk_col = 1;
            else if (lx >= 40 && lx < 48) trk_col = 2;
            else if (lx >= 48 && lx < 60) trk_col = 3;
        }
    }

    /* keyboard */
    bool ctrl = ed_ctrl_held();
    if (ed_kp_once(K_SPACE)) preview_toggle();
    if (ed_kp_once(K_TAB)) tracker_mode = !tracker_mode;

    if (!tracker_mode) {
        if (ed_kp(K_Q)) set_sfx(cur_sfx - 1);
        if (ed_kp(K_W)) set_sfx(cur_sfx + 1);
        if (ed_kp(K_MINUS))  { p8_sfx_undo_push(); sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) - 1) & 0xFF); sync_audio_ram(); mark_dirty(); }
        if (ed_kp(K_EQUALS)) { p8_sfx_undo_push(); sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) + 1) & 0xFF); sync_audio_ram(); mark_dirty(); }
    } else {
        if (ed_kp(K_MINUS))  set_sfx(cur_sfx - 1);
        if (ed_kp(K_EQUALS)) set_sfx(cur_sfx + 1);
        if (ed_kp(K_LBRACKET)) { p8_sfx_undo_push(); sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) - 1) & 0xFF); sync_audio_ram(); mark_dirty(); }
        if (ed_kp(K_RBRACKET)) { p8_sfx_undo_push(); sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) + 1) & 0xFF); sync_audio_ram(); mark_dirty(); }

        /* cursor */
        if (ed_kp(K_UP))    trk_row = (trk_row + 31) & 31;
        if (ed_kp(K_DOWN))  trk_row = (trk_row + 1) & 31;
        if (ed_kp(K_LEFT))  trk_col = (trk_col + 3) & 3;
        if (ed_kp(K_RIGHT)) trk_col = (trk_col + 1) & 3;
        if (ed_kp_once(K_COMMA)  && cur_oct > 0) cur_oct--;
        if (ed_kp_once(K_PERIOD) && cur_oct < 4) cur_oct++;

        if (!ctrl) {
            if (trk_col == 0) {
                /* piano entry: set note at cursor, advance row */
                for (unsigned i = 0; i < sizeof(piano)/sizeof(piano[0]); i++) {
                    if (ed_kp_once(piano[i].key)) {
                        p8_sfx_undo_push();
                        int pitch = cur_oct * 12 + piano[i].semi;
                        if (pitch > 63) pitch = 63;
                        p8_note n = sfx_note_get(p8_rom(), cur_sfx, trk_row);
                        n.pitch = (uint8_t)pitch;
                        n.wave = (uint8_t)cur_wave;
                        n.effect = (uint8_t)cur_fx;
                        if (n.volume == 0) n.volume = 5;
                        sfx_note_set(p8_rom(), cur_sfx, trk_row, n);
                        sync_audio_ram(); mark_dirty();
                        trk_row = (trk_row + 1) & 31;
                        break;
                    }
                }
            } else {
                /* digits 1-8 edit the wave/vol/fx column under the cursor (value 0-7) */
                static const unsigned char digits[8] =
                    { K_1, K_2, K_3, K_4, K_5, K_6, K_7, K_8 };
                for (int d = 0; d < 8; d++) {
                    if (ed_kp_once(digits[d])) {
                        p8_sfx_undo_push();
                        p8_note n = sfx_note_get(p8_rom(), cur_sfx, trk_row);
                        int v = d; /* keys 1-8 -> values 0-7 */
                        if (trk_col == 1) n.wave = (uint8_t)v;
                        if (trk_col == 2) n.volume = (uint8_t)v;
                        if (trk_col == 3) n.effect = (uint8_t)v;
                        sfx_note_set(p8_rom(), cur_sfx, trk_row, n);
                        sync_audio_ram(); mark_dirty();
                        break;
                    }
                }
            }
            if (ed_kp_once(K_DEL)) {
                p8_sfx_undo_push();
                p8_note n = sfx_note_get(p8_rom(), cur_sfx, trk_row);
                n.volume = 0;
                sfx_note_set(p8_rom(), cur_sfx, trk_row, n);
                sync_audio_ram(); mark_dirty();
            }
        }
    }

    /* clipboard (whole sfx) + undo/redo — work in both modes */
    if (ctrl && ed_kp_once(K_C)) {
        memcpy(sfx_clip, p8_rom() + 0x3200 + cur_sfx * 68, 68);
        sfx_clip_full = true;
    }
    if (ctrl && ed_kp_once(K_V) && sfx_clip_full) {
        p8_sfx_undo_push();
        memcpy(p8_rom() + 0x3200 + cur_sfx * 68, sfx_clip, 68);
        sync_audio_ram(); mark_dirty();
    }
    if (ctrl && ed_kp(K_Z)) p8_sfx_undo_do();
    if (ctrl && ed_kp(K_Y)) p8_sfx_undo_redo();

    prev_btn = btn;
}

/* ====================== draw ====================== */

static void draw_controls(void) {
    char buf[40];
    gfx_rectfill(0, ROW1_Y, 127, PITCH_Y - 2, 5);
    snprintf(buf, sizeof(buf), "sfx");
    gfx_print_w(buf, 1, ROW1_Y, 7, 4);
    gfx_print_w("<", 13, ROW1_Y, 10, 4);
    snprintf(buf, sizeof(buf), "%02d", cur_sfx);
    gfx_print_w(buf, 21, ROW1_Y, 10, 4);
    gfx_print_w(">", 33, ROW1_Y, 10, 4);
    snprintf(buf, sizeof(buf), "sp%03d", sfx_speed_get(p8_rom(), cur_sfx));
    gfx_print_w(buf, 44, ROW1_Y, 7, 4);
    snprintf(buf, sizeof(buf), "%02d %02d",
             sfx_loop_start_get(p8_rom(), cur_sfx),
             sfx_loop_end_get(p8_rom(), cur_sfx));
    gfx_print_w(buf, 68, ROW1_Y, 7, 4);
    gfx_rectfill(100, ROW1_Y, 115, ROW1_Y + 5, playing ? 8 : 3);
    gfx_print_w(playing ? "stop" : "play", 100, ROW1_Y, 7, 4);

    gfx_print_w(tracker_mode ? "trk" : "pitch", 1, ROW2_Y, 7, 4);
    for (int w = 0; w < 8; w++) {
        int x0 = 30 + w * 4;
        gfx_rectfill(x0, ROW2_Y, x0 + 3, ROW2_Y + 5, wave_color[w]);
        if (w == cur_wave) gfx_rect(x0, ROW2_Y, x0 + 3, ROW2_Y + 5, 7);
    }
    gfx_print_w("fx", 64, ROW2_Y, 6, 4);
    for (int f = 0; f < 8; f++) {
        int x0 = 72 + f * 4;
        gfx_rectfill(x0, ROW2_Y, x0 + 3, ROW2_Y + 5, f == cur_fx ? 9 : 1);
        char d[2] = { (char)('0' + f), 0 };
        gfx_print_w(d, x0, ROW2_Y, f == cur_fx ? 0 : 6, 4);
    }
    snprintf(buf, sizeof(buf), "o%d", cur_oct);
    gfx_print_w(buf, 110, ROW2_Y, 6, 4);
}

static void draw_pitch_mode(void) {
    gfx_rectfill(0, PITCH_Y, 127, PITCH_Y + PITCH_H - 1, 0);
    gfx_rectfill(0, VOL_Y, 127, VOL_Y + VOL_H - 1, 1);
    for (int c = 0; c < 32; c++) {
        p8_note n = sfx_note_get(p8_rom(), cur_sfx, c);
        int x0 = c * COL_W;
        if (n.volume > 0) {
            int h = n.pitch + 1;
            int color = n.custom ? 7 : wave_color[n.wave];
            gfx_rectfill(x0, PITCH_Y + PITCH_H - h, x0 + COL_W - 2,
                         PITCH_Y + PITCH_H - 1, color);
            gfx_rectfill(x0, VOL_Y + VOL_H - n.volume * 2,
                         x0 + COL_W - 2, VOL_Y + VOL_H - 1, 6);
        }
    }
    /* loop markers */
    int ls = sfx_loop_start_get(p8_rom(), cur_sfx);
    int le = sfx_loop_end_get(p8_rom(), cur_sfx);
    if (ls != 0 || le != 0) {
        gfx_line(ls * COL_W, PITCH_Y, ls * COL_W, PITCH_Y + PITCH_H - 1, 11);
        gfx_line(le * COL_W, PITCH_Y, le * COL_W, PITCH_Y + PITCH_H - 1, 8);
    }
    /* playhead */
    if (playing) {
        int ch = -1;
        for (int i = 0; i < 4; i++)
            if (p8_sfx_get_current(i) == cur_sfx) { ch = i; break; }
        if (ch >= 0) {
            int note = p8_sfx_get_note(ch);
            if (note >= 0 && note < 32) {
                int x = note * COL_W;
                gfx_line(x, PITCH_Y, x, VOL_Y + VOL_H - 1, 7);
            }
        } else {
            playing = false;        /* sound finished */
        }
    }
}

static void draw_tracker_mode(void) {
    gfx_rectfill(0, PITCH_Y, 127, 118, 0);
    for (int half = 0; half < 2; half++) {
        int x0 = 2 + half * 64;
        for (int r = 0; r < 16; r++) {
            int idx = half * 16 + r;
            int y = PITCH_Y + r * 6;
            p8_note n = sfx_note_get(p8_rom(), cur_sfx, idx);
            bool cur = (idx == trk_row);
            if (cur) gfx_rectfill(x0 - 2, y, x0 + 58, y + 5, 1);
            int fg = cur ? 7 : 6;
            char buf[8];
            snprintf(buf, sizeof(buf), "%02d", idx);
            gfx_print_w(buf, x0, y, fg, 4);
            if (n.volume == 0) {
                gfx_print_w("--", x0 + 12, y, 5, 4);
                gfx_print_w("-",  x0 + 32, y, 5, 4);
                gfx_print_w("-",  x0 + 40, y, 5, 4);
                gfx_print_w("-",  x0 + 48, y, 5, 4);
            } else {
                snprintf(buf, sizeof(buf), "%s%d", note_names[n.pitch % 12], n.pitch / 12);
                gfx_print_w(buf, x0 + 12, y, fg, 4);
                snprintf(buf, sizeof(buf), "%d", n.wave);
                gfx_print_w(buf, x0 + 32, y, fg, 4);
                snprintf(buf, sizeof(buf), "%d", n.volume);
                gfx_print_w(buf, x0 + 40, y, fg, 4);
                snprintf(buf, sizeof(buf), "%d", n.effect);
                gfx_print_w(buf, x0 + 48, y, fg, 4);
            }
            if (cur) {
                static const int col_x[4] = { 12, 32, 40, 48 };
                static const int col_w[4] = { 16, 4, 4, 4 };
                gfx_rect(x0 + col_x[trk_col] - 1, y - 1,
                         x0 + col_x[trk_col] + col_w[trk_col], y + 5, 10);
            }
        }
    }
    /* playhead row highlight */
    if (playing) {
        for (int i = 0; i < 4; i++) {
            if (p8_sfx_get_current(i) == cur_sfx) {
                int note = p8_sfx_get_note(i);
                if (note >= 0 && note < 32) {
                    int half = note / 16, r = note % 16;
                    gfx_rect(half * 64, PITCH_Y + r * 6 - 1,
                             half * 64 + 63, PITCH_Y + r * 6 + 5, 7);
                }
                break;
            }
        }
    }
}

static void sfx_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 5);
    draw_controls();
    if (!tracker_mode) {
        draw_pitch_mode();
    } else {
        draw_tracker_mode();
    }
    gfx_rectfill(0, 120, 127, 127, 2);
    char st[20];
    snprintf(st, sizeof(st), "sfx %02d", cur_sfx);
    gfx_print_w(st, 1, 122, 7, 4);
}

static const p8_ed_module sfx_module = {
    .enter = sfx_enter, .leave = sfx_leave,
    .handle_input = sfx_input, .draw = sfx_draw,
};
const p8_ed_module *p8_editor_sfx_module(void) { return &sfx_module; }
