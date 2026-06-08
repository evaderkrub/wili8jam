#ifndef P8_CONSOLE_SCROLL_H
#define P8_CONSOLE_SCROLL_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#ifndef SB_THUMB_MIN
#define SB_THUMB_MIN 6
#endif

/* Scrollbar thumb rect (y0..y1 inclusive) within a vertical track.
 * `visible` is false when content fits (total <= visible rows). */
typedef struct { bool visible; int y0; int y1; } con_sb_geom;

/* total = rows of content available; visible = rows shown at once;
 * scroll = rows scrolled up from the live bottom (0 = bottom). */
con_sb_geom con_scrollbar_geom(int total, int visible, int scroll,
                               int track_y0, int track_h);

/* Map a mouse Y (same coords as track) to a scroll value, centering the
 * thumb on the cursor. Clamped to [0, max(0,total-visible)]. */
int con_scroll_from_drag(int mouse_y, int total, int visible,
                         int track_y0, int track_h);

/* Clamp a desired scroll to [0, max(0,total-visible)]. */
int con_scroll_clamp(int scroll, int total, int visible);

#ifdef __cplusplus
}
#endif
#endif /* P8_CONSOLE_SCROLL_H */
