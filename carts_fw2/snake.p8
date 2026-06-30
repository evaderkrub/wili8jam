pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- snake - freewili2
-- tap d-pad to turn

function _init() reset() end

function reset()
 sx=8 sy=8
 dx=1 dy=0
 body={{x=8,y=8}}
 len=4
 spawnfood()
 dead=false
 t=0
 score=0
end

function spawnfood()
 fx=flr(rnd(16))
 fy=flr(rnd(16))
end

function _update()
 t+=1
 if dead then
  if btnp(4) then reset() end
  return
 end
 if btn(0) and dx==0 then dx=-1 dy=0 end
 if btn(1) and dx==0 then dx=1 dy=0 end
 if btn(2) and dy==0 then dx=0 dy=-1 end
 if btn(3) and dy==0 then dx=0 dy=1 end
 if t%6==0 then
  sx+=dx sy+=dy
  if sx<0 or sx>15 or sy<0 or sy>15 then dead=true return end
  for s in all(body) do
   if s.x==sx and s.y==sy then dead=true end
  end
  add(body,{x=sx,y=sy})
  if sx==fx and sy==fy then len+=2 score+=1 spawnfood() end
  while #body>len do del(body,body[1]) end
 end
end

function _draw()
 cls(1)
 rectfill(fx*8,fy*8,fx*8+6,fy*8+6,8)
 for s in all(body) do
  rectfill(s.x*8,s.y*8,s.x*8+6,s.y*8+6,11)
 end
 print("score "..score,2,2,7)
 if dead then
  print("game over",46,58,8)
  print("tap o to retry",30,68,7)
 end
end
