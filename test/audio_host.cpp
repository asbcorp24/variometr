#include "vario.h"
#include <cassert>
#include <cstdio>
#include <initializer_list>
using namespace vario;
int main() {
  Volume volume;assert(volume.level==10&&volume.duty()==511&&!volume.step(1));
  uint16_t last=volume.duty();
  for(int i=9;i>=0;--i){assert(volume.step(-1)&&volume.level==i&&volume.duty()<last);last=volume.duty();}
  assert(volume.duty()==0&&!volume.step(-1));
  for(int i=0;i<10;++i)assert(volume.step(1));
  // Audible mapping: faster climb means higher pitch and shorter cycle.
  uint32_t hz=0,period=10000;
  for(double v:{0.2,0.5,1.0,1.5,2.0,3.0,5.0,6.0}) {
    auto p=soundPattern(v,Sound::Climb);
    assert(p.frequency>hz&&p.periodMs<period&&p.onMs>0&&p.onMs<p.periodMs);
    hz=p.frequency;period=p.periodMs;
  }
  const auto limit=soundPattern(6,Sound::Climb);
  assert(limit.frequency==3200&&limit.periodMs==140);
  assert(soundPattern(5.5,Sound::Climb).frequency<limit.frequency);
  for(double v:{6.1,7.0,10.0,20.0}){
    const auto capped=soundPattern(v,Sound::Climb);
    assert(capped.frequency==limit.frequency&&capped.periodMs==limit.periodMs&&capped.onMs==limit.onMs);
  }
  auto sink=soundPattern(-2,Sound::Sink);
  assert(tone(-2,Sound::Sink,0)==450&&tone(-2,Sound::Sink,sink.onMs)==0);
  assert(soundPattern(-8,Sound::Sink).frequency<sink.frequency);
  assert(soundPattern(-8,Sound::Sink).periodMs<sink.periodMs);
  SoundSequencer a;
  assert(a.update(0,false,0)==0);
  assert(a.update(0.5,true,100)==1100);
  // Changes during a beep or pause cannot restart, retune or cut it short.
  assert(a.update(2,true,200)==1100);
  assert(a.update(2,true,500)==0);
  assert(a.update(0.7,true,799)==0);
  assert(a.update(2,true,800)==2000); // Apply the latest speed on next note.
  assert(a.update(2,true,917)==0);
  assert(a.update(2,true,1060)==2000);
  assert(a.update(2.01,true,1100)==2000);
  assert(a.update(1.99,true,1150)==2000);
  assert(a.update(0.15,true,1160)==2000); // Hysteresis preserves climb.
  assert(a.update(0.09,true,1170)==0&&a.mode==Sound::Silent);
  assert(a.update(-2,true,1200)==450&&a.mode==Sound::Sink);
  assert(a.update(-2,true,1600)==0);
  assert(a.update(-2,true,2000)==450);
  assert(a.update(-1.9,true,2010)==450);
  assert(a.update(-1.7,true,2020)==0);
  assert(a.update(-10,true,2100)==700&&a.mode==Sound::Alarm);
  assert(a.update(-10,true,2280)==1800);
  assert(a.update(-10,true,2460)==700);
  assert(a.update(NAN,true,2500)==0);
  assert(a.update(2,true,2600)==2000);
  assert(a.update(2,false,2601)==0&&a.mode==Sound::Silent);
  assert(a.update(2,true,3000)==2000);a.reset();assert(a.mode==Sound::Silent);
  uint32_t wrap=UINT32_MAX-50;
  assert(a.update(2,true,wrap)==2000);
  assert(a.update(2,true,wrap+150)==0);
  assert(a.update(2,true,wrap+260)==2000);
  // Jittering samples produce one clean on/off pair per fixed cycle.
  a.reset();uint32_t previous=0;int rises=0,falls=0;
  for(uint32_t t=0;t<2100;t+=10){
    uint32_t tone=a.update(t%20?0.51:0.49,true,t);
    if(tone&&!previous)++rises;
    if(!tone&&previous)++falls;
    if(tone)assert(tone==1100);
    previous=tone;
  }
  assert(rises==3&&falls==3);
  puts("PASS: monotonic pitch/cadence, pulsed sink, stable notes under speed changes/noise, silence, hysteresis, alarm and timer wrap");
}
