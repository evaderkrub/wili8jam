// src/fw2/display_fw2.h — FreeWili 2 display present layer.
// Bridges the engine's 128x128 RGB565 framebuffer to the ST7796 480x320 panel:
// 2x integer scale -> 256x256, centered, byte-swapped to big-endian, DMA-streamed.
#ifndef FW2_DISPLAY_H
#define FW2_DISPLAY_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// PICO-8 source dimensions and the on-panel placement of the 2x image.
#define FW2_SRC_W   128
#define FW2_SRC_H   128
#define FW2_SCALE   2
#define FW2_DST_W   (FW2_SRC_W * FW2_SCALE)   // 256
#define FW2_DST_H   (FW2_SRC_H * FW2_SCALE)   // 256
#define FW2_DST_X   ((480 - FW2_DST_W) / 2)   // 112
#define FW2_DST_Y   ((320 - FW2_DST_H) / 2)   // 32

// Initialize the panel and paint the background (black bars around the image area).
void fw2_display_init(void);

// Present a 128x128 native-endian RGB565 framebuffer: scale 2x, swap to
// big-endian, DMA-stream into the centered 256x256 window. Blocks until the
// frame is on the wire.
void fw2_display_present(const uint16_t *fb128);

#ifdef __cplusplus
}
#endif

#endif // FW2_DISPLAY_H
