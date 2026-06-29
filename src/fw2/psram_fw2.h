// src/platform/psram.h — APS6404L 8MB QSPI PSRAM on the RP2350 QMI second chip
// select (CS1 = GPIO47). Brought up in QPI mode and memory-mapped at PSRAM_BASE so
// it can be used like ordinary RAM (read AND write — the M1 window is made writable).
//
// Adapted from SparkFun's sfe_psram.c (therealdreg/rp2350-simple-psram-project),
// the community-canonical RP2350 APS6404 init. Our copy_to_ram binary runs entirely
// from SRAM, so putting the QMI into direct mode (which suspends flash XIP) during
// init is harmless — we never fetch code from flash at runtime.
#ifndef FW2_PSRAM_H
#define FW2_PSRAM_H
#include <stddef.h>
#include <stdint.h>

#define PSRAM_BASE   0x11000000u   // RP2350 QMI CS1 cached/translated window
#define PIN_PSRAM_CS 47            // GPIO47 = XIP_CS1n (function 9)

// Bring up the PSRAM and map it. Returns the detected size in bytes (8 MiB for the
// FreeWili2 part), or 0 if no PSRAM responds (KGD != 0x5D). Call AFTER the system
// clock is at its final frequency — the QMI timing is derived from clk_sys.
size_t psram_init(void);

// Write a walking pattern across [0, test_bytes) of PSRAM and read it back. Returns
// true if every word matched. Cheap presence/integrity check for boot diagnostics.
int psram_selftest(size_t test_bytes);

#endif
