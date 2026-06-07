#ifndef P8_EDITOR_SHELL_H
#define P8_EDITOR_SHELL_H

#ifdef __cplusplus
extern "C" {
#endif

#include "lua.h"
#include <stdbool.h>

enum { ED_TAB_CODE = 0, ED_TAB_GFX = 1, ED_TAB_SFX = 2, ED_TAB_MUSIC = 3, ED_TAB_MAP = 4, ED_TAB_COUNT = 5 };

/* Blocking editor workspace. Draws the tab bar, dispatches to the active
   module, returns on ESC. tab = ED_TAB_* or -1 to keep the last tab. */
void p8_editor_shell_enter(int tab);

/* Shared dirty flag (either module sets it; Ctrl+S save clears it). */
void p8_editor_shell_set_dirty(bool d);
bool p8_editor_shell_dirty(void);

/* Register `edit`/`sprites` Lua globals. */
void p8_editor_shell_register(lua_State *L);

/* Request a tab switch, applied by the shell at the top of the next frame.
   Used by modules (the music editor's Enter -> sfx tab jump). */
void p8_editor_shell_request_tab(int tab);

#ifdef __cplusplus
}
#endif
#endif /* P8_EDITOR_SHELL_H */
