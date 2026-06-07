#ifndef P8_EDITOR_H
#define P8_EDITOR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#include "lua.h"
#include "tlsf/tlsf.h"
#include "p8_editor_internal.h"

// Initialize the editor subsystem. Call once after TLSF is ready.
void p8_editor_init(tlsf_t tlsf);

// Enter the editor loop (via the shell, code tab). Allocates buffer on first call.
// If editor buffer is empty and a cart is loaded, auto-loads its __lua__ section.
// ESC returns to caller (state is preserved for re-entry).
void p8_editor_enter(void);

// Load a file into the editor buffer (without entering editor mode).
bool p8_editor_load(const char *path);

// Save the editor buffer. If path is non-NULL/non-empty, sets the filename first.
// Adds .p8 extension if missing. Returns true on success.
bool p8_editor_save(const char *path);

// Register "save" Lua global. ("edit" is registered by the shell.)
void p8_editor_register(lua_State *L);

// Borrowed pointer to the editor's text buffer. Returns NULL if the buffer
// was never allocated; returns non-NULL with *len == 0 if allocated but
// empty. Callers must check BOTH conditions before use.
const char *p8_editor_text(int *len);

// Return the code editor module for use by the shell.
const p8_ed_module *p8_editor_code_module(void);

#ifdef __cplusplus
}
#endif

#endif // P8_EDITOR_H
