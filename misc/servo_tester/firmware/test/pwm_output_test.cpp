#include <cassert>
#include <iostream>
#include <driver/rmt_tx.h>
#include "pwm_output.h"
#include "pwm_period.h"
unsigned starts=0,stops=0,enables=0;
int outputLevel=-1;
EncodeCallback callback=nullptr;
rmt_symbol_word_t hardwareBuffer[48]{};

static void checkPeriod(size_t offset,servo::Waveform wave) {
 const auto expected=servo::encodePwmPeriod(wave);
 for(size_t i=0;i<24;++i)assert(hardwareBuffer[offset+i].val==expected.symbols[i]);
}
int main() {
 using namespace servo;
 Waveform old={20000,1500};setPwmWaveform(old);
 assert(starts==1&&enables==1&&stops==0);
 checkPeriod(0,old);checkPeriod(24,old);
 // Commands during any plateau do not modify either committed period.
 for(int pulse=500;pulse<=2500;++pulse){
   setPwmWaveform({20000,unsigned(pulse)});
   checkPeriod(0,old);checkPeriod(24,old);
   assert(starts==1&&enables==1&&stops==0);
 }
 bool done=true;
 assert(callback(nullptr,0,48,23,hardwareBuffer,&done,nullptr)==0&&!done);
 checkPeriod(0,old);
 // Simulate a half-buffer becoming inactive. Only future complete periods change.
 assert(callback(nullptr,0,48,24,hardwareBuffer,&done,nullptr)==24&&!done);
 checkPeriod(0,{20000,2500});checkPeriod(24,old);
 const Waveform full={2500,2500};setPwmWaveform(full);
 checkPeriod(0,{20000,2500});checkPeriod(24,old);
 assert(callback(nullptr,0,72,24,hardwareBuffer+24,&done,nullptr)==24&&!done);
 checkPeriod(24,full);
 setPwmWaveform({2500,500});
 checkPeriod(24,full);
 assert(callback(nullptr,0,96,24,hardwareBuffer,&done,nullptr)==24&&!done);
 checkPeriod(0,{2500,500});checkPeriod(24,full);
 assert(starts==1&&enables==1&&stops==0);
 stopPwmOutput();assert(stops==1&&outputLevel==0);
 std::cout<<"PWM transport tests passed\n";
}
