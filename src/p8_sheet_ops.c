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

/* Mark-on-push fill never holds more than ~8200 entries for a full
 * 128x128 fill; 16384 is generous. Device builds can shrink this
 * (-DP8_FILL_STACK_DEPTH=8192 halves it to 64 KB). */
#ifndef P8_FILL_STACK_DEPTH
#define P8_FILL_STACK_DEPTH 16384
#endif

void sheet_fill(uint8_t *sheet, int rx, int ry, int rw, int rh,
                int x, int y, int c) {
    if (x < rx || x >= rx + rw || y < ry || y >= ry + rh) return;
    int target = sheet_get(sheet, x, y);
    if (target == (c & 0x0F)) return;
    static int stack[P8_FILL_STACK_DEPTH][2];
    int sp = 0;
    sheet_set(sheet, x, y, c);           /* mark on push */
    stack[sp][0] = x; stack[sp][1] = y; sp++;
    while (sp > 0) {
        sp--;
        int px = stack[sp][0], py = stack[sp][1];
        static const int dx4[] = {-1, 1,  0, 0};
        static const int dy4[] = { 0, 0, -1, 1};
        for (int d = 0; d < 4; d++) {
            int nx = px + dx4[d], ny = py + dy4[d];
            if (nx >= rx && nx < rx + rw && ny >= ry && ny < ry + rh &&
                sheet_get(sheet, nx, ny) == target) {
                sheet_set(sheet, nx, ny, c);  /* mark on push */
                stack[sp][0] = nx; stack[sp][1] = ny; sp++;
            }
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
static uint8_t tmp_px[SHEET_W * SHEET_H]; /* 16 KB static footprint */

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
