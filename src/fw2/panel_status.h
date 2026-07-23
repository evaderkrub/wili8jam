// src/fw2/panel_status.h — side-panel status: cart name (left) + battery (right).
#ifndef FW2_PANEL_STATUS_H
#define FW2_PANEL_STATUS_H
#ifdef __cplusplus
extern "C" {
#endif

// Clear both side panels (outside the centered 256x256 game image) and draw the
// cart's short display name down the left panel. Call at cart start and after
// anything full-screen (picker/codeview) painted over the panels. Also resets
// the battery block so the next tick repaints it. NULL path = panels cleared only.
void panel_status_draw(const char *cart_path);

// Rate-limited (~1 Hz) battery redraw into the right panel; call once per frame
// from the cart loop-break hook. Repaints only when the displayed reading
// changes. Draws nothing until a valid charger frame has arrived.
void panel_status_battery_tick(void);

#ifdef __cplusplus
}
#endif
#endif // FW2_PANEL_STATUS_H
