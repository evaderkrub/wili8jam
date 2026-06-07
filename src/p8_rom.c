#include "p8_rom.h"
#include <stdio.h>
#include <string.h>

static const char hex_chars[] = "0123456789abcdef";

static uint8_t rom[P8_ROM_SIZE];
static bool    rom_loaded = false;

uint8_t *p8_rom(void)             { return rom; }
bool     p8_rom_loaded(void)      { return rom_loaded; }
void     p8_rom_set_loaded(bool l) { rom_loaded = l; }

/* Serialize __gfx__ section from virtual memory (0x0000-0x1FFF).
 * 128 rows of 128 hex nibbles each + newline = 129 chars per row.
 * Total: 128 * 129 = 16512 chars. */
size_t p8_rom_serialize_gfx(char *out, const uint8_t *mem) {
    char *p = out;
    for (int row = 0; row < 128; row++) {
        for (int col = 0; col < 128; col++) {
            int addr = row * 64 + col / 2;
            int nib = (col & 1) ? ((mem[addr] >> 4) & 0xF) : (mem[addr] & 0xF);
            *p++ = hex_chars[nib];
        }
        *p++ = '\n';
    }
    return (size_t)(p - out);
}

/* Serialize __gff__ section (0x3000-0x30FF): 2 lines of 128 hex pairs. */
size_t p8_rom_serialize_gff(char *out, const uint8_t *mem) {
    char *p = out;
    for (int line = 0; line < 2; line++) {
        for (int i = 0; i < 128; i++) {
            uint8_t v = mem[0x3000 + line * 128 + i];
            *p++ = hex_chars[(v >> 4) & 0xF];
            *p++ = hex_chars[v & 0xF];
        }
        *p++ = '\n';
    }
    return (size_t)(p - out);
}

/* Serialize __map__ section (0x2000-0x2FFF): 32 lines of 256 hex chars. */
size_t p8_rom_serialize_map(char *out, const uint8_t *mem) {
    char *p = out;
    for (int row = 0; row < 32; row++) {
        for (int col = 0; col < 128; col++) {
            uint8_t v = mem[0x2000 + row * 128 + col];
            *p++ = hex_chars[(v >> 4) & 0xF];
            *p++ = hex_chars[v & 0xF];
        }
        *p++ = '\n';
    }
    return (size_t)(p - out);
}

/* Serialize __sfx__ section (0x3200-0x42FF): 64 lines of 168 hex chars.
 * Format: EE SS LL NN + 32 notes x 5 hex chars (PPWVE) */
size_t p8_rom_serialize_sfx(char *out, const uint8_t *mem) {
    char *p = out;
    for (int sfx = 0; sfx < 64; sfx++) {
        int addr = 0x3200 + sfx * 68;
        /* Header: editor mode, speed, loop start, loop end (bytes 64-67) */
        for (int h = 0; h < 4; h++) {
            uint8_t v = mem[addr + 64 + h];
            *p++ = hex_chars[(v >> 4) & 0xF];
            *p++ = hex_chars[v & 0xF];
        }
        /* 32 notes: decode 16-bit LE -> 5 hex chars PPWVE */
        for (int n = 0; n < 32; n++) {
            uint16_t word = (uint16_t)(mem[addr + n * 2] | (mem[addr + n * 2 + 1] << 8));
            int pitch    = (word >> 1) & 0x3F;
            int custom   = word & 1;
            int waveform = (word >> 7) & 7;
            int volume   = (word >> 10) & 7;
            int effect   = (word >> 13) & 7;
            *p++ = hex_chars[(pitch >> 4) & 0xF];
            *p++ = hex_chars[pitch & 0xF];
            *p++ = hex_chars[(custom << 3) | waveform];
            *p++ = hex_chars[volume];
            *p++ = hex_chars[effect];
        }
        *p++ = '\n';
    }
    return (size_t)(p - out);
}

/* Serialize __music__ section (0x3100-0x31FF): 64 lines of "FF AABBCCDD".
 * Memory: 4 bytes/pattern, flags in bit 7 of ch bytes 0-2. */
size_t p8_rom_serialize_music(char *out, const uint8_t *mem) {
    char *p = out;
    for (int pat = 0; pat < 64; pat++) {
        int addr = 0x3100 + pat * 4;
        uint8_t ch[4];
        for (int c = 0; c < 4; c++) ch[c] = mem[addr + c];

        /* Extract flags from bit 7 of channels 0-2 */
        uint8_t flags = 0;
        if (ch[0] & 0x80) flags |= 0x01;
        if (ch[1] & 0x80) flags |= 0x02;
        if (ch[2] & 0x80) flags |= 0x04;

        /* Clear flag bits from channel bytes for output */
        ch[0] &= 0x7F;
        ch[1] &= 0x7F;
        ch[2] &= 0x7F;

        *p++ = hex_chars[(flags >> 4) & 0xF];
        *p++ = hex_chars[flags & 0xF];
        *p++ = ' ';
        for (int c = 0; c < 4; c++) {
            *p++ = hex_chars[(ch[c] >> 4) & 0xF];
            *p++ = hex_chars[ch[c] & 0xF];
        }
        *p++ = '\n';
    }
    return (size_t)(p - out);
}

size_t p8_rom_serialize_cart(char *out, size_t out_cap,
                             const char *lua, size_t lua_len,
                             const uint8_t *mem) {
    /* Fixed bytes: gfx 16512 + gff 514 + map 8224 + sfx 10816 + music 768
       + headers/tags 104 = 36938; guard lua_len+37000 leaves 62 bytes slack. */
    if (out_cap < lua_len + 37000) return 0;
    char *p = out;
    p += sprintf(p, "pico-8 cartridge // http://www.pico-8.com\nversion %d\n", P8_FORMAT_VERSION);
    p += sprintf(p, "__lua__\n");
    if (lua_len > 0) { memcpy(p, lua, lua_len); p += lua_len; }
    if (lua_len == 0 || lua[lua_len-1] != '\n') *p++ = '\n';
    p += sprintf(p, "__gfx__\n");   p += p8_rom_serialize_gfx(p, mem);
    p += sprintf(p, "__gff__\n");   p += p8_rom_serialize_gff(p, mem);
    p += sprintf(p, "__map__\n");   p += p8_rom_serialize_map(p, mem);
    p += sprintf(p, "__sfx__\n");   p += p8_rom_serialize_sfx(p, mem);
    p += sprintf(p, "__music__\n"); p += p8_rom_serialize_music(p, mem);
    return (size_t)(p - out);
}
