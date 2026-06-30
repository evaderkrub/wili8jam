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

static const char cart_bounce[] =
    "pico-8 cartridge // http://www.pico-8.com\n"
    "version 42\n"
    "__lua__\n"
    "x=64 y=64 dx=2.3 dy=1.7 c=8\n"
    "function _update()\n"
    " x+=dx y+=dy\n"
    " if x<4 or x>123 then dx=-dx c=1+(c)%15 end\n"
    " if y<4 or y>123 then dy=-dy c=1+(c)%15 end\n"
    "end\n"
    "function _draw()\n"
    " cls(0)\n"
    " circfill(x,y,4,c)\n"
    " rect(0,0,127,127,5)\n"
    " print(\"bounce\",2,2,7)\n"
    "end\n";

static const char cart_plasma[] =
    "pico-8 cartridge // http://www.pico-8.com\n"
    "version 42\n"
    "__lua__\n"
    "t=0\n"
    "function _update() t+=0.02 end\n"
    "function _draw()\n"
    " for y=0,127,3 do\n"
    "  for x=0,127,3 do\n"
    "   local v=sin(x/64+t)+sin(y/48-t)+sin((x+y)/64+t)\n"
    "   rectfill(x,y,x+2,y+2,1+flr((v+3)/6*15))\n"
    "  end\n"
    " end\n"
    " print(\"plasma\",2,2,7)\n"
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

const fw2_cart_t fw2_carts[] = {
    { "demo.p8",   cart_demo,   sizeof(cart_demo)   - 1 },
    { "bounce.p8", cart_bounce, sizeof(cart_bounce) - 1 },
    { "plasma.p8", cart_plasma, sizeof(cart_plasma) - 1 },
    { "inputtest.p8", cart_inputtest, sizeof(cart_inputtest) - 1 },  // touch -> btn check
    { "audiotest.p8", cart_audiotest, sizeof(cart_audiotest) - 1 },  // square-tone audio check
};
const int fw2_cart_count = (int)(sizeof(fw2_carts) / sizeof(fw2_carts[0]));
