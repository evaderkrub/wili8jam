#ifndef P8_EDITOR_GFX_H
#define P8_EDITOR_GFX_H
#include "p8_editor_internal.h"
const p8_ed_module *p8_editor_gfx_module(void);

/* Reset editor state tied to the loaded cart (undo ring, selection,
   current sprite). Call when a cart is (re)loaded. */
void p8_editor_gfx_reset(void);
#endif
