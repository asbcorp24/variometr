#include "flight_autostart.h"
#include "vario.h"
#include <cassert>
#include <cstdio>
using flightlog::AutoStart;
int main(){
  AutoStart a;
  assert(!a.update(false,100,3,false,0));
  assert(!a.update(true,100,0,false,100));
  assert(!a.update(true,104.99,2,false,200));
  assert(!a.update(true,105,1.99,false,300));
  assert(a.update(true,105,2,false,400)); // Both inclusive boundaries.
  a.attempted(400);assert(!a.update(true,106,3,false,500));
  assert(a.update(true,106,3,false,5400)); // Retry, not 10 attempts per second.
  assert(!a.update(true,108,3,true,5500));
  assert(!a.update(true,115,3,false,5600)); // Automatic I/O/storage end also inhibits restart.
  assert(!a.update(true,115,0,false,5700));
  assert(!a.update(true,115,0,false,7600));
  assert(!a.update(true,115,0,false,7700)); // New baseline after 2 s at rest.
  assert(!a.update(true,110.01,-2,false,7800));
  assert(a.update(true,110,-2,false,7900));
  a.stopped();assert(!a.update(true,100,-4,false,8000));
  assert(!a.update(true,100,0,false,8100));
  assert(!a.update(true,100,0.6,false,9000)); // Interrupted rest must restart the timer.
  assert(!a.update(true,100,0,false,10000));
  assert(!a.update(true,100,0,false,12000));
  assert(a.update(true,105,2,false,12100));
  AutoStart down;assert(!down.update(true,500,0,false,0));
  assert(down.update(true,495,-2,false,100));
  AutoStart gap;gap.update(true,100,0,false,0);
  assert(!gap.update(false,110,4,false,100));
  assert(!gap.update(true,110,4,false,200)); // Rewarm baseline; no fake 10 m jump.
  assert(gap.update(true,115,2,false,300));
  assert(!gap.update(true,NAN,2,false,400));
  assert(!gap.update(true,100,INFINITY,false,500));
  AutoStart wrap;wrap.stopped();uint32_t t=UINT32_MAX-500;
  assert(!wrap.update(true,100,0,false,t));
  assert(!wrap.update(true,100,0,false,t+2000));
  assert(wrap.update(true,105,2,false,t+2100));
  // Exercise actual pressure filter + trigger; slow drift cannot start a log.
  vario::Filter f;AutoStart slow;
  for(uint32_t ms=0;ms<15000;ms+=100){
    double height=100+ms*0.0005;
    double p=101325*std::pow(1-height/44330.0,1/0.1903);
    f.update(p,ms);assert(!slow.update(f.ready(ms),f.height,f.velocity,false,ms));
  }
  vario::Filter climb;AutoStart real;bool triggered=false;
  for(uint32_t ms=0;ms<15000;ms+=100){
    double height=100+(ms>3000?(ms-3000)*0.003:0);
    climb.update(101325*std::pow(1-height/44330.0,1/0.1903),ms);
    if(real.update(climb.ready(ms),climb.height,climb.velocity,false,ms)){triggered=true;break;}
  }
  assert(triggered);
  puts("PASS: automatic flight start requires simultaneous 2 m/s + 5 m, up/down, warmup/gaps, retry, stop/rearm, timer wrap and real filter");
}
