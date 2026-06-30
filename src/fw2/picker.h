// src/fw2/picker.h — full-screen touch cart picker for FreeWili 2.
//
// Draws a paged, finger-tappable list of cart paths onto the ST7796 and blocks
// until the user taps a cart row, returning the chosen index. Replaces the boot
// auto-cycle in main_freewili2.cpp.
#ifndef FW2_PICKER_H
#define FW2_PICKER_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

// Show the cart menu (paths is the s_cart_paths[][80] array; *pn is the live cart
// count) and block, polling FT6336U touch, until the user taps a cart row. Returns
// the selected index in [0, *pn). Tapping a row's body selects it to launch and sets
// *out_view_code=false; tapping the row's right-edge CODE marker sets *out_view_code
// =true (view source instead of launch). `poll` (may be NULL) is called every loop
// pass to service the USB host and detect hotplug; when it returns true the cart list
// changed and the picker re-clamps the page and redraws. `focus` is the index to open
// on and highlight (the last-used cart) so exiting a cart returns to its page; pass <0
// for the top. Repaints the whole panel.
int picker_run(const char (*paths)[80], int *pn, bool (*poll)(void), bool *out_view_code,
               int focus);

#ifdef __cplusplus
}
#endif
#endif // FW2_PICKER_H
