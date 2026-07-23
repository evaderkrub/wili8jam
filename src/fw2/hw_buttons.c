// src/fw2/hw_buttons.c — physical buttons -> PICO-8 input + menu/code latches.
//
// The button coprocessor streams frames continuously; uartkbd's DMA ring holds
// ~164 ms of line traffic, so one drain per 30 fps frame never drops data.
// Level bitmap drives btn()/btnp(); CANCEL/PAGE act on press edges only.
#include "hw_buttons.h"
#include "input.h"

#define VK_BASE 0xF0   // input.c virtual gamepad keycodes: +0 L,+1 R,+2 U,+3 D,+4 O,+5 X

static volatile bool s_menu_req = false;
static volatile bool s_code_req = false;

// uartkbd button -> PICO-8 button index (0..5); -1 = not a game button.
static int p8_btn(uartkbd_btn_t b) {
    switch (b) {
    case UARTKBD_BTN_NAV_LEFT:  return 0;
    case UARTKBD_BTN_NAV_RIGHT: return 1;
    case UARTKBD_BTN_NAV_UP:    return 2;
    case UARTKBD_BTN_NAV_DOWN:  return 3;
    case UARTKBD_BTN_OK:        return 4;   // O
    case UARTKBD_BTN_HOME:      return 5;   // X
    default:                    return -1;
    }
}

void hw_buttons_init(void) {
    uartkbd_init();
}

void hw_buttons_update(void) {
    uartkbd_task();
    uartkbd_event_t ev;
    while (uartkbd_next_event(&ev)) {
        if (!ev.pressed) continue;
        if (ev.btn == UARTKBD_BTN_CANCEL) s_menu_req = true;   // exit to picker
        if (ev.btn == UARTKBD_BTN_PAGE)   s_code_req = true;   // view source
    }
    uint16_t held = uartkbd_buttons();
    for (int b = 0; b < UARTKBD_BTN_COUNT; b++) {
        int p8 = p8_btn((uartkbd_btn_t)b);
        if (p8 >= 0)
            input_key_callback((uint8_t)(VK_BASE + p8), 0, (held >> b) & 1u, 0);
    }
}

bool hw_buttons_menu_requested(void) { bool r = s_menu_req; s_menu_req = false; return r; }
bool hw_buttons_code_requested(void) { bool r = s_code_req; s_code_req = false; return r; }

bool hw_buttons_battery(uartkbd_charger_t *out) { return uartkbd_charger(out); }
