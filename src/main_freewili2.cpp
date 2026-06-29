// src/main_freewili2.cpp — FreeWili 2 wili8 firmware entry point.
//
// Phase 2 (display): bring up the board + ST7796, then push a known 128x128 test
// pattern (PICO-8 palette color bars + white border + diagonal) at 2x centered,
// so the camera can unambiguously confirm the display pipeline end to end.
#include "pico/stdlib.h"
#include "hardware/clocks.h"
extern "C" {
#include "board.h"
#include "ioexp_pcal6524.h"
#include "display_fw2.h"
#include "diag.h"
}

// PICO-8 16-colour palette (RGB565, native-endian).
static const uint16_t kP8[16] = {
    0x0000,0x194A,0x792A,0x042A,0xAA86,0x5AA9,0xC618,0xFF9D,
    0xF809,0xFD00,0xFF64,0x0726,0x2D7F,0x83B3,0xFBB5,0xFE75
};

static uint16_t fb[FW2_SRC_W * FW2_SRC_H];

static void make_test_pattern(void) {
    for (int y = 0; y < FW2_SRC_H; y++) {
        for (int x = 0; x < FW2_SRC_W; x++) {
            uint16_t c;
            if (x == 0 || y == 0 || x == FW2_SRC_W - 1 || y == FW2_SRC_H - 1)
                c = kP8[7];                       // white border
            else if (x == y || x == FW2_SRC_W - 1 - y)
                c = kP8[8];                       // red diagonals (an X)
            else
                c = kP8[(x / 8) & 15];            // vertical colour bars (16 cols of 8px)
            fb[y * FW2_SRC_W + x] = c;
        }
    }
}

int main(void) {
    SEGGER_RTT_Init();
    DIAG("\n=== wili8 / freewili2 (phase2 display) ===\n");

    board_init();
    DIAG("board_init: clk_sys=%u Hz\n", (unsigned)clock_get_hz(clk_sys));
    bool ok = ioexp_init();
    DIAG("ioexp_init: %s\n", ok ? "ok" : "FAILED");

    fw2_display_init();
    DIAG("display_init done\n");
    make_test_pattern();

    board_backlight_set(40);  // dim (~16%) so the verification camera doesn't clip
    DIAG("backlight on; presenting test pattern\n");

    unsigned f = 0;
    while (true) {
        fw2_display_present(fb);
        if ((f++ & 31) == 0) DIAG("presented frame %u\n", f);
        sleep_ms(16);
    }
}
