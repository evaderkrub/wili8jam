#ifndef P8_EDITOR_INTERNAL_H
#define P8_EDITOR_INTERNAL_H

#include <stdbool.h>

/* HID keycodes shared by editor modules */
#define K_ESC    0x29
#define K_TAB    0x2B
#define K_DEL    0x4C
#define K_RIGHT  0x4F
#define K_LEFT   0x50
#define K_DOWN   0x51
#define K_UP     0x52
#define K_HOME   0x4A
#define K_END    0x4D
#define K_PGUP   0x4B
#define K_PGDN   0x4E
#define K_LCTRL  0xE0
#define K_RCTRL  0xE4
#define K_LSHIFT 0xE1
#define K_RSHIFT 0xE5
#define K_LALT   0xE2
#define K_RALT   0xE6
#define K_A      0x04
#define K_C      0x06
#define K_F      0x09
#define K_Q      0x14
#define K_R      0x15
#define K_S      0x16
#define K_V      0x19
#define K_W      0x1A
#define K_X      0x1B
#define K_Y      0x1C
#define K_Z      0x1D

/* Editor tab module. The shell owns the loop, ESC, the 6px top bar
   (y=0..5) and Ctrl+S. Modules draw y>=6 and handle their own input. */
typedef struct {
    void (*enter)(void);          /* tab activated (or workspace opened) */
    void (*leave)(void);          /* tab deactivated (or workspace closed) */
    void (*handle_input)(void);   /* one frame of input */
    void (*draw)(void);           /* draw the frame below the top bar */
} p8_ed_module;

/* Key-repeat helper shared by modules (state lives in the shell). */
bool ed_kp(unsigned char keycode);
/* Like ed_kp but fires ONLY on the initial press — no auto-repeat.
   Use for one-shot operations (transforms, clipboard). */
bool ed_kp_once(unsigned char keycode);
bool ed_ctrl_held(void);
bool ed_shift_held(void);

#endif /* P8_EDITOR_INTERNAL_H */
