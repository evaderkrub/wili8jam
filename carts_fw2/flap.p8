pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- flap - freewili2
-- tap O to flap

function _init() reset() end

function reset()
 by=64 bv=0
 pipes={}
 score=0
 dead=false
 t=0
end

function addpipe(x)
 local g=34+rnd(16)
 local h=16+rnd(56)
 add(pipes,{x=x,h=h,g=g,sc=false})
end

function _update()
 t+=1
 if dead then
  if btnp(4) then reset() end
  return
 end
 bv+=0.4
 if btnp(4) then bv=-3 end
 by+=bv
 if #pipes==0 or pipes[#pipes].x<70 then addpipe(128) end
 for p in all(pipes) do
  p.x-=2
  if not p.sc and p.x+12<32 then p.sc=true score+=1 end
  if p.x<-14 then del(pipes,p) end
  if 38>p.x and 32<p.x+12 then
   if by-4<p.h or by+4>p.h+p.g then dead=true end
  end
 end
 if by>122 or by<2 then dead=true end
end

function _draw()
 cls(12)
 rectfill(0,124,127,127,3)
 for p in all(pipes) do
  rectfill(p.x,0,p.x+12,p.h,11)
  rectfill(p.x,p.h+p.g,p.x+12,123,11)
 end
 circfill(32,by,4,10)
 circfill(33,by-1,1,0)
 print("score "..score,2,2,7)
 if dead then
  print("game over",46,58,8)
  print("tap o to retry",30,68,7)
 end
end
