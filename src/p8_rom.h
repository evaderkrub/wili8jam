#ifndef P8_ROM_H
#define P8_ROM_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Cart ROM: the asset sections of the loaded cart, 0x0000-0x42FF.
 *   0x0000-0x1FFF sprites   0x2000-0x2FFF map      0x3000-0x30FF flags
 *   0x3100-0x31FF music     0x3200-0x42FF sfx
 * Loading a cart fills this; the sprite editor writes into it; run/reload
 * copy it into PICO-8 RAM; save serializes it. */
#define P8_ROM_SIZE 0x4300

/* Canonical .p8 format version written by all serializing paths */
#define P8_FORMAT_VERSION 42

uint8_t *p8_rom(void);
bool     p8_rom_loaded(void);
void     p8_rom_set_loaded(bool loaded);

/* Serialize one section from `mem` (any 0x4300+ byte buffer) as .p8 text.
 * Returns bytes written. Buffers must be at least:
 *   gfx 16512, gff 514, map 8224, sfx 10816, music 768 bytes. */
size_t p8_rom_serialize_gfx  (char *out, const uint8_t *mem);
size_t p8_rom_serialize_gff  (char *out, const uint8_t *mem);
size_t p8_rom_serialize_map  (char *out, const uint8_t *mem);
size_t p8_rom_serialize_sfx  (char *out, const uint8_t *mem);
size_t p8_rom_serialize_music(char *out, const uint8_t *mem);

/* Serialize a complete .p8 cart (header, __lua__ with `lua`, then all data
 * sections from `mem`). Writes at most out_cap bytes, returns bytes written
 * or 0 if out_cap is too small.
 * Fixed section bytes: gfx 16512 + gff 514 + map 8224 + sfx 10816 + music 768
 *   + headers/tags 104 = 36938; guard lua_len + 37000 leaves 62 bytes slack. */
size_t p8_rom_serialize_cart(char *out, size_t out_cap,
                             const char *lua, size_t lua_len,
                             const uint8_t *mem);

#ifdef __cplusplus
}
#endif
#endif /* P8_ROM_H */
