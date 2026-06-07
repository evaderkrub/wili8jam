#ifndef P8_EDITOR_SFX_H
#define P8_EDITOR_SFX_H
#include "p8_editor_internal.h"
const p8_ed_module *p8_editor_sfx_module(void);
/* Reset cart-tied state (undo ring, current sfx, cursor); stops preview. */
void p8_editor_sfx_reset(void);
/* Open the sfx tab focused on a given sfx (music tab jump). */
void p8_editor_sfx_focus(int sfx);
/* Shared audio undo ring (snapshots music+sfx region). The music editor
   (p8_editor_music.c) pushes/undos through these too. */
void p8_sfx_undo_push(void);
void p8_sfx_undo_do(void);
void p8_sfx_undo_redo(void);
#endif
