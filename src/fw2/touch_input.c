// src/fw2/touch_input.c — FT6336U touch -> PICO-8 mouse (game area only).
//
// The old on-screen d-pad/O/X/MENU/CODE controls were replaced by the physical
// buttons (hw_buttons.c). Touch's one remaining job: map a finger inside the
// centered game image (panel x[112..367]) to the PICO-8 mouse.
#include <stdbool.h>
#include <stdint.h>
#include "touch_input.h"
#include "ft6336.h"
#include "diag.h"
#include "input.h"
#include "display_fw2.h"   // FW2_DST_X/Y/W/H, FW2_SCALE for game-area->mouse mapping

// If the touch panel's orientation is 180deg from the display (board mounting),
// flip touch coords to match. Verified on-device by tapping.
#define TOUCH_FLIP_180 0

bool touch_input_init(void) {
    bool ok = ft6336_init();
    DIAG("ft6336_init: %s\n", ok ? "ok" : "FAILED");
    return ok;
}

void touch_input_update(void) {
    uint16_t x = 0, y = 0;
    int mx = -1, my = -1;   // game-area mouse target in PICO-8 coords; -1 = none
    if (ft6336_poll(&x, &y)) {
#if TOUCH_FLIP_180
        x = 479 - x; y = 319 - y;
#endif
        if ((int)x >= FW2_DST_X && (int)x < FW2_DST_X + FW2_DST_W &&
            (int)y >= FW2_DST_Y && (int)y < FW2_DST_Y + FW2_DST_H) {
            mx = ((int)x - FW2_DST_X) / FW2_SCALE;
            my = ((int)y - FW2_DST_Y) / FW2_SCALE;
            if (mx > 127) mx = 127;
            if (my > 127) my = 127;
        }
    }
    // Game-area touch drives the mouse: move to (mx,my) with the left button
    // held while touching; otherwise release and hold position. The engine's
    // relative API (no USB mouse on FW2) is the only writer, so absolute = delta.
    if (mx >= 0)
        input_mouse_update(mx - input_mouse_x(), my - input_mouse_y(), 0, 1);
    else
        input_mouse_update(0, 0, 0, 0);
}
