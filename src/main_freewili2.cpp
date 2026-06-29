// src/main_freewili2.cpp — FreeWili 2 wili8 firmware entry point.
//
// Phase 3: bring up board + display + PSRAM, init the full PICO-8 engine with a
// PSRAM Lua heap, mount a FatFS ramdisk (volume 0:) populated from the baked-in
// ROM carts, then run a cart's _update/_draw game loop, presenting each frame to
// the ST7796 via the engine's per-frame present hook.
#include "pico/stdlib.h"
#include "hardware/clocks.h"

extern "C" {
#include "board.h"
#include "ioexp_pcal6524.h"
#include "display_fw2.h"
#include "diag.h"
#include "psram_fw2.h"
#include "ramdisk.h"
#include "carts_rom.h"

#include "ff.h"
#include "tlsf/tlsf.h"
#include "lua.h"
#include "lualib.h"
#include "lauxlib.h"

#include "gfx.h"
#include "input.h"
#include "audio.h"
#include "p8_api.h"
#include "p8_cart.h"
#include "p8_editor.h"
#include "p8_console.h"
#include "p8_sfx.h"
#include "p8_preprocess.h"
}

// ---- PSRAM Lua heap (TLSF) ----------------------------------------------------
#define RAMDISK_BYTES (4u * 1024 * 1024)   // first 4 MB of PSRAM = FatFS ramdisk

static tlsf_t  psram_tlsf;

static void *lua_psram_alloc(void *ud, void *ptr, size_t osize, size_t nsize) {
    (void)ud; (void)osize;
    if (nsize == 0) { if (ptr) tlsf_free(psram_tlsf, ptr); return NULL; }
    if (ptr == NULL) return tlsf_malloc(psram_tlsf, nsize);
    return tlsf_realloc(psram_tlsf, ptr, nsize);
}

// ---- Per-frame display present hook -------------------------------------------
static void present_frame(void) {
    fw2_display_present(gfx_get_dvi_buffer());
}

// ---- Auto-cycle: time-box each cart (until touch-driven picker in Phase 5) -----
static absolute_time_t s_cart_deadline;
static int cart_timebox_break(void) {
    return absolute_time_diff_us(get_absolute_time(), s_cart_deadline) <= 0;
}

// ---- FatFS ramdisk: format + populate with the baked-in ROM carts ------------
static FATFS s_fatfs;
static bool mount_rom_volume(void) {
    static BYTE work[FF_MAX_SS];
    FRESULT fr = f_mkfs("0:", NULL, work, sizeof work);
    if (fr != FR_OK) { DIAG("f_mkfs: %d\n", fr); return false; }
    fr = f_mount(&s_fatfs, "0:", 1);
    if (fr != FR_OK) { DIAG("f_mount: %d\n", fr); return false; }

    for (int i = 0; i < fw2_cart_count; i++) {
        char path[64];
        snprintf(path, sizeof path, "0:/%s", fw2_carts[i].name);
        FIL f;
        if (f_open(&f, path, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) {
            DIAG("write %s: open failed\n", path); continue;
        }
        UINT bw = 0;
        f_write(&f, fw2_carts[i].data, (UINT)fw2_carts[i].len, &bw);
        f_close(&f);
        DIAG("rom cart -> %s (%u bytes)\n", path, (unsigned)bw);
    }
    return true;
}

int main(void) {
    SEGGER_RTT_Init();
    DIAG("\n=== wili8 / freewili2 (phase3 engine + ROM carts) ===\n");

    board_init();
    ioexp_init();
    DIAG("clk_sys=%u Hz\n", (unsigned)clock_get_hz(clk_sys));

    fw2_display_init();
    board_backlight_set(40);   // dim so the verification camera doesn't clip

    // PSRAM: first RAMDISK_BYTES = FatFS ramdisk, remainder = Lua TLSF heap.
    size_t psz = psram_init();
    DIAG("psram: %u KB\n", (unsigned)(psz / 1024));
    if (psz <= RAMDISK_BYTES) { DIAG("PSRAM too small / absent\n"); while (1) tight_loop_contents(); }
    fw2_ramdisk_init((void *)(uintptr_t)PSRAM_BASE, RAMDISK_BYTES / 512);
    psram_tlsf = tlsf_create_with_pool((void *)(uintptr_t)(PSRAM_BASE + RAMDISK_BYTES),
                                       psz - RAMDISK_BYTES);
    if (!psram_tlsf) { DIAG("tlsf_create failed\n"); while (1) tight_loop_contents(); }

    // Engine init (all allocate from the PSRAM TLSF pool).
    p8_preprocess_init(psram_tlsf);
    p8_init(psram_tlsf);
    p8_cart_init(psram_tlsf);
    p8_editor_init(psram_tlsf);
    p8_sfx_init();
    gfx_init();
    gfx_set_p8_mem(p8_get_memory());
    audio_init();

    if (!mount_rom_volume()) { DIAG("ROM volume mount failed\n"); }

    // Lua state on the PSRAM heap + PICO-8 API.
    lua_State *L = lua_newstate(lua_psram_alloc, NULL);
    if (!L) { DIAG("lua_newstate failed\n"); while (1) tight_loop_contents(); }
    luaL_openlibs(L);
    p8_register_api(L);
    p8_cart_register(L);
    p8_editor_register(L);
    p8_console_register(L);
    luaL_requiref(L, "gfx",   luaopen_gfx,   1); lua_pop(L, 1);
    luaL_requiref(L, "input", luaopen_input, 1); lua_pop(L, 1);
    luaL_requiref(L, "audio", luaopen_audio, 1); lua_pop(L, 1);

    p8_set_present_cb(present_frame);
    p8_set_loop_break_cb(cart_timebox_break);   // time-box each cart (no input yet)

    // Auto-cycle the baked-in ROM carts, ~10 s each, until the touch-driven
    // picker arrives in Phase 5.
    int idx = 0;
    while (true) {
        char path[64];
        snprintf(path, sizeof path, "0:/%s", fw2_carts[idx].name);
        DIAG("running cart %s\n", path);
        s_cart_deadline = make_timeout_time_ms(10000);
        int rc = p8_cart_run(L, path);
        DIAG("cart %s exited (%d)\n", path, rc);
        idx = (idx + 1) % fw2_cart_count;
    }
}
