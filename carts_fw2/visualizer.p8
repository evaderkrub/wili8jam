pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- visualizer - freewili2

function _init()
 bars={}
 for i=1,16 do bars[i]=0 end
 sfx(0)
 t=0
end

function _update()
 t+=1
 if stat(20)<0 then sfx(0) end
 local n=stat(20)
 for i=1,16 do
  local target=18+abs(sin(t/40+i/16))*40
  if i==(n%16)+1 then target=70 end
  bars[i]+=(target-bars[i])*0.3
 end
end

function _draw()
 cls(0)
 for i=1,16 do
  local h=bars[i]
  local x=i*8-8
  rectfill(x,127-h,x+6,127,8+(i+flr(t/8))%8)
 end
 for x=0,126 do
  pset(x,64+sin(x/12+t/20)*sin(t/80)*20,7)
 end
 print("audio viz",2,2,7)
end
__sfx__
000800201815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150181501815018150
