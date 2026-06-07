/* Host-side test for p8_rom serialization.
 * Build: gcc -o build_test_p8_rom.exe src/test_p8_rom.c src/p8_rom.c -I src -I .
 */
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "p8_rom.h"

static int tests_run = 0, tests_passed = 0;

static void check(const char *name, int ok) {
    tests_run++;
    if (ok) { tests_passed++; printf("PASS [%s]\n", name); }
    else            printf("FAIL [%s]\n", name);
}

/* Tiny hex-pair reader used to re-parse serialized output */
static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    return -1;
}

int main(void) {
    static uint8_t mem[P8_ROM_SIZE];
    static char out[40000];

    /* --- gfx: nibble order. PICO-8 stores 2 pixels per byte, LOW nibble
       is the LEFT pixel. Pixel (x=0,y=0)=0xA, (x=1,y=0)=0xB => byte 0xBA,
       serialized text row 0 must start "ab". --- */
    memset(mem, 0, sizeof(mem));
    mem[0] = 0xBA;
    size_t n = p8_rom_serialize_gfx(out, mem);
    check("gfx-size", n == 16512);             /* 128 rows * (128 hex + \n) */
    check("gfx-first-pixels", out[0] == 'a' && out[1] == 'b');
    check("gfx-row-newline", out[128] == '\n');

    /* --- gff: 2 lines of 128 hex pairs. flags[0]=0x83 => "83". --- */
    memset(mem, 0, sizeof(mem));
    mem[0x3000] = 0x83;
    n = p8_rom_serialize_gff(out, mem);
    check("gff-size", n == 514);               /* 2 * (256 hex + \n) */
    check("gff-first-byte", out[0] == '8' && out[1] == '3');

    /* --- map: 32 rows of 256 hex chars; byte 0x2000=0x4F => "4f". --- */
    memset(mem, 0, sizeof(mem));
    mem[0x2000] = 0x4F;
    n = p8_rom_serialize_map(out, mem);
    check("map-size", n == 32 * 257);
    check("map-first-byte", out[0] == '4' && out[1] == 'f');

    /* --- full cart: round-trip the gfx section through the text. --- */
    memset(mem, 0, sizeof(mem));
    for (int i = 0; i < 0x2000; i++) mem[i] = (uint8_t)(i * 7 + 3);
    mem[0x3000] = 0x55;
    const char *code = "x=1\nprint(x)\n";
    n = p8_rom_serialize_cart(out, sizeof(out), code, strlen(code), mem);
    check("cart-nonzero", n > 0);
    check("cart-header", strncmp(out, "pico-8 cartridge", 16) == 0);
    char *lua = strstr(out, "__lua__\n");
    check("cart-has-lua", lua && strncmp(lua + 8, code, strlen(code)) == 0);

    char *gfx = strstr(out, "__gfx__\n");
    check("cart-has-gfx", gfx != NULL);
    if (gfx) {
        const char *p = gfx + 8;
        uint8_t back[0x2000]; int ok = 1; int bi = 0;
        for (int row = 0; row < 128 && ok; row++) {
            for (int col = 0; col < 128; col += 2) {
                int hi_px = hexv(p[col + 1]), lo_px = hexv(p[col]);
                if (hi_px < 0 || lo_px < 0) { ok = 0; break; }
                back[bi++] = (uint8_t)((hi_px << 4) | lo_px);
            }
            p += 129; /* 128 hex + newline */
        }
        check("cart-gfx-roundtrip", ok && memcmp(back, mem, 0x2000) == 0);
    }

    /* --- rom accessor --- */
    uint8_t *rom = p8_rom();
    check("rom-non-null", rom != NULL);
    p8_rom_set_loaded(true);
    check("rom-loaded-flag", p8_rom_loaded());

    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
