/* Build: gcc -o build_test_p8_console_scroll.exe src/test_p8_console_scroll.c src/p8_console_scroll.c -I src -I . */
#include <stdio.h>
#include "p8_console_scroll.h"

static int run = 0, ok = 0;
static void check(const char *n, int c) { run++; if (c){ok++; printf("PASS [%s]\n", n);} else printf("FAIL [%s]\n", n); }

int main(void) {
    con_sb_geom g = con_scrollbar_geom(10, 20, 0, 0, 120);
    check("hidden-when-fits", !g.visible);

    /* total=40, visible=20, track h=120: thumb_h=60, travel=60, max_scroll=20 */
    g = con_scrollbar_geom(40, 20, 0, 0, 120);
    check("vis", g.visible);
    check("bottom-y0", g.y0 == 60);
    check("bottom-y1", g.y1 == 119);
    g = con_scrollbar_geom(40, 20, 20, 0, 120);
    check("top-y0", g.y0 == 0);
    check("top-y1", g.y1 == 59);
    g = con_scrollbar_geom(40, 20, 10, 0, 120);
    check("mid", g.y0 == 30 && g.y1 == 89);

    g = con_scrollbar_geom(2000, 20, 0, 0, 120);
    check("thumb-min", (g.y1 - g.y0 + 1) == SB_THUMB_MIN);

    check("clamp-neg",  con_scroll_clamp(-5, 40, 20) == 0);
    check("clamp-over", con_scroll_clamp(100, 40, 20) == 20);
    check("clamp-fits", con_scroll_clamp(5, 10, 20) == 0);

    for (int s = 0; s <= 20; s += 5) {
        g = con_scrollbar_geom(40, 20, s, 0, 120);
        int center = (g.y0 + g.y1) / 2;
        int back = con_scroll_from_drag(center, 40, 20, 0, 120);
        char nm[32]; snprintf(nm, sizeof(nm), "drag-roundtrip-s%d", s);
        check(nm, back == s);
    }
    check("drag-top",    con_scroll_from_drag(-50, 40, 20, 0, 120) == 20);
    check("drag-bottom", con_scroll_from_drag(999, 40, 20, 0, 120) == 0);
    check("drag-fits",   con_scroll_from_drag(50, 10, 20, 0, 120) == 0);

    printf("\n=== Results: %d/%d passed ===\n", ok, run);
    return ok == run ? 0 : 1;
}
