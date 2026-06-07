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
    /* undo ring cleared in Task 5 */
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
    int vol = (VOL_Y + VOL_H - 1 - my) / 2 + 1;       /* bottom row = 1 */
    if (my >= VOL_Y + VOL_H - 2) vol = 0;             /* bottom 2px = 0 */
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
    int mx = input_mouse_x(), my = input_mouse_y();

    if (my <= 5) { prev_btn = btn; return; }          /* shell's tab bar */

    /* row1 controls (click) */
    if (l_fresh && my >= ROW1_Y && my < ROW2_Y) {
        if (mx >= 12 && mx < 20)  set_sfx(cur_sfx - 1);   /* < arrow */
        if (mx >= 32 && mx < 40)  set_sfx(cur_sfx + 1);   /* > arrow */
        /* speed: left-click +1, right handled below */
        if (mx >= 44 && mx < 64) {
            sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) + 1) & 0xFF);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 68 && mx < 80) {                        /* loop start +1 wrap 0-31 */
            sfx_loop_start_set(p8_rom(), cur_sfx, (sfx_loop_start_get(p8_rom(), cur_sfx) + 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 82 && mx < 94) {                        /* loop end +1 */
            sfx_loop_end_set(p8_rom(), cur_sfx, (sfx_loop_end_get(p8_rom(), cur_sfx) + 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 100 && mx < 116) preview_toggle();      /* play/stop */
    }
    /* right-click decrements on the same controls */
    if ((r_now && !(prev_btn & 0x02)) && my >= ROW1_Y && my < ROW2_Y) {
        if (mx >= 44 && mx < 64) {
            sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) - 1) & 0xFF);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 68 && mx < 80) {
            sfx_loop_start_set(p8_rom(), cur_sfx, (sfx_loop_start_get(p8_rom(), cur_sfx) - 1) & 31);
            sync_audio_ram(); mark_dirty();
        }
        if (mx >= 82 && mx < 94) {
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

    if (!tracker_mode) {
        /* pitch lane: left draw, right erase */
        if ((l_now || r_now) && my >= PITCH_Y && my < PITCH_Y + PITCH_H)
            pitch_lane_edit(mx, my, r_now && !l_now);
        /* volume lane */
        if (l_now && my >= VOL_Y && my < VOL_Y + VOL_H)
            vol_lane_edit(mx, my);
    }

    /* keyboard (both modes) */
    if (ed_kp_once(K_SPACE)) preview_toggle();
    if (ed_kp(K_Q)) set_sfx(cur_sfx - 1);
    if (ed_kp(K_W)) set_sfx(cur_sfx + 1);
    if (ed_kp_once(K_M)) tracker_mode = !tracker_mode;
    if (ed_kp(K_MINUS)) {
        sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) - 1) & 0xFF);
        sync_audio_ram(); mark_dirty();
    }
    if (ed_kp(K_EQUALS)) {
        sfx_speed_set(p8_rom(), cur_sfx, (sfx_speed_get(p8_rom(), cur_sfx) + 1) & 0xFF);
        sync_audio_ram(); mark_dirty();
    }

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

static void sfx_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 5);
    draw_controls();
    if (!tracker_mode) {
        draw_pitch_mode();
    } else {
        gfx_print_w("tracker: task 4", 30, 60, 6, 4);   /* replaced in Task 4 */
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
