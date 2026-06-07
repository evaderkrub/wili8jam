#ifndef P8_SHEET_OPS_H
#define P8_SHEET_OPS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* sheet: 0x2000 bytes, 128x128 4-bit pixels, low nibble = even x */
int  sheet_get(const uint8_t *sheet, int x, int y);              /* 0 if OOB */
void sheet_set(uint8_t *sheet, int x, int y, int c);             /* clip OOB */

/* Flood fill within the rect [rx,rx+rw) x [ry,ry+rh), 4-connected,
 * starting at (x,y), replacing that pixel's color with c. */
void sheet_fill(uint8_t *sheet, int rx, int ry, int rw, int rh,
                int x, int y, int c);

/* Region transforms over [rx,ry] size rw x rh (all clipped to the sheet) */
void sheet_flip_x(uint8_t *sheet, int rx, int ry, int rw, int rh);
void sheet_flip_y(uint8_t *sheet, int rx, int ry, int rw, int rh);
void sheet_rot90 (uint8_t *sheet, int rx, int ry, int rw, int rh); /* square regions only; non-square = no-op */
void sheet_shift (uint8_t *sheet, int rx, int ry, int rw, int rh,
                  int dx, int dy);                                  /* wraps */

/* Copy a region into/out of a packed pixel buffer (1 byte per pixel);
 * pixels[] must be rw*rh bytes. */
void sheet_read_region (const uint8_t *sheet, int rx, int ry, int rw, int rh,
                        uint8_t *pixels);
void sheet_write_region(uint8_t *sheet, int rx, int ry, int rw, int rh,
                        const uint8_t *pixels);

#ifdef __cplusplus
}
#endif
#endif /* P8_SHEET_OPS_H */
