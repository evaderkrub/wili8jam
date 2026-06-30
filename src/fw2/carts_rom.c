// src/fw2/carts_rom.c — baked-in ROM carts (always present, offline fallback).
// One project-original real cart (wiliwaves) plus a tiny showcase demo and the
// input/audio diagnostics. Real third-party carts live on the USB drive: most
// .p8.png carts are 10-40 KB and the firmware image is already near the 520 KB
// copy_to_ram SRAM cap, and the carts/ example set is mostly zep's PICO-8 demos
// (no explicit redistribution license), so only license-clean content is baked.
#include "carts_rom.h"
#include "carts_rom_wiliwaves.h"   // project-original cart, embedded via xxd -i
#include "carts_rom_custom.h"      // 8 original FreeWili2 carts (games + demos)

static const char cart_demo[] =
    "pico-8 cartridge // http://www.pico-8.com\n"
    "version 42\n"
    "__lua__\n"
    "t=0\n"
    "function _update()\n"
    " t+=1\n"
    "end\n"
    "function _draw()\n"
    " cls(1)\n"
    " for i=0,31 do\n"
    "  local a=t/120+i/32\n"
    "  local r=30+16*sin(t/90)\n"
    "  local x=64+r*cos(a)\n"
    "  local y=64+r*sin(a)\n"
    "  circfill(x,y,3,8+(i+flr(t/8))%8)\n"
    " end\n"
    " rectfill(0,0,127,8,0)\n"
    " print(\"freewili2 wili8\",24,2,7)\n"
    " print(\"frame \"..t,2,120,6)\n"
    "end\n";

// Audio self-test: loops one square-wave sfx forever (header loopend=0x20).
static const char cart_audiotest[] =
    "pico-8 cartridge // http://www.pico-8.com\n"
    "version 42\n"
    "__lua__\n"
    "function _init() sfx(0) end\n"
    "function _update() if stat(20)<0 then sfx(0) end end\n"
    "function _draw() cls(3) print(\"audio test\",34,58,7) print(\"sfx0 square tone\",26,68,6) end\n"
    "__sfx__\n"
    "000800201815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150\n";

// Input/touch test: a d-pad-moved cursor + pressed-button labels.
static const char cart_inputtest[] =
    "pico-8 cartridge // http://www.pico-8.com\n"
    "version 42\n"
    "__lua__\n"
    "cx=64 cy=64\n"
    "function _update()\n"
    " if btn(0) then cx-=2 end\n"
    " if btn(1) then cx+=2 end\n"
    " if btn(2) then cy-=2 end\n"
    " if btn(3) then cy+=2 end\n"
    " cx=mid(2,cx,125) cy=mid(2,cy,125)\n"
    "end\n"
    "function _draw()\n"
    " cls(1)\n"
    " print(\"touch test\",38,3,7)\n"
    " if btn(0) then print(\"left\",4,20,8) end\n"
    " if btn(1) then print(\"right\",4,28,8) end\n"
    " if btn(2) then print(\"up\",4,36,8) end\n"
    " if btn(3) then print(\"down\",4,44,8) end\n"
    " if btn(4) then print(\"o\",4,52,11) end\n"
    " if btn(5) then print(\"x\",4,60,12) end\n"
    " local c=7 if btn(4) then c=11 elseif btn(5) then c=12 end\n"
    " circfill(cx,cy,4,c)\n"
    "end\n";

#define CC(n) (const char *)cart_##n, cart_##n##_len   // custom-cart data+len pair

const fw2_cart_t fw2_carts[] = {
    // Original FreeWili2 carts (games + demos) — license-clean, baked.
    { "fw2splash.p8",  CC(fw2splash)  },   // animated logo
    { "flap.p8",       CC(flap)       },   // tap O to flap
    { "snake.p8",      CC(snake)      },   // d-pad to turn
    { "dodge.p8",      CC(dodge)      },   // hold left/right
    { "whack.p8",      CC(whack)      },   // tap moles (game-area touch)
    { "starfield.p8",  CC(starfield)  },   // warp, tap O
    { "metaballs.p8",  CC(metaballs)  },   // smooth blobs
    { "visualizer.p8", CC(visualizer) },   // audio bars
    { "wiliwaves.p8", (const char *)cart_wiliwaves, cart_wiliwaves_len }, // project-original cart
    { "demo.p8",   cart_demo,   sizeof(cart_demo)   - 1 },               // tiny showcase
    { "inputtest.p8", cart_inputtest, sizeof(cart_inputtest) - 1 },      // touch -> btn check
    { "audiotest.p8", cart_audiotest, sizeof(cart_audiotest) - 1 },      // square-tone audio check
};
const int fw2_cart_count = (int)(sizeof(fw2_carts) / sizeof(fw2_carts[0]));
