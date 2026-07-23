// src/main_freewili2.cpp — FreeWili 2 wili8 firmware entry point.
//
// Phase 3: bring up board + display + PSRAM, init the full PICO-8 engine with a
// PSRAM Lua heap, mount a FatFS ramdisk (volume 0:) populated from the baked-in
// ROM carts, then run a cart's _update/_draw game loop, presenting each frame to
// the ST7796 via the engine's per-frame present hook.
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include <string.h>
#include <strings.h>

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
#include "usb/usb_msc.h"
#include "touch_input.h"
#include "hw_buttons.h"
#include "panel_status.h"
#include "picker.h"
#include "codeview.h"
#include "st7796.h"

// Register the pico_stdio -> RTT driver (host_stubs.c) so the engine's --wrapped
// printf surfaces over RTT; SDK printf bypasses the newlib _write shim.
void fw2_stdio_rtt_init(void);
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
// Frame profiler (FW2_PERF_LOG): every PROF_N frames, log the average present (blit)
// time and the average wall-clock frame period over RTT, so the 30 fps budget
// (33.3 ms) and the ST7796 blit cost stay visible. Measured: blit ~20 ms (128 KB at
// 62.5 MHz SPI, DMA-bound), steady frame 33.3 ms = 30.0 fps; dips are cart-side
// per-frame CPU on input events, not the blit. Cheap; set to 0 to silence.
#define FW2_PERF_LOG 1
#define PROF_N 60
static void present_frame(void) {
#if FW2_PERF_LOG
    static absolute_time_t s_last_present;
    static bool   s_have_last = false;
    static uint32_t s_n = 0;
    static uint64_t s_blit_us = 0, s_period_us = 0;

    absolute_time_t t0 = get_absolute_time();
    fw2_display_present(gfx_get_dvi_buffer());
    absolute_time_t t1 = get_absolute_time();

    s_blit_us += (uint64_t)absolute_time_diff_us(t0, t1);
    if (s_have_last) s_period_us += (uint64_t)absolute_time_diff_us(s_last_present, t1);
    s_last_present = t1;
    s_have_last = true;

    if (++s_n >= PROF_N) {
        uint32_t blit = (uint32_t)(s_blit_us / s_n);
        uint32_t period = (uint32_t)(s_period_us / (s_n - 1));
        uint32_t fps_x10 = period ? (uint32_t)(10000000ull / period) : 0;
        DIAG("perf: blit=%u us  frame=%u us  (~%u.%u fps)\n",
             blit, period, fps_x10 / 10, fps_x10 % 10);
        s_n = 0; s_blit_us = 0; s_period_us = 0; s_have_last = false;
    }
#else
    fw2_display_present(gfx_get_dvi_buffer());
#endif
}

// ---- Per-frame game-loop break: physical buttons; CANCEL exits, PAGE views code ---
static const char *s_running_path = NULL;   // cart being run (for panel repaints)

static int cart_loop_break(void) {
    usb_msc_task();          // keep the USB host alive across frames (hotplug-safe)
    touch_input_update();    // game-area touch -> PICO-8 mouse
    hw_buttons_update();     // physical buttons -> btn() + menu/code latches
    panel_status_battery_tick();
    if (hw_buttons_code_requested()) {   // PAGE pressed -> pause, show source, resume
        int len = 0;
        const char *src = p8_editor_text(&len);
        codeview_show(src, len, usb_msc_task);
        // Repaint the in-game frame: black bars + status panels; the next present
        // (after _draw) repaints the 256x256 game window, so the cart resumes in place.
        st7796_fill_screen(0x0000);
        panel_status_draw(s_running_path);
        hw_buttons_menu_requested();   // discard stray latches from the viewer session
        hw_buttons_code_requested();
    }
    return hw_buttons_menu_requested() ? 1 : 0;   // CANCEL pressed -> back to picker
}

// ---- Cart list (ROM volume 0: + USB volume 1:) --------------------------------
#define MAX_CARTS 64
static char s_cart_paths[MAX_CARTS][80];
static int  s_ncarts = 0;

static bool has_cart_ext(const char *n) {
    size_t l = strlen(n);
    return (l >= 3 && strcasecmp(n + l - 3, ".p8") == 0) ||
           (l >= 7 && strcasecmp(n + l - 7, ".p8.png") == 0);
}

static void scan_dir(const char *dir) {
    DIR d;
    if (f_opendir(&d, dir) != FR_OK) return;
    FILINFO fno;
    while (s_ncarts < MAX_CARTS && f_readdir(&d, &fno) == FR_OK && fno.fname[0]) {
        if (fno.fattrib & AM_DIR) continue;
        if (!has_cart_ext(fno.fname)) continue;
        const char *sep = (dir[strlen(dir) - 1] == '/') ? "" : "/";
        snprintf(s_cart_paths[s_ncarts], sizeof s_cart_paths[0], "%s%s%s", dir, sep, fno.fname);
        s_ncarts++;
    }
    f_closedir(&d);
}

static FATFS s_usbfs;
static bool  s_usb_mounted = false;   // is volume 1: currently mounted?

