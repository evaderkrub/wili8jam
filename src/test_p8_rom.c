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

    /* --- sfx: size check. 64 lines x (8 header + 32*5 note + 1 newline)
       = 64 * 169 = 10816 bytes. --- */
    memset(mem, 0, sizeof(mem));
    n = p8_rom_serialize_sfx(out, mem);
    check("sfx-size", n == 10816);

    /* --- sfx: value check.
       Header bytes {0x00,0x10,0x00,0x00} at addr+64..+67 → "00100000".
       Note0: pitch=0x24, custom=0, waveform=2, volume=5, effect=3.
       word = (0<<0)|(0x24<<1)|(2<<7)|(5<<10)|(3<<13) = 0x7548
       lo=0x48, hi=0x75
       Serializer: pitch=(0x7548>>1)&0x3F=0x24, custom=0, waveform=2, vol=5, eff=3
       Output: PP='2','4' W=(0<<3|2)='2' V='5' E='3' → "24253"
       First line starts: "00100000" + "24253" --- */
    memset(mem, 0, sizeof(mem));
    mem[0x3200 + 64] = 0x00;   /* editor mode */
    mem[0x3200 + 65] = 0x10;   /* speed */
    mem[0x3200 + 66] = 0x00;   /* loop start */
    mem[0x3200 + 67] = 0x00;   /* loop end */
    {
        /* pitch=0x24, custom=0, waveform=2, volume=5, effect=3 */
        uint16_t word = (uint16_t)((0 << 0) | (0x24 << 1) | (2 << 7) | (5 << 10) | (3 << 13));
        mem[0x3200 + 0] = (uint8_t)(word & 0xFF);
        mem[0x3200 + 1] = (uint8_t)(word >> 8);
    }
    n = p8_rom_serialize_sfx(out, mem);
    check("sfx-value-header", strncmp(out, "00100000", 8) == 0);
    check("sfx-value-note0",  strncmp(out + 8, "24253", 5) == 0);

    /* --- sfx: full round-trip. Fill region 0x3200..0x42FF with valid fields,
       serialize, re-parse, memcmp. --- */
    memset(mem, 0, sizeof(mem));
    for (int i = 0; i < 64; i++) {
        int addr = 0x3200 + i * 68;
        /* Header bytes at +64..+67 */
        mem[addr + 64] = (uint8_t)(i & 0xFF);
        mem[addr + 65] = (uint8_t)((i * 2) & 0xFF);
        mem[addr + 66] = (uint8_t)(i & 0x3F);
        mem[addr + 67] = (uint8_t)((63 - i) & 0x3F);
        /* 32 notes */
        for (int nn = 0; nn < 32; nn++) {
            uint16_t word = (uint16_t)(
                ((nn & 0x3F) << 1) |
                ((i & 1)) |
                (((nn + i) & 7) << 7) |
                ((((nn * 3) + i) & 7) << 10) |
                (((nn + i * 5) & 7) << 13)
            );
            mem[addr + nn * 2]     = (uint8_t)(word & 0xFF);
            mem[addr + nn * 2 + 1] = (uint8_t)(word >> 8);
        }
    }
    n = p8_rom_serialize_sfx(out, mem);
    check("sfx-roundtrip-size", n == 10816);
    {
        /* Re-parse the text back into a scratch buffer and compare */
        static uint8_t sfx_back[64 * 68];
        memset(sfx_back, 0, sizeof(sfx_back));
        const char *p = out;
        int ok = 1;
        for (int i = 0; i < 64 && ok; i++) {
            int base = i * 68;
            /* 4 header bytes */
            for (int h = 0; h < 4; h++) {
                int hi = hexv(p[0]), lo = hexv(p[1]);
                if (hi < 0 || lo < 0) { ok = 0; break; }
                sfx_back[base + 64 + h] = (uint8_t)((hi << 4) | lo);
                p += 2;
            }
            /* 32 notes x 5 chars PPWVE */
            for (int nn = 0; nn < 32 && ok; nn++) {
                int pp_hi = hexv(p[0]), pp_lo = hexv(p[1]);
                int w_nib = hexv(p[2]);
                int v_nib = hexv(p[3]);
                int e_nib = hexv(p[4]);
                if (pp_hi < 0 || pp_lo < 0 || w_nib < 0 || v_nib < 0 || e_nib < 0)
                    { ok = 0; break; }
                int pitch    = ((pp_hi << 4) | pp_lo) & 0x3F;
                int custom   = (w_nib >> 3) & 1;
                int waveform = w_nib & 7;
                int volume   = v_nib & 7;
                int effect   = e_nib & 7;
                uint16_t word = (uint16_t)(
                    (custom   << 0)  |
                    (pitch    << 1)  |
                    (waveform << 7)  |
                    (volume   << 10) |
                    (effect   << 13)
                );
                sfx_back[base + nn * 2]     = (uint8_t)(word & 0xFF);
                sfx_back[base + nn * 2 + 1] = (uint8_t)(word >> 8);
                p += 5;
            }
            p++; /* newline */
        }
        check("sfx-roundtrip-parse", ok);
        if (ok) {
            int match = 1;
            for (int i = 0; i < 64 && match; i++) {
                int addr = 0x3200 + i * 68;
                for (int b = 0; b < 68; b++) {
                    if (sfx_back[i * 68 + b] != mem[addr + b]) { match = 0; break; }
                }
            }
            check("sfx-roundtrip-match", match);
        }
    }

    /* --- music: size check. 64 lines x (2 flags + space + 8 channel + newline)
       = 64 * 12 = 768 bytes. --- */
    memset(mem, 0, sizeof(mem));
    n = p8_rom_serialize_music(out, mem);
    check("music-size", n == 768);

    /* --- music: value check.
       mem[0x3100..0x3103] = {0x85, 0x06, 0x07, 0x08}
       ch[0]=0x85 → bit7 set → flags|=0x01, output ch=0x05
       ch[1]=0x06 → bit7 clear → flags unchanged, output ch=0x06
       ch[2]=0x07 → bit7 clear → flags unchanged, output ch=0x07
       ch[3]=0x08 → no flag bit, output ch=0x08
       flags=0x01 → "01"
       line: "01 05060708\n" --- */
    memset(mem, 0, sizeof(mem));
    mem[0x3100] = 0x80 | 0x05;   /* ch0: loop_begin flag + sfx 5 */
    mem[0x3101] = 0x06;
    mem[0x3102] = 0x07;
    mem[0x3103] = 0x08;
    n = p8_rom_serialize_music(out, mem);
    check("music-value-size",    n == 768);
    check("music-value-flags",   strncmp(out, "01", 2) == 0);
    check("music-value-space",   out[2] == ' ');
    check("music-value-channel", strncmp(out + 3, "05060708", 8) == 0);
    check("music-value-newline", out[11] == '\n');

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

    /* --- cap guard: serialize with insufficient buffer returns 0. --- */
    {
        static char small[100];
        const char *tiny_code = "x=1\n";
        size_t r = p8_rom_serialize_cart(small, 100, tiny_code, strlen(tiny_code), mem);
        check("cart-cap-guard", r == 0);
    }

    /* --- rom accessor --- */
    uint8_t *rom = p8_rom();
    check("rom-non-null", rom != NULL);
    p8_rom_set_loaded(true);
    check("rom-loaded-flag", p8_rom_loaded());

    printf("\n=== Results: %d/%d passed ===\n", tests_passed, tests_run);
    return tests_passed == tests_run ? 0 : 1;
}
