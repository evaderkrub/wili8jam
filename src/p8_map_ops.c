#include "p8_map_ops.h"

int map_addr(int col, int row) {
    if (col < 0 || col > 127 || row < 0 || row > 63) return -1;
    if (row < 32) return 0x2000 + row * 128 + col;
    return 0x1000 + (row - 32) * 128 + col;
}

int map_get(const uint8_t *mem, int col, int row) {
    int a = map_addr(col, row);
    return a < 0 ? 0 : mem[a];
}

void map_set(uint8_t *mem, int col, int row, int tile) {
    int a = map_addr(col, row);
    if (a >= 0) mem[a] = (uint8_t)(tile & 0xFF);
}

void map_fill(uint8_t *mem, int col, int row, int tile) {
    int target = map_get(mem, col, row);
    if (target == (tile & 0xFF)) return;
    static int stack[128 * 64];
    int sp = 0;
    stack[sp++] = row * 128 + col;
    map_set(mem, col, row, tile);
    while (sp > 0) {
        int p = stack[--sp];
        int c = p % 128, r = p / 128;
        const int dc[4] = { 1, -1, 0, 0 }, dr[4] = { 0, 0, 1, -1 };
        for (int i = 0; i < 4; i++) {
            int nc = c + dc[i], nr = r + dr[i];
            if (map_addr(nc, nr) < 0) continue;
            if (map_get(mem, nc, nr) == target) {
                map_set(mem, nc, nr, tile);
                stack[sp++] = nr * 128 + nc;
            }
        }
    }
}

void map_read_region(const uint8_t *mem, int col, int row, int w, int h, uint8_t *buf) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            buf[y * w + x] = (uint8_t)map_get(mem, col + x, row + y);
}

void map_write_region(uint8_t *mem, int col, int row, int w, int h, const uint8_t *buf) {
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            map_set(mem, col + x, row + y, buf[y * w + x]);
}