// Rebuild s_cart_paths from scratch: baked-in ROM carts (0:) first — always present
// so the picker is never empty — then any carts on the USB drive (1:) if mounted.
static void rebuild_cart_list(void) {
    s_ncarts = 0;
    for (int i = 0; i < fw2_cart_count && s_ncarts < MAX_CARTS; i++) {
        snprintf(s_cart_paths[s_ncarts], sizeof s_cart_paths[0], "0:/%s", fw2_carts[i].name);
        s_ncarts++;
    }
    int rom = s_ncarts;
    if (s_usb_mounted) { scan_dir("1:/carts"); scan_dir("1:/"); }
    DIAG("carts: %d (%d rom + %d usb)\n", s_ncarts, rom, s_ncarts - rom);
}

// Service the USB host and react to hotplug: on insert, mount volume 1: and rebuild
// the cart list; on removal, unmount and rebuild (ROM-only). Returns true if the
// cart list changed (so the picker knows to redraw). Call every picker loop.
static bool cart_list_poll(void) {
    usb_msc_task();
    bool ready = usb_msc_ready();
    if (ready && !s_usb_mounted) {                 // drive inserted
        if (f_mount(&s_usbfs, "1:", 1) != FR_OK) {
            DIAG("usb: mount failed, will retry\n");
            return false;                          // retry on a later poll
        }
        s_usb_mounted = true;
        DIAG("usb: drive inserted [%s] %u blocks\n",
             usb_msc_drive_name(), (unsigned)usb_msc_block_count());
        rebuild_cart_list();
        return true;
    }
    if (!ready && s_usb_mounted) {                 // drive removed
        f_unmount("1:");
        s_usb_mounted = false;
        DIAG("usb: drive removed\n");
        rebuild_cart_list();
        return true;
    }
    return false;
}

// Bring up the USB host and give a drive a brief window to enumerate at boot, so the
// first picker already includes USB carts. Hotplug after this is handled by cart_list_poll.
static void usb_host_boot(void) {
    ioexp_hub_power(true);        // power the CH334F hub ports (HP1/HP2)
    usb_msc_init();
    absolute_time_t deadline = make_timeout_time_ms(6000);
    while (!usb_msc_ready() && absolute_time_diff_us(get_absolute_time(), deadline) > 0) {
        usb_msc_task();
        sleep_ms(5);
    }
    if (usb_msc_ready() && f_mount(&s_usbfs, "1:", 1) == FR_OK) {
        s_usb_mounted = true;
        DIAG("usb drive: [%s] %u blocks x %u\n", usb_msc_drive_name(),
             (unsigned)usb_msc_block_count(), (unsigned)usb_msc_block_size());
    } else {
        DIAG("usb: no drive at boot\n");
    }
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
    fw2_stdio_rtt_init();   // route the engine's --wrapped printf to RTT too
    DIAG("\n=== wili8 / freewili2 (phase3 engine + ROM carts) ===\n");

    board_init();
    ioexp_init();
    DIAG("clk_sys=%u Hz\n", (unsigned)clock_get_hz(clk_sys));

    fw2_display_init();
    touch_input_init();        // FT6336U (game-area touch -> PICO-8 mouse)
    hw_buttons_init();         // UART keyboard coprocessor (physical buttons)
    board_backlight_set(255);  // full brightness (drop to ~40 for camera-verification runs)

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

    // Snapshot the builtin globals AFTER all APIs/modules are registered. The picker
    // reuses one lua_State across every cart, so p8_cart_run -> p8_cleanup_globals must
    // strip each cart's user globals and restore overwritten builtins before the next
    // cart loads. Without this the snapshot is absent and cleanup is a no-op, so e.g. a
    // cart that uses `t` as a number clobbers the builtin t() and the NEXT cart crashes.
    p8_snapshot_globals(L);

    p8_set_present_cb(present_frame);
    p8_set_loop_break_cb(cart_loop_break);   // exit a running cart on a MENU tap

    // Build the initial cart list: ROM carts (always) + any USB carts present at boot.
    usb_host_boot();
    rebuild_cart_list();

    // Touch-driven loop: show the picker (re-scanning on USB hotplug); tapping a row
    // launches it, tapping the row's CODE marker views its source; MENU exits a cart.
    // `focus` keeps the last-used cart selected so exiting returns to its page.
    int focus = -1;
    while (true) {
        bool view_code = false;
        int idx = picker_run(s_cart_paths, &s_ncarts, cart_list_poll, &view_code, focus);
        focus = idx;   // remember for the next return to the picker
        const char *path = s_cart_paths[idx];

        if (view_code) {
            // Load the cart's code only (no game loop) and show its source.
            if (p8_cart_load(L, path) == 0) {
                int len = 0;
                const char *src = p8_editor_text(&len);
                codeview_show(src, len, usb_msc_task);
            } else {
                DIAG("code: load failed for %s\n", path);
            }
            continue;   // back to the picker
        }

        // The picker repainted the whole panel; restore the side panels (cart name
        // + battery) and a black background before the cart's first present.
        st7796_fill_screen(0x0000);
        panel_status_draw(path);
        hw_buttons_menu_requested();    // clear stale latches before running
        hw_buttons_code_requested();
        s_running_path = path;
        DIAG("uartkbd: %u frames, %u errors\n",
             (unsigned)uartkbd_frames(), (unsigned)uartkbd_errors());

        DIAG("running cart %s\n", path);
        int rc = p8_cart_run(L, path);
        DIAG("cart %s exited (%d)\n", path, rc);
    }
}
