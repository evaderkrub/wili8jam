pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- dodge - freewili2
-- hold left/right

function _init() reset() end

function reset()
 px=64
 blocks={}
 t=0
 score=0
 dead=false
end

function _update()
 if dead then
  if btnp(4) then reset() end
  return
 end
 t+=1
 score=flr(t/30)
 local spd=2+t/600
 if btn(0) then px-=3 end
 if btn(1) then px+=3 end
 px=mid(4,px,123)
 if t%18==0 then add(blocks,{x=rnd(120),y=-8}) end
 for b in all(blocks) do
  b.y+=spd
  if b.y>136 then del(blocks,b) end
  if abs(b.x+4-px)<8 and b.y>112 and b.y<124 then dead=true end
 end
end

function _draw()
 cls(0)
 rectfill(px-4,116,px+4,124,12)
 for b in all(blocks) do
  rectfill(b.x,b.y,b.x+8,b.y+8,8)
 end
 print("score "..score,2,2,7)
 if dead then
  print("game over",46,58,8)
  print("tap o to retry",30,68,7)
 end
end
