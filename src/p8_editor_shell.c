/* Editor workspace shell: blocking loop, tab bar, ESC, Ctrl+S.
   Modules: code editor (p8_editor.c), sprite editor (p8_editor_gfx.c). */
#include "p8_editor_shell.h"
#include "p8_editor_internal.h"
#include "p8_editor.h"
#include "p8_editor_gfx.h"
#include "p8_editor_sfx.h"
#include "p8_editor_music.h"
#include "p8_editor_map.h"
#include "p8_cart.h"
#include "p8_console.h"
#include "gfx.h"
#include "input.h"
#include "tusb.h"
#include "pico/stdlib.h"

#include "lauxlib.h"

#include <stdio.h>
#include <string.h>

/* -- shared key-repeat helpers (declared in p8_editor_internal.h) -- */
static unsigned char khold[256];

bool ed_kp(unsigned char kc) {
    if (!input_key(kc)) { khold[kc] = 0; return false; }
    if (khold[kc] < 255) khold[kc]++;
    if (khold[kc] == 1) return true;
    if (khold[kc] < 15) return false;
    return ((khold[kc] - 15) % 3 == 0);
}
bool ed_kp_once(unsigned char kc) {
    if (!input_key(kc)) { khold[kc] = 0; return false; }
    if (khold[kc] < 255) khold[kc]++;
    return khold[kc] == 1;
}
bool ed_ctrl_held(void)  { return input_key(K_LCTRL) || input_key(K_RCTRL); }
bool ed_shift_held(void) { return input_key(K_LSHIFT) || input_key(K_RSHIFT); }

/* -- shell state -- */
static int active_tab = ED_TAB_CODE;
static const p8_ed_module *modules[ED_TAB_COUNT];

/* 5x5 monochrome tab icons (bit b of row r set => pixel (b,r) lit).
   Order matches ED_TAB_*: code, sprite, sfx, music, map. */
static const unsigned char tab_icons[ED_TAB_COUNT][5] = {
    { 0x1F, 0x00, 0x1F, 0x00, 0x1F },  /* code: stacked lines */
    { 0x0E, 0x1F, 0x1F, 0x1F, 0x0E },  /* sprite: filled blob */
    { 0x04, 0x0E, 0x15, 0x04, 0x04 },  /* sfx: up arrow / wave */
    { 0x03, 0x05, 0x1D, 0x1C, 0x00 },  /* music: note */
    { 0x1F, 0x15, 0x1F, 0x15, 0x1F },  /* map: grid */
};
static void draw_tab_icon(int x0, int tab, int color) {
    const unsigned char *g = tab_icons[tab];
    for (int r = 0; r < 5; r++)
        for (int b = 0; b < 5; b++)
            if (g[r] & (1 << b)) gfx_pset(x0 + b, r, color);
}

/* transient status message (save feedback), drawn over the cart name */
static char status_msg[32];
static int  status_ttl = 0;     /* frames remaining */
static int  status_col = 7;

static bool shell_dirty = false;
void p8_editor_shell_set_dirty(bool d) { shell_dirty = d; }
bool p8_editor_shell_dirty(void)       { return shell_dirty; }

static int requested_tab = -1;
void p8_editor_shell_request_tab(int tab) { requested_tab = tab; }

static void switch_tab(int tab) {
    if (tab == active_tab || tab < 0 || tab >= ED_TAB_COUNT) return;
    if (modules[active_tab]->leave) modules[active_tab]->leave();
    active_tab = tab;
    if (modules[active_tab]->enter) modules[active_tab]->enter();
    /* reset key-repeat so held keys don't fire into the new module */
    memset(khold, 0, sizeof(khold));
}

