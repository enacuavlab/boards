#pragma once
#include <stdint.h>
namespace servo {
constexpr uint32_t LongMs=1000, DoubleMs=500, IdleMs=300000;
struct State { int pulse=1500, frequency=50, m1=1000, m2=1500; bool frequencyMode=false, coarse=true; };
inline int clamp(int n,int lo,int hi){return n<lo?lo:n>hi?hi:n;}
// Move to the next/previous grid point, then take any remaining steps.
// With zero steps, switching precision never changes the current value.
inline int steppedValue(int current,int steps,int quantum,int lo,int hi){
 if(steps==0)return current;
 const int grid=steps>0?current/quantum:(current+quantum-1)/quantum;
 return clamp((grid+steps)*quantum,lo,hi);
}
enum class Action { Pulse, Frequency, Step, Precision, Selection, Recall1, Recall2, Store1, Store2 };
inline void apply(State &s,Action a,int value=0){
 switch(a){
 case Action::Pulse:s.pulse=clamp(value,500,2500);break;
 case Action::Frequency:s.frequency=clamp(value,50,400);break;
 case Action::Step:if(s.frequencyMode)s.frequency=steppedValue(s.frequency,value,s.coarse?10:1,50,400);else s.pulse=steppedValue(s.pulse,value,s.coarse?100:1,500,2500);break;
 case Action::Precision:s.coarse=!s.coarse;break;
 case Action::Selection:s.frequencyMode=!s.frequencyMode;break;
 case Action::Recall1:s.pulse=s.m1;break;case Action::Recall2:s.pulse=s.m2;break;
 case Action::Store1:s.m1=s.pulse;break;case Action::Store2:s.m2=s.pulse;break;
 }
}
inline bool valid(const State&s){return s.pulse>=500&&s.pulse<=2500&&s.frequency>=50&&s.frequency<=400&&s.m1>=500&&s.m1<=2500&&s.m2>=500&&s.m2<=2500;}
// Debounced edge events. A held boot/wakeup button is ignored until released.
struct Button {
 bool raw=false, down=false, blocked=false, longSent=false; uint32_t changed=0, pressed=0;
 void begin(bool held,uint32_t now){raw=down=blocked=held;changed=pressed=now;}
 // 1=press, 2=short release, 3=long; no short event after long.
 int poll(bool level,uint32_t now){
 if(level!=raw){raw=level;changed=now;}
 if(now-changed>=25&&down!=raw){down=raw;if(!down){if(blocked){blocked=false;return 0;}return longSent?0:2;}if(!blocked){pressed=now;longSent=false;return 1;}}
 if(down&&!blocked&&!longSent&&now-pressed>=LongMs){longSent=true;return 3;}return 0;
 }
 bool held() const {return down&&!blocked;}
};
// M1 and M2 held together. poll() returns true once, LongMs after both are
// down. From the moment both are down until both are released, the single
// button events must be ignored (no recall or store from the chord).
struct Chord {
 bool active=false, fired=false, both=false; uint32_t since=0;
 bool poll(bool aHeld,bool bHeld,uint32_t now){
  if(aHeld&&bHeld){
   if(!both){both=true;since=now;if(!active){active=true;fired=false;}}
   else if(!fired&&now-since>=LongMs){fired=true;return true;}
  }else{both=false;if(!aHeld&&!bHeld)active=false;}
  return false;
 }
};
// Resolve encoder releases before producing a short-click action.
// Return: 0 none, 1 precision, 2 selection, 3 sleep.
struct EncoderClicks {
 bool pending=false;
 uint32_t releasedAt=0;
 int poll(int buttonEvent, bool down, uint32_t now) {
   if (buttonEvent==3) { pending=false; return 3; }
   if (buttonEvent==2) {
     if (pending && now-releasedAt<=DoubleMs) { pending=false; return 2; }
     const bool expired=pending;
     pending=true; releasedAt=now;
     return expired ? 1 : 0;
   }
   if (pending && !down && now-releasedAt>DoubleMs) { pending=false; return 1; }
   return 0;
 }
};

}
