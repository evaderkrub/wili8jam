// src/fw2/display_fw2.c — present a 128x128 RGB565 framebuffer onto the ST7796.
#include "display_fw2.h"
#include "st7796.h"

// Two ping-pong strip buffers, one output row (256 px) each. While the DMA for
// one strip drains, the next row is built in the other — st7796_stream_strip
// requires the just-submitted buffer to stay valid until the following call.
static uint16_t s_strip[2][FW2_DST_W];

static inline uint16_t swap16(uint16_t v) { return (uint16_t)((v >> 8) | (v << 8)); }

void fw2_display_init(void) {
    st7796_init();
    st7796_fill_screen(0x0000);   // black; also invalidates the bars cache
}

void fw2_display_present(const uint16_t *fb128) {
    st7796_stream_begin(FW2_DST_X, FW2_DST_Y, FW2_DST_W, FW2_DST_H);
    int sel = 0;
    for (int sy = 0; sy < FW2_SRC_H; sy++) {
        uint16_t *line = s_strip[sel];
        const uint16_t *src = fb128 + (size_t)sy * FW2_SRC_W;
        // Horizontal 2x + byte swap into the strip.
        for (int sx = 0; sx < FW2_SRC_W; sx++) {
            uint16_t be = swap16(src[sx]);
            line[2 * sx]     = be;
            line[2 * sx + 1] = be;
        }
        // Vertical 2x: send the same strip twice. The driver waits for the prior
        // strip's DMA before each send, so resending the same buffer is safe.
        st7796_stream_strip((const uint8_t *)line, FW2_DST_W * 2);
        st7796_stream_strip((const uint8_t *)line, FW2_DST_W * 2);
        sel ^= 1;
    }
    st7796_stream_end();
}
