// src/main_freewili2.cpp — FreeWili 2 wili8 firmware entry point.
//
// Phase 1 (skeleton): bring up clocks + IO expander (releases the LCD reset and
// routes backlight to the RP2350), emit RTT diagnostics, and blink the backlight
// so a camera can confirm the board is alive. Display/engine come in later phases.
#include "pico/stdlib.h"
#include "hardware/clocks.h"
extern "C" {
#include "board.h"
#include "ioexp_pcal6524.h"
#include "diag.h"
}

int main(void) {
    SEGGER_RTT_Init();
    DIAG("\n=== wili8 / freewili2 ===\n");

    board_init();
    DIAG("board_init: clk_sys=%u Hz\n", (unsigned)clock_get_hz(clk_sys));

    bool ok = ioexp_init();
    DIAG("ioexp_init: %s\n", ok ? "ok" : "FAILED");

    // Blink the backlight ~1 Hz so the camera can confirm liveness.
    unsigned tick = 0;
    while (true) {
        bool on = (tick & 1) != 0;
        board_backlight_set(on ? 1 : 0);
        DIAG("tick %u backlight=%d\n", tick, on ? 1 : 0);
        tick++;
        sleep_ms(500);
    }
}
