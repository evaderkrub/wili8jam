#ifndef P8_MAP_OPS_H
#define P8_MAP_OPS_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure accessors over the packed PICO-8 map. `mem` is laid out like PICO-8
 * memory: map rows 0-31 at 0x2000, rows 32-63 at 0x1000 (shared w/ sprite
 * sheet upper). Cell = 1 byte sprite index 0-255. col 0-127, row 0-63. */

int  map_addr(int col, int row);                 /* byte offset, or -1 if OOB */
int  map_get(const uint8_t *mem, int col, int row);          /* 0 if OOB */
void map_set(uint8_t *mem, int col, int row, int tile);      /* no-op if OOB */

/* 4-connected flood fill of the contiguous same-tile region at (col,row),
 * replacing it with `tile`, bounded to the 128x64 grid. */
void map_fill(uint8_t *mem, int col, int row, int tile);

/* Copy a w x h region (row-major) into/out of buf (w*h bytes); OOB reads 0,
 * OOB writes are skipped. */
void map_read_region (const uint8_t *mem, int col, int row, int w, int h, uint8_t *buf);
void map_write_region(uint8_t *mem, int col, int row, int w, int h, const uint8_t *buf);

#ifdef __cplusplus
}
#endif
#endif /* P8_MAP_OPS_H */
