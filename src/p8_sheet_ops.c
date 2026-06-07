#include "p8_sheet_ops.h"
#include <string.h>

#define SHEET_W 128
#define SHEET_H 128

int sheet_get(const uint8_t *sheet, int x, int y) {
    if (x < 0 || x >= SHEET_W || y < 0 || y >= SHEET_H) return 0;
    uint8_t b = sheet[y * 64 + (x >> 1)];
    return (x & 1) ? (b >> 4) : (b & 0x0F);
}

void sheet_set(uint8_t *sheet, int x, int y, int c) {
    if (x < 0 || x >= SHEET_W || y < 0 || y >= SHEET_H) return;
    uint8_t *b = &sheet[y * 64 + (x >> 1)];
    if (x & 1) *b = (uint8_t)((*b & 0x0F) | ((c & 0x0F) << 4));
    else       *b = (uint8_t)((*b & 0xF0) | (c & 0x0F));
}

void sheet_fill(uint8_t *sheet, int rx, int ry, int rw, int rh,
                int x, int y, int c) {
    if (x < rx || x >= rx + rw || y < ry || y >= ry + rh) return;
    int target = sheet_get(sheet, x, y);
    if (target == (c & 0x0F)) return;
    /* explicit stack — sheet max 16384 pixels */
    static int stack[16384][2];
    int sp = 0;
    stack[sp][0] = x; stack[sp][1] = y; sp++;
    while (sp > 0) {
        sp--;
        int px = stack[sp][0], py = stack[sp][1];
        if (px < rx || px >= rx + rw || py < ry || py >= ry + rh) continue;
        if (sheet_get(sheet, px, py) != target) continue;
        sheet_set(sheet, px, py, c);
        if (sp < 16380) {
            stack[sp][0] = px - 1; stack[sp][1] = py;     sp++;
            stack[sp][0] = px + 1; stack[sp][1] = py;     sp++;
            stack[sp][0] = px;     stack[sp][1] = py - 1; sp++;
            stack[sp][0] = px;     stack[sp][1] = py + 1; sp++;
        }
    }
}

void sheet_read_region(const uint8_t *sheet, int rx, int ry, int rw, int rh,
                       uint8_t *pixels) {
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            pixels[y * rw + x] = (uint8_t)sheet_get(sheet, rx + x, ry + y);
}

void sheet_write_region(uint8_t *sheet, int rx, int ry, int rw, int rh,
                        const uint8_t *pixels) {
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            sheet_set(sheet, rx + x, ry + y, pixels[y * rw + x]);
}

/* All transforms: read region to a temp pixel buffer, write transformed. */
static uint8_t tmp_px[SHEET_W * SHEET_H];

void sheet_flip_x(uint8_t *sheet, int rx, int ry, int rw, int rh) {
    sheet_read_region(sheet, rx, ry, rw, rh, tmp_px);
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            sheet_set(sheet, rx + x, ry + y, tmp_px[y * rw + (rw - 1 - x)]);
}

void sheet_flip_y(uint8_t *sheet, int rx, int ry, int rw, int rh) {
    sheet_read_region(sheet, rx, ry, rw, rh, tmp_px);
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            sheet_set(sheet, rx + x, ry + y, tmp_px[(rh - 1 - y) * rw + x]);
}

/* Clockwise 90-degree rotation (square regions only).
 * src pixel at (sx, sy) maps to dest (rh-1-sy, sx).
 * Reading from dest's perspective: dest(x,y) = src(y, rw-1-x).
 *
 * Verification with 4x4 test cases:
 *   old(0,0) -> dest x=rh-1-0=3, dest y=0 -> dest(3,0) ✓
 *   old(1,0) -> dest x=rh-1-0=3, dest y=1 -> dest(3,1) ✓
 */
void sheet_rot90(uint8_t *sheet, int rx, int ry, int rw, int rh) {
    if (rw != rh) return;                       /* square regions only */
    sheet_read_region(sheet, rx, ry, rw, rh, tmp_px);
    /* dest(x,y) = src(y, rw-1-x)  =>  tmp_px index: (rw-1-x)*rw + y */
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++)
            sheet_set(sheet, rx + x, ry + y, tmp_px[(rw - 1 - x) * rw + y]);
}

void sheet_shift(uint8_t *sheet, int rx, int ry, int rw, int rh,
                 int dx, int dy) {
    sheet_read_region(sheet, rx, ry, rw, rh, tmp_px);
    for (int y = 0; y < rh; y++)
        for (int x = 0; x < rw; x++) {
            int sx = ((x - dx) % rw + rw) % rw;
            int sy = ((y - dy) % rh + rh) % rh;
            sheet_set(sheet, rx + x, ry + y, tmp_px[sy * rw + sx]);
        }
}
