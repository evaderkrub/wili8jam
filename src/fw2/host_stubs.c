// src/fw2/host_stubs.c — small host-seam stubs for the FreeWili 2 target.
// tuh_task() is the engine's per-frame USB-host yield point. FreeWili 2 uses a
// native (non-TinyUSB) host stack wired up in Phase 4; until then this is a no-op
// so input.c / p8_editor.c link without TinyUSB.
void tuh_task(void) {}
