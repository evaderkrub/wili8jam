// src/fw2/hw_buttons.h — FreeWili2 physical buttons (UART keyboard coprocessor)
// -> PICO-8 buttons + menu/code system requests.
#ifndef FW2_HW_BUTTONS_H
#define FW2_HW_BUTTONS_H
#include <stdbool.h>
#include <stdint.h>
#include "uartkbd.h"
#ifdef __cplusplus
extern "C" {
#endif

// Bring up the UART keyboard link (UART1 @62500 on GPIO38/39, DMA ring drain).
void hw_buttons_init(void);

// Poll once per frame: drain the UART ring, latch CANCEL->menu / PAGE->code
// press edges, and drive the PICO-8 player-0 buttons (nav pad -> d-pad,
// OK -> O, HOME -> X) into the engine via input.c virtual keycodes 0xF0..0xF5.
void hw_buttons_update(void);

// Read-and-clear: CANCEL was pressed (exit the running cart to the picker).
bool hw_buttons_menu_requested(void);
// Read-and-clear: PAGE was pressed (pause and show the cart source).
bool hw_buttons_code_requested(void);

// Latest charger snapshot; false until a valid frame has ever arrived.
bool hw_buttons_battery(uartkbd_charger_t *out);

#ifdef __cplusplus
}
#endif
#endif // FW2_HW_BUTTONS_H
