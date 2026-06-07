#include "p8_editor_map.h"
#include "gfx.h"
static void map_enter(void) {}
static void map_leave(void) {}
static void map_input(void) {}
static void map_draw(void) {
    gfx_rectfill(0, 6, 127, 127, 0);
    gfx_print_w("map editor: task 3", 18, 60, 7, 4);
}
static const p8_ed_module map_module = {
    .enter = map_enter, .leave = map_leave,
    .handle_input = map_input, .draw = map_draw,
};
const p8_ed_module *p8_editor_map_module(void) { return &map_module; }
void p8_editor_map_reset(void) {}
