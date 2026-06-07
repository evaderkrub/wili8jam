/*
 * PICO-8-style music (pattern) editor.
 *   header  y6-12    pattern <NN>  flags  play
 *   chans   y20-99   4 rows x 20px: ch n [ SS ] or [ -- ]
 *   status  y122
 *
 * Edits the cart ROM music region (p8_rom() + 0x3100) via p8_sfx_ops; shares
 * the audio undo ring owned by p8_editor_sfx.c. Preview syncs the audio
 * region into PICO-8 RAM and plays through the normal music engine.
 */
#include "p8_editor_music.h"
#include "p8_editor_sfx.h"      /* shared undo ring + sfx focus */
#include "p8_editor_shell.h"
#include "p8_rom.h"
#include "p8_sfx_ops.h"
#include "p8_sfx.h"
#include "p8_api.h"
#include "gfx.h"
#include "input.h"

#include <stdio.h>
#include <string.h>

static int  cur_pat = 0;        /* 0-63 */
static int  cur_ch  = 0;        /* 0-3  */
static bool mus_playing = false;
static unsigned char prev_btn = 0;

static uint8_t pat_clip[4];
static bool pat_clip_full = false;

#define CH_Y(i)   (20 + (i) * 20)

static void m_sync(void) {
    uint8_t *mem = p8_get_memory();
    if (mem) memcpy(mem + 0x3100, p8_rom() + 0x3100, 0x1200);
}
static void m_dirty(void) { p8_editor_shell_set_dirty(true); }

static void m_play_toggle(void) {
    if (mus_playing) {
        p8_music_stop();
        mus_playing = false;
    } else {
        m_sync();
        p8_music_play(cur_pat, 0, 0xF);
        mus_playing = true;
    }
}

static void set_pattern(int p) {
    if (p < 0) p = 0;
    if (p > 63) p = 63;
    cur_pat = p;
}

void p8_editor_music_reset(void) {
    p8_music_stop();
    mus_playing = false;
    cur_pat = 0;
    cur_ch = 0;
    pat_clip_full = false;
}

static void mus_enter(void) { prev_btn = input_mouse_buttons(); m_sync(); }
static void mus_leave(void) { p8_music_stop(); mus_playing = false; }

static void ch_adjust(int ch, int delta) {
    p8_sfx_undo_push();
    int v = music_sfx_get(p8_rom(), cur_pat, ch) + delta;
    music_sfx_set(p8_rom(), cur_pat, ch, v & 0x3F);
    m_sync(); m_dirty();
}

static void mus_input(void) {
    unsigned char btn = input_mouse_buttons();
    bool l_fresh = (btn & 0x01) && !(prev_btn & 0x01);
    bool r_fresh = (btn & 0x02) && !(prev_btn & 0x02);
    int mx = input_mouse_x(), my = input_mouse_y();

    if (my <= 5) { prev_btn = btn; return; }

    /* header: pattern arrows, flags, play */
    if (l_fresh && my >= 6 && my < 13) {
        if (mx >= 30 && mx < 38) set_pattern(cur_pat - 1);
        if (mx >= 50 && mx < 58) set_pattern(cur_pat + 1);
        if (mx >= 64 && mx < 72) {  /* loop-begin */
            p8_sfx_undo_push();
            music_flag_set(p8_rom(), cur_pat, 0, !music_flag_get(p8_rom(), cur_pat, 0));
            m_sync(); m_dirty();
        }
        if (mx >= 74 && mx < 82) {  /* loop-end */
            p8_sfx_undo_push();
            music_flag_set(p8_rom(), cur_pat, 1, !music_flag_get(p8_rom(), cur_pat, 1));
            m_sync(); m_dirty();
        }
        if (mx >= 84 && mx < 92) {  /* stop */
            p8_sfx_undo_push();
            music_flag_set(p8_rom(), cur_pat, 2, !music_flag_get(p8_rom(), cur_pat, 2));
            m_sync(); m_dirty();
        }
        if (mx >= 100 && mx < 116) m_play_toggle();
    }

    /* channel rows */
    for (int i = 0; i < 4; i++) {
        if (my >= CH_Y(i) && my < CH_Y(i) + 16) {
            if (l_fresh || r_fresh) cur_ch = i;
            if (l_fresh && mx >= 30 && mx < 70) {       /* the [SS] box: toggle enable */
                p8_sfx_undo_push();
                music_enabled_set(p8_rom(), cur_pat, i,
                                  !music_enabled_get(p8_rom(), cur_pat, i));
                m_sync(); m_dirty();
            }
            if (l_fresh && mx >= 76 && mx < 84) ch_adjust(i, +1);
            if (r_fresh && mx >= 76 && mx < 84) ch_adjust(i, -1);
        }
    }

    /* keyboard */
    bool ctrl = ed_ctrl_held();
    if (ed_kp_once(K_SPACE)) m_play_toggle();
    if (ed_kp(K_Q)) set_pattern(cur_pat - 1);
    if (ed_kp(K_W)) set_pattern(cur_pat + 1);
    if (ed_kp(K_UP))   cur_ch = (cur_ch + 3) & 3;
    if (ed_kp(K_DOWN)) cur_ch = (cur_ch + 1) & 3;
    if (ed_kp(K_MINUS))  ch_adjust(cur_ch, -1);
    if (ed_kp(K_EQUALS)) ch_adjust(cur_ch, +1);
    if (ed_kp_once(K_ENTER)) {
        p8_editor_sfx_focus(music_sfx_get(p8_rom(), cur_pat, cur_ch));
        p8_editor_shell_request_tab(ED_TAB_SFX);
    }
    if (ctrl && ed_kp_once(K_C)) {
        memcpy(pat_clip, p8_rom() + 0x3100 + cur_pat * 4, 4);
        pat_clip_full = true;
    }
    if (ctrl && ed_kp_once(K_V) && pat_clip_full) {
        p8_sfx_undo_push();
        memcpy(p8_rom() + 0x3100 + cur_pat * 4, pat_clip, 4);
        m_sync(); m_dirty();
    }
    if (ctrl && ed_kp(K_Z)) p8_sfx_undo_do();
    if (ctrl && ed_kp(K_Y)) p8_sfx_undo_redo();

    prev_btn = btn;
}

