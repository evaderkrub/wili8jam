#include "p8_console_scroll.h"

int con_scroll_clamp(int scroll, int total, int visible) {
    int max_scroll = total - visible;
    if (max_scroll < 0) max_scroll = 0;
    if (scroll < 0) scroll = 0;
    if (scroll > max_scroll) scroll = max_scroll;
    return scroll;
}

static int thumb_height(int total, int visible, int track_h) {
    int h = track_h * visible / total;
    if (h < SB_THUMB_MIN) h = SB_THUMB_MIN;
    if (h > track_h) h = track_h;
    return h;
}

con_sb_geom con_scrollbar_geom(int total, int visible, int scroll,
                               int track_y0, int track_h) {
    con_sb_geom g;
    if (total <= visible) {
        g.visible = false; g.y0 = track_y0; g.y1 = track_y0 + track_h - 1;
        return g;
    }
    g.visible = true;
    int th = thumb_height(total, visible, track_h);
    int max_scroll = total - visible;
    int travel = track_h - th;
    scroll = con_scroll_clamp(scroll, total, visible);
    int from_top = (max_scroll > 0) ? travel * (max_scroll - scroll) / max_scroll : 0;
    g.y0 = track_y0 + from_top;
    g.y1 = g.y0 + th - 1;
    return g;
}

int con_scroll_from_drag(int mouse_y, int total, int visible,
                         int track_y0, int track_h) {
    if (total <= visible) return 0;
    int th = thumb_height(total, visible, track_h);
    int max_scroll = total - visible;
    int travel = track_h - th;
    if (travel <= 0) return 0;
    int from_top = mouse_y - track_y0 - th / 2;
    if (from_top < 0) from_top = 0;
    if (from_top > travel) from_top = travel;
    int scroll = max_scroll - (from_top * max_scroll + travel / 2) / travel;
    return con_scroll_clamp(scroll, total, visible);
}