static void draw_topbar(void) {
    gfx_rectfill(0, 0, 127, 5, 2);                  /* maroon bar */
    if (status_ttl > 0) {
        status_ttl--;
        gfx_print_w(status_msg, 30, 0, status_col, 4);
    } else {
        const char *path = p8_cart_get_path();
        const char *name = path;
        const char *sl = path ? strrchr(path, '/') : NULL;
        if (sl) name = sl + 1;
        if (!name || !name[0]) name = "[new]";
        char hdr[24];
        snprintf(hdr, sizeof(hdr), "%.5s%s", name, shell_dirty ? "*" : "");
        gfx_print_w(hdr, 30, 0, 7, 4);
    }
    for (int t = 0; t < ED_TAB_COUNT; t++) {
        int x0 = 128 - (ED_TAB_COUNT - t) * 15;
        gfx_rectfill(x0, 0, x0 + 13, 5, t == active_tab ? 8 : 5);
        draw_tab_icon(x0 + 4, t, t == active_tab ? 7 : 6);
    }
}

static void topbar_click(void) {
    static unsigned char prev_btn = 0;
    unsigned char btn = input_mouse_buttons();
    bool pressed = (btn & 0x01) && !(prev_btn & 0x01);
    prev_btn = btn;
    if (!pressed) return;
    int mx = input_mouse_x(), my = input_mouse_y();
    if (my > 5) return;
    for (int t = 0; t < ED_TAB_COUNT; t++) {
        int x0 = 128 - (ED_TAB_COUNT - t) * 15;
        if (mx >= x0 && mx <= x0 + 13) switch_tab(t);
    }
}

void p8_editor_shell_enter(int tab) {
    modules[ED_TAB_CODE]  = p8_editor_code_module();
    modules[ED_TAB_GFX]   = p8_editor_gfx_module();
    modules[ED_TAB_SFX]   = p8_editor_sfx_module();
    modules[ED_TAB_MUSIC] = p8_editor_music_module();
    modules[ED_TAB_MAP]   = p8_editor_map_module();

    if (tab >= 0 && tab < ED_TAB_COUNT) active_tab = tab;

    input_flush();
    memset(khold, 0, sizeof(khold));
    while (input_key(K_ESC)) { tuh_task(); input_update(); sleep_ms(10); }

    if (modules[active_tab]->enter) modules[active_tab]->enter();

    while (true) {
        tuh_task();
        input_update();

        if (ed_kp(K_ESC)) break;

        bool alt = input_key(K_LALT) || input_key(K_RALT);
        if (alt && ed_kp(K_LEFT))  switch_tab((active_tab + ED_TAB_COUNT - 1) % ED_TAB_COUNT);
        if (alt && ed_kp(K_RIGHT)) switch_tab((active_tab + 1) % ED_TAB_COUNT);
        topbar_click();
        if (requested_tab >= 0) { switch_tab(requested_tab); requested_tab = -1; }

        /* Ctrl+S: save whole cart (status shows in the top bar) */
        if (ed_ctrl_held() && ed_kp(K_S)) {
            if (p8_editor_save(NULL)) {
                shell_dirty = false;
                snprintf(status_msg, sizeof(status_msg), "saved");
                status_ttl = 90; status_col = 11;
            } else {
                snprintf(status_msg, sizeof(status_msg), "save failed");
                status_ttl = 180; status_col = 8;
            }
        }

        modules[active_tab]->handle_input();
        modules[active_tab]->draw();
        draw_topbar();
        gfx_flip();
        sleep_ms(16);
    }

    if (modules[active_tab]->leave) modules[active_tab]->leave();
    input_flush();
    if (shell_dirty)
        p8_console_print("unsaved changes - use save\n");
}

/* -- Lua bindings -- */

static int lua_edit2(lua_State *L) {
    const char *path = luaL_optstring(L, 1, "");
    if (path[0] != '\0') p8_editor_load(path);
    p8_editor_shell_enter(-1);    /* keep last tab */
    p8_console_draw(); gfx_flip();
    return 0;
}

static int lua_sprites(lua_State *L) {
    (void)L;
    p8_editor_shell_enter(ED_TAB_GFX);
    p8_console_draw(); gfx_flip();
    return 0;
}

void p8_editor_shell_register(lua_State *L) {
    lua_register(L, "edit", lua_edit2);
    lua_register(L, "sprites", lua_sprites);
}
