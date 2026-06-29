// src/fw2/host_stubs.c — host-seam stubs + diagnostics plumbing for FreeWili 2.
#include "SEGGER_RTT.h"

// tuh_task() is the engine's per-frame USB-host yield point. FreeWili 2 uses a
// native (non-TinyUSB) host stack wired up in Phase 4; until then this is a no-op
// so input.c / p8_editor.c link without TinyUSB.
void tuh_task(void) {}

// Route newlib stdout/stderr (the engine's printf) to SEGGER RTT channel 0, so the
// engine's own diagnostics show up alongside DIAG() in tools/fw2/rtt.ps1. With
// stdio-usb/uart disabled (USB is host-mode), this is the only text path.
int _write(int file, char *ptr, int len) {
    (void)file;
    if (len > 0) SEGGER_RTT_Write(0, ptr, (unsigned)len);
    return len;
}
