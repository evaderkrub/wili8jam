// src/fw2/host_stubs.c — host-seam stubs + diagnostics plumbing for FreeWili 2.
#include "SEGGER_RTT.h"
#include "pico/stdio/driver.h"

// tuh_task() is the engine's per-frame USB-host yield point. FreeWili 2 uses a
// native (non-TinyUSB) host stack wired up in Phase 4; until then this is a no-op
// so input.c / p8_editor.c link without TinyUSB.
void tuh_task(void) {}

// Route newlib stdout/stderr to SEGGER RTT channel 0. This catches anything that
// reaches newlib's _write (e.g. fwrite to stdout), but NOT the engine's printf:
// pico_stdlib --wraps printf/puts/putchar into the SDK's stdio layer, bypassing
// _write entirely. The stdio driver below handles those.
int _write(int file, char *ptr, int len) {
    (void)file;
    if (len > 0) SEGGER_RTT_Write(0, ptr, (unsigned)len);
    return len;
}

// Pico SDK stdio driver -> SEGGER RTT. With stdio-usb/uart disabled (USB is
// host-mode), no SDK stdio driver is registered, so the engine's --wrapped
// printf output would be dropped. Registering this driver routes printf/puts/
// putchar to RTT channel 0, alongside DIAG(), visible in tools/fw2/rtt.ps1.
static void rtt_out_chars(const char *buf, int len) {
    if (len > 0) SEGGER_RTT_Write(0, buf, (unsigned)len);
}
static void rtt_out_flush(void) {}
static int rtt_in_chars(char *buf, int len) {
    (void)buf; (void)len;
    return PICO_ERROR_NO_DATA;   // no stdin over RTT
}
static stdio_driver_t s_stdio_rtt = {
    .out_chars = rtt_out_chars,
    .out_flush = rtt_out_flush,
    .in_chars  = rtt_in_chars,
#if PICO_STDIO_ENABLE_CRLF_SUPPORT
    .crlf_enabled = false,   // RTT viewer handles bare \n
#endif
};

// Call once at boot (after SEGGER_RTT_Init) to capture the engine's printf.
void fw2_stdio_rtt_init(void) {
    stdio_set_driver_enabled(&s_stdio_rtt, true);
}
