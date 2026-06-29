// src/fw2/carts_rom.h — baked-in ROM carts (available with no thumb drive).
#ifndef FW2_CARTS_ROM_H
#define FW2_CARTS_ROM_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    const char    *name;   // base filename, e.g. "demo.p8"
    const char    *data;   // .p8 text (NUL-terminated)
    size_t         len;    // byte length (excluding the NUL)
} fw2_cart_t;

extern const fw2_cart_t fw2_carts[];
extern const int        fw2_cart_count;

#ifdef __cplusplus
}
#endif
#endif
