// src/fw2/touch_input.h — FT6336U touch -> PICO-8 mouse (game area only).
#ifndef FW2_TOUCH_INPUT_H
#define FW2_TOUCH_INPUT_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

// Init the touch controller (I2C must be up via ioexp_init). Returns true if
// the FT6336U answered. On-screen controls are gone — physical buttons
// (hw_buttons.h) drive the PICO-8 buttons now.
bool touch_input_init(void);

// Poll once per frame: a touch inside the centered 256x256 game image drives
// the PICO-8 mouse (stat 32/33/34), left button held while touching.
void touch_input_update(void);

#ifdef __cplusplus
}
#endif
#endif // FW2_TOUCH_INPUT_H
