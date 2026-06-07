#include "p8_sfx_ops.h"

#define SFX_BASE   0x3200
#define SFX_REC    68
#define MUSIC_BASE 0x3100

static int note_addr(int sfx, int note) {
    return SFX_BASE + (sfx & 63) * SFX_REC + (note & 31) * 2;
}
static int hdr_addr(int sfx, int byte) {
    return SFX_BASE + (sfx & 63) * SFX_REC + 64 + byte;
}
static int pat_addr(int pat, int ch) {
    return MUSIC_BASE + (pat & 63) * 4 + (ch & 3);
}

p8_note sfx_note_get(const uint8_t *mem, int sfx, int note) {
    int a = note_addr(sfx, note);
    uint16_t w = (uint16_t)(mem[a] | (mem[a + 1] << 8));
    p8_note n;
    n.custom = (w & 1) != 0;
    n.pitch  = (uint8_t)((w >> 1) & 0x3F);
    n.wave   = (uint8_t)((w >> 7) & 0x07);
    n.volume = (uint8_t)((w >> 10) & 0x07);
    n.effect = (uint8_t)((w >> 13) & 0x07);
    return n;
}

void sfx_note_set(uint8_t *mem, int sfx, int note, p8_note n) {
    uint16_t w = (uint16_t)((n.custom ? 1 : 0)
                | ((n.pitch & 0x3F) << 1)
                | ((n.wave & 0x07) << 7)
                | ((n.volume & 0x07) << 10)
                | ((n.effect & 0x07) << 13));
    int a = note_addr(sfx, note);
    mem[a]     = (uint8_t)(w & 0xFF);
    mem[a + 1] = (uint8_t)(w >> 8);
}

uint8_t sfx_speed_get(const uint8_t *mem, int sfx)      { return mem[hdr_addr(sfx, 1)]; }
void    sfx_speed_set(uint8_t *mem, int sfx, int v)     { mem[hdr_addr(sfx, 1)] = (uint8_t)(v & 0xFF); }
uint8_t sfx_loop_start_get(const uint8_t *mem, int sfx) { return mem[hdr_addr(sfx, 2)]; }
void    sfx_loop_start_set(uint8_t *mem, int sfx, int v){ mem[hdr_addr(sfx, 2)] = (uint8_t)(v & 0x3F); }
uint8_t sfx_loop_end_get(const uint8_t *mem, int sfx)   { return mem[hdr_addr(sfx, 3)]; }
void    sfx_loop_end_set(uint8_t *mem, int sfx, int v)  { mem[hdr_addr(sfx, 3)] = (uint8_t)(v & 0x3F); }

int  music_sfx_get(const uint8_t *mem, int pat, int ch) { return mem[pat_addr(pat, ch)] & 0x3F; }
void music_sfx_set(uint8_t *mem, int pat, int ch, int sfx) {
    int a = pat_addr(pat, ch);
    mem[a] = (uint8_t)((mem[a] & 0xC0) | (sfx & 0x3F));
}
bool music_enabled_get(const uint8_t *mem, int pat, int ch) {
    return (mem[pat_addr(pat, ch)] & 0x40) == 0;
}
void music_enabled_set(uint8_t *mem, int pat, int ch, bool on) {
    int a = pat_addr(pat, ch);
    if (on) mem[a] &= (uint8_t)~0x40;
    else    mem[a] |= 0x40;
}
bool music_flag_get(const uint8_t *mem, int pat, int flag) {
    if (flag < 0 || flag > 2) return false;
    return (mem[pat_addr(pat, flag)] & 0x80) != 0;
}
void music_flag_set(uint8_t *mem, int pat, int flag, bool on) {
    if (flag < 0 || flag > 2) return;
    int a = pat_addr(pat, flag);
    if (on) mem[a] |= 0x80;
    else    mem[a] &= (uint8_t)~0x80;
}
