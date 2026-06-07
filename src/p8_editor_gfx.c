#include "p8_editor_gfx.h"
#include "gfx.h"

static void gfx_ed_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 0);
    gfx_print_w("sprite editor: task 6", 10, 60, 7, 4);
}
static void noop(void) {}
static const p8_ed_module gfx_module = {
    .enter = noop, .leave = noop, .handle_input = noop, .draw = gfx_ed_draw,
};
const p8_ed_module *p8_editor_gfx_module(void) { return &gfx_module; }
