#include "model.h"
#include "retention.h"
#include "pwm_period.h"
#include <cassert>
#include <iostream>
using namespace servo;
int main(){
 State s;assert(valid(s));assert(s.pulse==1500&&s.frequency==50&&s.m1==1000&&s.m2==1500);
 s.coarse=false;
 apply(s,Action::Pulse,1537);apply(s,Action::Precision);apply(s,Action::Step,1);assert(s.pulse==1600);
 apply(s,Action::Pulse,9999);assert(s.pulse==2500);apply(s,Action::Selection);apply(s,Action::Step,1);assert(s.frequency==60&&s.pulse==2500);
 apply(s,Action::Frequency,400);apply(s,Action::Recall1);assert(s.pulse==1000&&s.frequency==400);
 apply(s,Action::Pulse,1234);apply(s,Action::Store2);apply(s,Action::Pulse,500);apply(s,Action::Recall2);assert(s.pulse==1234&&s.frequency==400);
 apply(s,Action::Frequency,900);assert(s.frequency==400);apply(s,Action::Frequency,0);assert(s.frequency==50);
 // Strictly next/previous multiple, including already aligned values.
 for(int pulse=500;pulse<=2500;++pulse){
   State coarse;coarse.coarse=true;coarse.pulse=pulse;
   apply(coarse,Action::Step,1);
   assert(coarse.pulse==clamp((pulse/100+1)*100,500,2500));
   coarse.pulse=pulse;apply(coarse,Action::Step,-1);
   assert(coarse.pulse==clamp(((pulse+99)/100-1)*100,500,2500));
 }
 State coarse;coarse.coarse=true;coarse.frequencyMode=true;coarse.frequency=57;
 apply(coarse,Action::Step,1);assert(coarse.frequency==60);
 apply(coarse,Action::Step,-1);assert(coarse.frequency==50);
 coarse.frequency=57;apply(coarse,Action::Step,-1);assert(coarse.frequency==50);
 coarse.frequencyMode=false;coarse.pulse=1537;apply(coarse,Action::Step,-1);assert(coarse.pulse==1500);
 coarse.pulse=1537;apply(coarse,Action::Step,0);assert(coarse.pulse==1537);
 apply(coarse,Action::Precision);assert(coarse.pulse==1537);
 apply(coarse,Action::Step,1);assert(coarse.pulse==1538);
 Button b;b.begin(false,0);assert(b.poll(true,100)==0);assert(b.poll(false,110)==0);assert(b.poll(false,140)==0);
 assert(b.poll(true,200)==0);assert(b.poll(true,225)==1);assert(b.poll(true,1224)==0);assert(b.poll(true,1225)==3);assert(b.poll(false,1230)==0);assert(b.poll(false,1255)==0);
 b.begin(true,0);assert(b.poll(true,2000)==0);b.poll(false,2010);assert(b.poll(false,2035)==0);b.poll(true,2100);assert(b.poll(true,2125)==1);b.poll(false,2200);assert(b.poll(false,2225)==2);
 b.begin(false,0xfffffff0u);b.poll(true,0xfffffff5u);assert(b.poll(true,20)==1);
 {
  // M1+M2 chord: one toggle after LongMs of both held, active until both released.
  Chord c;
  assert(!c.poll(true,false,0)&&!c.active);
  assert(!c.poll(true,true,100)&&c.active);
  assert(!c.poll(true,true,1099));assert(c.poll(true,true,1100));
  assert(!c.poll(true,true,5000)); // fires once per chord
  assert(!c.poll(false,true,5100)&&c.active); // one released: still suppressing
  assert(!c.poll(true,true,6200)&&c.active); // re-pressed before full release: no repeat
  assert(!c.poll(false,false,6300)&&!c.active);
  assert(!c.poll(true,true,7000));assert(!c.poll(false,true,7500));assert(!c.poll(true,true,8100)); // short chord
  assert(c.active);assert(!c.poll(false,false,8200)&&!c.active);
  assert(!c.poll(true,true,0xfffffff0u));assert(c.poll(true,true,0xfffffff0u+LongMs)); // millis wrap
  // A button held from wake-up is not "held" until released once.
  Button w;w.begin(true,0);assert(!w.held());w.poll(false,10);w.poll(false,40);w.poll(true,100);w.poll(true,130);assert(w.held());
 }
 EncoderClicks clicks;
 assert(clicks.poll(2,false,100)==0);assert(clicks.poll(0,false,600)==0);
 assert(clicks.poll(0,false,601)==1);assert(clicks.poll(0,false,700)==0);
 assert(clicks.poll(2,false,1000)==0);assert(clicks.poll(2,false,1500)==2);
 assert(clicks.poll(0,false,2100)==0); // double click emits no short click
 assert(clicks.poll(2,false,2200)==0);assert(clicks.poll(1,true,2300)==0);
 assert(clicks.poll(0,true,2800)==0);assert(clicks.poll(3,true,3800)==3);
 assert(clicks.poll(0,false,3900)==0); // long cancels pending short
 assert(clicks.poll(2,false,4000)==0);assert(clicks.poll(2,false,4501)==1);
 assert(clicks.poll(0,false,5002)==1); // two separated short clicks
 Saved saved={0x53525632,1,1637,250,1200,2100,100000000LL,0};saved.checksum=checksum(saved);
 assert(restore(saved,true,saved.sleepUs+3599999999LL).pulse==1637);
 assert(restore(saved,true,saved.sleepUs+3600000000LL).pulse==1500);
 assert(restore(saved,false,saved.sleepUs+10).pulse==1500);
 assert(restore(saved,true,saved.sleepUs-1).pulse==1500);
 saved.m1=99999;assert(restore(saved,true,saved.sleepUs+10).pulse==1500);
 saved.checksum=checksum(saved);assert(restore(saved,true,saved.sleepUs+10).pulse==1500);
 for(int f=50;f<=400;f++)for(int p=500;p<=2500;p++){
   State w;w.frequency=f;w.pulse=p;auto wave=waveform(w);
   assert(wave.period>=2500&&wave.period<=20000);assert(wave.pulse==unsigned(p));
   assert(wave.period-wave.pulse<=32767);assert(wave.pulse<=32767);
   auto encoded=encodePwmPeriod(wave);
   unsigned elapsed=0,high=0,fallingEdges=0;
   bool previousHigh=true;
   for(auto symbol:encoded.symbols)for(int shift=0;shift<32;shift+=16){
     const unsigned half=(symbol>>shift)&0xffffu,duration=half&0x7fffu;
     const bool level=half&0x8000u;
     assert(duration>0); // zero would terminate an RMT stream
     if(level){assert(elapsed<wave.pulse);high+=duration;}
     else{assert(elapsed>=wave.pulse);if(previousHigh)++fallingEdges;}
     elapsed+=duration;previousHigh=level;
   }
   assert(elapsed==wave.period&&high==wave.pulse);
   assert(fallingEdges==(wave.pulse==wave.period?0u:1u));
 }
 State full;full.pulse=2500;full.frequency=400;assert(waveform(full).pulse==waveform(full).period);
 std::cout<<"Model and button tests passed\n";
}
