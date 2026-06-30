pico-8 cartridge // http://www.pico-8.com
version 42
__lua__
-- whack - freewili2
-- tap the moles!

function _init() reset() end

function reset()
 holes={}
 for i=0,2 do
  for j=0,2 do
   add(holes,{x=24+i*40,y=30+j*34,up=false,tmr=0})
  end
 end
 score=0
 t=0
 timeleft=30*30
 dead=false
 plast=false
end

function _update()
 if dead then
  if btnp(4) then reset() end
  return
 end
 t+=1
 timeleft-=1
 if timeleft<=0 then dead=true return end
 if t%18==0 then
  local h=holes[flr(rnd(9))+1]
  if not h.up then h.up=true h.tmr=28+rnd(28) end
 end
 for h in all(holes) do
  if h.up then
   h.tmr-=1
   if h.tmr<=0 then h.up=false end
  end
 end
 local b=stat(34)&1
 if b==1 and not plast then
  local mx=stat(32)
  local my=stat(33)
  for h in all(holes) do
   if h.up and abs(mx-h.x)<13 and abs(my-h.y)<13 then
    h.up=false score+=1
   end
  end
 end
 plast=(b==1)
end

function _draw()
 cls(3)
 for h in all(holes) do
  circfill(h.x,h.y+9,12,4)
  if h.up then
   circfill(h.x,h.y,9,9)
   circfill(h.x-3,h.y-2,1,0)
   circfill(h.x+3,h.y-2,1,0)
   circfill(h.x,h.y+3,1,2)
  end
 end
 print("score "..score,2,2,7)
 print("time "..flr(timeleft/30),86,2,7)
 if dead then
  rectfill(24,54,104,76,0)
  print("time up!",46,58,8)
  print("tap o to retry",30,68,7)
 end
end
