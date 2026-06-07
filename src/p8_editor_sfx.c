#include "p8_editor_sfx.h"
#include "gfx.h"

static void sfx_enter(void) {}
static void sfx_leave(void) {}
static void sfx_input(void) {}
static void sfx_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 5);
    gfx_print_w("sfx editor: task 3", 20, 60, 7, 4);
}
static const p8_ed_module sfx_module = {
    .enter = sfx_enter, .leave = sfx_leave,
    .handle_input = sfx_input, .draw = sfx_draw,
};
const p8_ed_module *p8_editor_sfx_module(void) { return &sfx_module; }
void p8_editor_sfx_reset(void) {}
void p8_editor_sfx_focus(int sfx) { (void)sfx; }
