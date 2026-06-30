pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- freewili2 splash

t=0
function _update() t+=1 end

function _draw()
 cls(0)
 for i=0,48 do
  pset((i*37+t)%128,(i*53+flr(t/3))%128, i%3==0 and 1 or 5)
 end
 local yo=sin(t/60)*4
 print("freewili 2",64-10*2,38+yo,7)
 print("wili8 engine",64-12*2,48+yo,12)
 for x=0,127 do
  local c=1+flr((x/8+t/4)%15)
  line(x,72,x,80+sin(x/16+t/30)*6,c)
 end
 print("tap any control",30,100,6)
end
