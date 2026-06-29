// src/fw2/carts_rom.c — baked-in ROM carts. Phase 3 ships one animated demo to
// prove the engine + game loop + display path; Phase 3d expands to 10 real carts.
#include "carts_rom.h"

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

const fw2_cart_t fw2_carts[] = {
    { "demo.p8", cart_demo, sizeof(cart_demo) - 1 },
};
const int fw2_cart_count = (int)(sizeof(fw2_carts) / sizeof(fw2_carts[0]));
