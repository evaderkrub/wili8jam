pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- starfield - freewili2
-- tap O to warp

function _init()
 stars={}
 for i=1,140 do add(stars,newstar()) end
end

function newstar()
 return {x=rnd(2)-1,y=rnd(2)-1,z=rnd(1)+0.1}
end

function _update()
 local spd=1
 if btn(4) then spd=4 end
 for s in all(stars) do
  s.z-=0.02*spd
  if s.z<=0.05 then
   s.x=rnd(2)-1 s.y=rnd(2)-1 s.z=1
  end
 end
end

function _draw()
 cls(0)
 for s in all(stars) do
  local sx=64+s.x/s.z*64
  local sy=64+s.y/s.z*64
  if sx>=0 and sx<128 and sy>=0 and sy<128 then
   local b=flr((1-s.z)*3)
   local c=({1,13,6,7})[b+1] or 7
   circfill(sx,sy,(1-s.z)*2,c)
  end
 end
 print("warp - tap o",2,2,7)
end
