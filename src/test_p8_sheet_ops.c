/* Build: gcc -o build_test_p8_sheet_ops.exe src/test_p8_sheet_ops.c src/p8_sheet_ops.c -I src -I . */
#include <stdio.h>
#include <string.h>
#include "p8_sheet_ops.h"

static int tests_run = 0, tests_passed = 0;
static void check(const char *name, int ok) {
    tests_run++;
    if (ok) { tests_passed++; printf("PASS [%s]\n", name); }
    else            printf("FAIL [%s]\n", name);
}

static uint8_t sheet[0x2000];

int main(void) {
    /* set/get incl. nibble packing and clipping */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 0xA);
    sheet_set(sheet, 1, 0, 0xB);
    check("set-get", sheet_get(sheet, 0, 0) == 0xA && sheet_get(sheet, 1, 0) == 0xB);
    check("packing", sheet[0] == 0xBA);          /* low nibble = x even */
    sheet_set(sheet, -1, 0, 5); sheet_set(sheet, 128, 0, 5);
    sheet_set(sheet, 0, -1, 5); sheet_set(sheet, 0, 128, 5);
    check("clip-oob-get", sheet_get(sheet, -1, 0) == 0 && sheet_get(sheet, 128, 127) == 0);

    /* fill: 2x2 island of color 3 inside an 8x8 region of 0 */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 2, 2, 3); sheet_set(sheet, 3, 2, 3);
    sheet_set(sheet, 2, 3, 3); sheet_set(sheet, 3, 3, 3);
    sheet_fill(sheet, 0, 0, 8, 8, 0, 0, 7);      /* fill background with 7 */
    check("fill-bg", sheet_get(sheet, 0, 0) == 7 && sheet_get(sheet, 7, 7) == 7);
    check("fill-island-kept", sheet_get(sheet, 2, 2) == 3 && sheet_get(sheet, 3, 3) == 3);
    check("fill-stays-in-rect", sheet_get(sheet, 8, 0) == 0 && sheet_get(sheet, 0, 8) == 0);
    /* fill with same color must terminate (no infinite loop) */
    sheet_fill(sheet, 0, 0, 8, 8, 0, 0, 7);
    check("fill-same-color-noop", sheet_get(sheet, 0, 0) == 7);

    /* flip_x on 4x4: pixel (0,0) <-> (3,0) */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 1); sheet_set(sheet, 1, 1, 2);
    sheet_flip_x(sheet, 0, 0, 4, 4);
    check("flip-x", sheet_get(sheet, 3, 0) == 1 && sheet_get(sheet, 2, 1) == 2
                 && sheet_get(sheet, 0, 0) == 0);

    /* flip_y on 4x4: pixel (0,0) <-> (0,3) */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 1);
    sheet_flip_y(sheet, 0, 0, 4, 4);
    check("flip-y", sheet_get(sheet, 0, 3) == 1 && sheet_get(sheet, 0, 0) == 0);

    /* rot90 (clockwise) on 4x4: dest(x,y) = src(rh-1-x, y)?? — the CONTRACT:
       a pixel at (0,0) lands at (3,0); a pixel at (1,0) lands at (3,1). */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 1); sheet_set(sheet, 1, 0, 2);
    sheet_rot90(sheet, 0, 0, 4, 4);
    check("rot90", sheet_get(sheet, 3, 0) == 1 && sheet_get(sheet, 3, 1) == 2);
    /* non-square: no-op */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 9);
    sheet_rot90(sheet, 0, 0, 4, 2);
    check("rot90-nonsquare-noop", sheet_get(sheet, 0, 0) == 9);

    /* shift wraps: shift right by 1 in 4x4, (3,0) wraps to (0,0) */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 3, 0, 9);
    sheet_shift(sheet, 0, 0, 4, 4, 1, 0);
    check("shift-wrap", sheet_get(sheet, 0, 0) == 9 && sheet_get(sheet, 3, 0) == 0);

    /* region read/write round trip at an odd x offset (nibble misalign) */
    memset(sheet, 0, sizeof(sheet));
    uint8_t px[6] = { 1, 2, 3, 4, 5, 6 };       /* 3x2 region */
    sheet_write_region(sheet, 5, 9, 3, 2, px);
    uint8_t back[6] = {0};
    sheet_read_region(sheet, 5, 9, 3, 2, back);
    check("region-roundtrip", memcmp(px, back, 6) == 0);
    check("region-placed", sheet_get(sheet, 5, 9) == 1 && sheet_get(sheet, 7, 10) == 6);

    /* fill starting inside a colored island: island recolors, bg untouched */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 2, 2, 3); sheet_set(sheet, 3, 2, 3);
    sheet_set(sheet, 2, 3, 3); sheet_set(sheet, 3, 3, 3);
    sheet_fill(sheet, 0, 0, 8, 8, 2, 2, 9);
    check("fill-inside-island", sheet_get(sheet, 2, 2) == 9 && sheet_get(sheet, 3, 3) == 9);
    check("fill-inside-bg-untouched", sheet_get(sheet, 0, 0) == 0 && sheet_get(sheet, 7, 7) == 0);

    /* full-sheet fill must complete (mark-on-push regression test) */
    memset(sheet, 0, sizeof(sheet));
    sheet_fill(sheet, 0, 0, 128, 128, 64, 64, 5);
    int all5 = 1;
    for (int y = 0; y < 128 && all5; y++)
        for (int x = 0; x < 128; x++)
            if (sheet_get(sheet, x, y) != 5) { all5 = 0; break; }
    check("fill-full-sheet", all5);

    /* rot90 2x2: [[1,2],[3,4]] rotates clockwise to [[3,1],[4,2]] */
    memset(sheet, 0, sizeof(sheet));
    sheet_set(sheet, 0, 0, 1); sheet_set(sheet, 1, 0, 2);
    sheet_set(sheet, 0, 1, 3); sheet_set(sheet, 1, 1, 4);
    sheet_rot90(sheet, 0, 0, 2, 2);
    check("rot90-2x2", sheet_get(sheet, 0, 0) == 3 && sheet_get(sheet, 1, 0) == 1
                    && sheet_get(sheet, 0, 1) == 4 && sheet_get(sheet, 1, 1) == 2);

    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
