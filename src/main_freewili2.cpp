// src/main_freewili2.cpp — FreeWili 2 wili8 firmware entry point.
//
// Phase 2.2 (engine renderer): bring up board + ST7796, then draw a scene with the
// REAL engine renderer (gfx.c) and present gfx_get_dvi_buffer() at 2x centered.
// Proves the actual PICO-8 render path, not a hand-built buffer.
#include "pico/stdlib.h"
#include "hardware/clocks.h"
extern "C" {
#include "board.h"
#include "ioexp_pcal6524.h"
#include "display_fw2.h"
#include "diag.h"
#include "gfx.h"
}

static void draw_scene(void) {
    gfx_cls(1);                                  // dark-blue background
    gfx_rectfill(0, 0, 127, 10, 12);             // blue title bar
    gfx_print("WILI8 ON FREEWILI2", 6, 3, 7);    // white text
    gfx_rect(8, 20, 119, 60, 10);                // yellow box
    gfx_print("ST7796 + GFX OK", 14, 30, 11);    // green text
    gfx_circfill(64, 90, 18, 8);                 // red ball
    gfx_circ(64, 90, 18, 14);                    // pink outline
    for (int i = 0; i < 16; i++)                 // palette swatches
        gfx_rectfill(i * 8, 118, i * 8 + 7, 127, i);
    gfx_flip();
}

int main(void) {
    SEGGER_RTT_Init();
    DIAG("\n=== wili8 / freewili2 (phase2.2 engine gfx) ===\n");

    board_init();
    DIAG("board_init: clk_sys=%u Hz\n", (unsigned)clock_get_hz(clk_sys));
    bool ok = ioexp_init();
    DIAG("ioexp_init: %s\n", ok ? "ok" : "FAILED");

    gfx_init();
    fw2_display_init();
    DIAG("gfx + display init done\n");

    draw_scene();
    board_backlight_set(40);  // dim (~16%) so the verification camera doesn't clip
    DIAG("backlight on; presenting engine scene\n");

    unsigned f = 0;
    while (true) {
        fw2_display_present(gfx_get_dvi_buffer());
        if ((f++ & 63) == 0) DIAG("presented frame %u\n", f);
        sleep_ms(16);
    }
}
