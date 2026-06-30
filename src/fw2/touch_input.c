// src/fw2/touch_input.c — FT6336U touch -> on-screen controls -> PICO-8 buttons.
//
// The 256x256 game image sits centered at panel x[112..367]. The left panel
// (x<112) hosts a d-pad; the right panel (x>367) hosts O and X. A single touch
// maps to one button, injected into the engine via input.c's virtual gamepad
// keycodes 0xF0..0xF5 (left,right,up,down,O,X for player 0).
#include <stdbool.h>
#include <stdint.h>
#include "touch_input.h"
#include "ft6336.h"
#include "st7796.h"
#include "diag.h"
#include "input.h"
#include "display_fw2.h"   // FW2_DST_X/Y/W/H, FW2_SCALE for game-area->mouse mapping

// If the touch panel's orientation is 180deg from the display (board mounting),
// flip touch coords to match the drawn controls. Verified on-device by tapping.
#define TOUCH_FLIP_180 0

// Per-touch RTT logging — handy during bring-up, but it fires on every zone change
// and the bursty DIAG traffic shows up as frame-time spikes in the perf profiler.
// Off by default; set to 1 to debug touch mapping.
#define TOUCH_DEBUG_LOG 0

#define VK_BASE 0xF0   // input.c virtual gamepad keycodes: +0 L,+1 R,+2 U,+3 D,+4 O,+5 X

static inline uint16_t be(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }

// Button zones in panel coordinates (x:0..479, y:0..319).
typedef struct { int x0, y0, x1, y1, btn; const char *label; } zone_t;
static const zone_t ZONES[] = {
    {  8,  40, 104, 116, 2, "UP"   },   // d-pad up
    {  8, 204, 104, 280, 3, "DN"   },   // d-pad down
    {  0, 122,  52, 198, 0, "<"    },   // d-pad left
    { 60, 122, 111, 198, 1, ">"    },   // d-pad right
    {380,  56, 471, 146, 4, "O"    },   // O button
    {380, 174, 471, 264, 5, "X"    },   // X button
};
#define NZONES ((int)(sizeof(ZONES)/sizeof(ZONES[0])))

// Exit-to-menu button: top-left, in the black strip above the d-pad. Tapping it
// trips s_menu_req so the running cart's game loop breaks back to the picker.
static const zone_t MENU_ZONE = { 4, 2, 108, 36, -1, "MENU" };
static volatile bool s_menu_req = false;

// View-code button: top-right (mirror of MENU). Tapping it trips s_code_req so the
// game loop can pause and show the cart source, then resume.
static const zone_t CODE_ZONE = { 372, 2, 476, 36, -1, "CODE" };
static volatile bool s_code_req = false;

void touch_input_draw_controls(void) {
    uint16_t box = be(0x2945);   // dark slate
    uint16_t fg  = be(0xFFFF);   // white
    for (int i = 0; i < NZONES; i++) {
        const zone_t *z = &ZONES[i];
        int w = z->x1 - z->x0, h = z->y1 - z->y0;
        st7796_fill_rect(z->x0, z->y0, w, h, box);
        // center the (1-2 char) label, scale 3 (cell ~18x24)
        int tw = (int)6 * 3 * 2;  // approx for up to 2 chars
        st7796_draw_text(z->x0 + (w - tw) / 2, z->y0 + (h - 24) / 2, 3, fg, box, z->label);
    }
    // MENU exit button (scale 2, cell 12x16; "MENU" = 4 chars = 48 px).
    uint16_t mbg = be(0x8000);   // dark red
    int mw = MENU_ZONE.x1 - MENU_ZONE.x0, mh = MENU_ZONE.y1 - MENU_ZONE.y0;
    st7796_fill_rect(MENU_ZONE.x0, MENU_ZONE.y0, mw, mh, mbg);
    st7796_draw_text(MENU_ZONE.x0 + (mw - 48) / 2, MENU_ZONE.y0 + (mh - 16) / 2, 2, fg, mbg, "MENU");
    // CODE button (top-right). "CODE" = 4 chars = 48 px at scale 2.
    uint16_t cbg = be(0x0208);   // dark teal
    int cw = CODE_ZONE.x1 - CODE_ZONE.x0, ch = CODE_ZONE.y1 - CODE_ZONE.y0;
    st7796_fill_rect(CODE_ZONE.x0, CODE_ZONE.y0, cw, ch, cbg);
    st7796_draw_text(CODE_ZONE.x0 + (cw - 48) / 2, CODE_ZONE.y0 + (ch - 16) / 2, 2, fg, cbg, "CODE");
}

bool touch_input_menu_requested(void) {
    bool r = s_menu_req; s_menu_req = false; return r;
}

bool touch_input_code_requested(void) {
    bool r = s_code_req; s_code_req = false; return r;
}

bool touch_input_init(void) {
    bool ok = ft6336_init();
    DIAG("ft6336_init: %s\n", ok ? "ok" : "FAILED");
    touch_input_draw_controls();
    return ok;
}

void touch_input_update(void) {
    uint16_t x = 0, y = 0;
    int hit = -1;
    int mx = -1, my = -1;   // game-area mouse target in PICO-8 coords; -1 = no touch there
    if (ft6336_poll(&x, &y)) {
#if TOUCH_FLIP_180
        x = 479 - x; y = 319 - y;
#endif
        for (int i = 0; i < NZONES; i++) {
            const zone_t *z = &ZONES[i];
            if ((int)x >= z->x0 && (int)x <= z->x1 && (int)y >= z->y0 && (int)y <= z->y1) {
                hit = z->btn; break;
            }
        }
        if ((int)x >= MENU_ZONE.x0 && (int)x <= MENU_ZONE.x1 &&
            (int)y >= MENU_ZONE.y0 && (int)y <= MENU_ZONE.y1) {
            s_menu_req = true;   // tapped MENU -> request exit to picker
        }
        if ((int)x >= CODE_ZONE.x0 && (int)x <= CODE_ZONE.x1 &&
            (int)y >= CODE_ZONE.y0 && (int)y <= CODE_ZONE.y1) {
            s_code_req = true;   // tapped CODE -> request source view (pause)
        }
        // A touch inside the centered game image -> PICO-8 mouse (stat 32/33/34).
        if ((int)x >= FW2_DST_X && (int)x < FW2_DST_X + FW2_DST_W &&
            (int)y >= FW2_DST_Y && (int)y < FW2_DST_Y + FW2_DST_H) {
            mx = ((int)x - FW2_DST_X) / FW2_SCALE;
            my = ((int)y - FW2_DST_Y) / FW2_SCALE;
            if (mx > 127) mx = 127;
            if (my > 127) my = 127;
        }
#if TOUCH_DEBUG_LOG
        static int last_log = -2;
        if (hit != last_log) { DIAG("touch (%u,%u) -> btn %d\n", x, y, hit); last_log = hit; }
#endif
    }
    // Drive all six buttons each frame (single-touch: at most one active).
    for (int b = 0; b <= 5; b++)
        input_key_callback((uint8_t)(VK_BASE + b), 0, b == hit, 0);
    // Game-area touch drives the mouse: move to (mx,my) with the left button held
    // while touching; otherwise release the button and hold position. The engine's
    // relative API (no USB mouse on FW2) is the only writer, so absolute = delta.
    if (mx >= 0)
        input_mouse_update(mx - input_mouse_x(), my - input_mouse_y(), 0, 1);
    else
        input_mouse_update(0, 0, 0, 0);
}
