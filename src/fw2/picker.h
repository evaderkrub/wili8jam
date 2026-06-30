// src/fw2/picker.h — full-screen touch cart picker for FreeWili 2.
//
// Draws a paged, finger-tappable list of cart paths onto the ST7796 and blocks
// until the user taps a cart row, returning the chosen index. Replaces the boot
// auto-cycle in main_freewili2.cpp.
#ifndef FW2_PICKER_H
#define FW2_PICKER_H
#ifdef __cplusplus
extern "C" {
#endif

// Show the cart menu for `n` carts (paths is the s_cart_paths[][80] array) and
// block, polling FT6336U touch, until the user taps a cart row. Returns the
// selected index in [0, n). `usb_poll` (may be NULL) is called every loop pass
// to keep the USB host serviced while the menu is up. Repaints the whole panel.
int picker_run(const char (*paths)[80], int n, void (*usb_poll)(void));

#ifdef __cplusplus
}
#endif
#endif // FW2_PICKER_H
