// src/fw2/codeview.h — full-screen, read-only, touch-scrollable Lua source viewer.
#ifndef FW2_CODEVIEW_H
#define FW2_CODEVIEW_H
#ifdef __cplusplus
extern "C" {
#endif

// Show `src` (len bytes of cart Lua source) full-screen on the ST7796, scrollable
// by touch (UP/DOWN buttons) or the nav pad (PAGE = page down), until the user
// taps BACK or presses CANCEL. `poll` (may be NULL) is called each loop pass to
// keep the USB host serviced. Repaints the whole panel; the caller is responsible
// for redrawing its own screen afterward. NULL/empty src is handled.
void codeview_show(const char *src, int len, void (*poll)(void));

#ifdef __cplusplus
}
#endif
#endif // FW2_CODEVIEW_H