static void mus_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 5);
    char buf[32];
    gfx_rectfill(0, 6, 127, 13, 5);
    gfx_print_w("pat", 4, 6, 7, 4);
    gfx_print_w("<", 31, 6, 10, 4);
    snprintf(buf, sizeof(buf), "%02d", cur_pat);
    gfx_print_w(buf, 40, 6, 10, 4);
    gfx_print_w(">", 51, 6, 10, 4);
    /* flags */
    bool f0 = music_flag_get(p8_rom(), cur_pat, 0);
    bool f1 = music_flag_get(p8_rom(), cur_pat, 1);
    bool f2 = music_flag_get(p8_rom(), cur_pat, 2);
    gfx_rectfill(64, 6, 71, 12, f0 ? 11 : 1); gfx_print_w("(", 66, 6, 7, 4);
    gfx_rectfill(74, 6, 81, 12, f1 ? 11 : 1); gfx_print_w(")", 76, 6, 7, 4);
    gfx_rectfill(84, 6, 91, 12, f2 ? 8 : 1);  gfx_print_w("x", 86, 6, 7, 4);
    gfx_rectfill(100, 6, 115, 12, mus_playing ? 8 : 3);
    gfx_print_w(mus_playing ? "stop" : "play", 100, 6, 7, 4);

    int playing_pat = p8_music_get_pattern();
    for (int i = 0; i < 4; i++) {
        int y = CH_Y(i);
        bool sel = (i == cur_ch);
        gfx_rectfill(2, y, 125, y + 15, sel ? 1 : 0);
        snprintf(buf, sizeof(buf), "ch%d", i);
        gfx_print_w(buf, 6, y + 5, sel ? 7 : 6, 4);
        bool on = music_enabled_get(p8_rom(), cur_pat, i);
        int s = music_sfx_get(p8_rom(), cur_pat, i);
        if (on) snprintf(buf, sizeof(buf), "[ %02d ]", s);
        else    snprintf(buf, sizeof(buf), "[ -- ]");
        gfx_print_w(buf, 30, y + 5, on ? 7 : 5, 4);
        gfx_print_w("+", 77, y + 5, 10, 4);
        /* per-channel note position while playing */
        if (mus_playing && on && playing_pat >= 0) {
            int note = p8_sfx_get_note(i);
            if (note >= 0) {
                snprintf(buf, sizeof(buf), "n%02d", note);
                gfx_print_w(buf, 96, y + 5, 11, 4);
            }
        }
    }
    if (mus_playing && playing_pat >= 0) {
        snprintf(buf, sizeof(buf), "playing %02d", playing_pat);
        gfx_print_w(buf, 4, 110, 11, 4);
    }
    gfx_rectfill(0, 120, 127, 127, 2);
    snprintf(buf, sizeof(buf), "pattern %02d", cur_pat);
    gfx_print_w(buf, 1, 122, 7, 4);
}

static const p8_ed_module music_module = {
    .enter = mus_enter, .leave = mus_leave,
    .handle_input = mus_input, .draw = mus_draw,
};
const p8_ed_module *p8_editor_music_module(void) { return &music_module; }
