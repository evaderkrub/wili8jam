// src/fw2/touch_input.h — FT6336U touch -> on-screen controls -> PICO-8 buttons.
#ifndef FW2_TOUCH_INPUT_H
#define FW2_TOUCH_INPUT_H
#ifdef __cplusplus
extern "C" {
#endif

// Init the touch controller (I2C must be up via ioexp_init) and draw the on-screen
// d-pad + O/X controls into the side panels. Returns true if the FT6336U answered.
bool touch_input_init(void);

// Poll once (call every frame): map a single touch to a control zone and inject the
// corresponding PICO-8 button (player 0) into the engine input state. Also detects a
// tap on the on-screen MENU button (see touch_input_menu_requested).
void touch_input_update(void);

// Redraw the on-screen d-pad / O / X / MENU controls into the side panels. Call
// after something (e.g. the cart picker) has overwritten them, before resuming a cart.
void touch_input_draw_controls(void);

// Returns (and clears) whether the MENU button was tapped since the last call. The
// cart game-loop break hook uses this to exit the running cart back to the picker.
bool touch_input_menu_requested(void);

// Returns (and clears) whether the CODE button was tapped since the last call. The
// game-loop break hook uses this to pause and show the running cart's source.
bool touch_input_code_requested(void);

#ifdef __cplusplus
}
#endif
#endif
