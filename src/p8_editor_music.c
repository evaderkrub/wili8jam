#include "p8_editor_music.h"
#include "gfx.h"

static void mus_enter(void) {}
static void mus_leave(void) {}
static void mus_input(void) {}
static void mus_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 5);
    gfx_print_w("music editor: task 6", 16, 60, 7, 4);
}
static const p8_ed_module music_module = {
    .enter = mus_enter, .leave = mus_leave,
    .handle_input = mus_input, .draw = mus_draw,
};
const p8_ed_module *p8_editor_music_module(void) { return &music_module; }
void p8_editor_music_reset(void) {}
