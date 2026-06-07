#ifndef P8_SFX_OPS_H
#define P8_SFX_OPS_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Pure accessors over the packed PICO-8 audio formats. `mem` is any buffer
 * laid out like PICO-8 memory (the cart ROM or vram):
 *   music 0x3100-0x31FF, sfx 0x3200-0x42FF.
 * All setters mask values to their field widths. */

/* --- SFX notes: sfx 0-63, note 0-31 --- */
typedef struct {
    uint8_t pitch;     /* 0-63 */
    uint8_t wave;      /* 0-7  */
    uint8_t volume;    /* 0-7  */
    uint8_t effect;    /* 0-7  */
    bool    custom;    /* SFX-as-instrument flag */
} p8_note;

p8_note sfx_note_get(const uint8_t *mem, int sfx, int note);
void    sfx_note_set(uint8_t *mem, int sfx, int note, p8_note n);

/* --- SFX header bytes --- */
uint8_t sfx_speed_get(const uint8_t *mem, int sfx);
void    sfx_speed_set(uint8_t *mem, int sfx, int speed);        /* 0-255 */
uint8_t sfx_loop_start_get(const uint8_t *mem, int sfx);
void    sfx_loop_start_set(uint8_t *mem, int sfx, int v);       /* 0-63 */
uint8_t sfx_loop_end_get(const uint8_t *mem, int sfx);
void    sfx_loop_end_set(uint8_t *mem, int sfx, int v);         /* 0-63 */

/* --- Music patterns: pattern 0-63, channel 0-3 --- */
int  music_sfx_get(const uint8_t *mem, int pat, int ch);        /* 0-63 */
void music_sfx_set(uint8_t *mem, int pat, int ch, int sfx);
bool music_enabled_get(const uint8_t *mem, int pat, int ch);
void music_enabled_set(uint8_t *mem, int pat, int ch, bool on);
/* flag: 0 = loop-begin (bit7 of ch0), 1 = loop-end (ch1), 2 = stop (ch2) */
bool music_flag_get(const uint8_t *mem, int pat, int flag);
void music_flag_set(uint8_t *mem, int pat, int flag, bool on);

#ifdef __cplusplus
}
#endif
#endif /* P8_SFX_OPS_H */
