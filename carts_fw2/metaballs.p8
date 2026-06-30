pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- metaballs - freewili2

function _init()
 balls={}
 for i=1,4 do
  add(balls,{px=rnd(128),py=rnd(128),vx=rnd(2)-1,vy=rnd(2)-1,r=12+rnd(8)})
 end
 t=0
end

function _update()
 t+=1
 for b in all(balls) do
  b.px+=b.vx b.py+=b.vy
  if b.px<0 or b.px>127 then b.vx=-b.vx end
  if b.py<0 or b.py>127 then b.vy=-b.vy end
 end
end

function _draw()
 cls(0)
 for y=0,127,3 do
  for x=0,127,3 do
   local v=0
   for b in all(balls) do
    local dx=x-b.px
    local dy=y-b.py
    v+=b.r*b.r/(dx*dx+dy*dy+1)
   end
   if v>0.8 then
    local c=1
    if v>2.6 then c=7
    elseif v>1.9 then c=6
    elseif v>1.4 then c=12
    elseif v>1.05 then c=13
    end
    rectfill(x,y,x+2,y+2,c)
   end
  end
 end
 print("metaballs",2,2,7)
end
