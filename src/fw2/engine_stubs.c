// src/fw2/engine_stubs.c — temporary stubs so gfx.c links without the full engine.
// gfx.c only calls these from rare P8SCII print escapes (\^@ poke, \^s sfx) which
// normal text/shape drawing never hits. Replaced by the real implementations
// (p8_api.c, p8_sfx.c) when the full engine is integrated in Phase 3.
#include <stdint.h>

void p8_print_poke(int addr, const unsigned char *data, int len) {
    (void)addr; (void)data; (void)len;
}

void p8_sfx_play(int n, int channel, int offset, int length) {
    (void)n; (void)channel; (void)offset; (void)length;
}
