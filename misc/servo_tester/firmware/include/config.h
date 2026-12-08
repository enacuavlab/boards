#pragma once
// Must match the assembled divider: (Rtop + Rbottom) / Rbottom. 0 disables the measurement.
#ifndef BATTERY_DIVIDER_RATIO
#define BATTERY_DIVIDER_RATIO 2.0f
#endif
#ifndef BATTERY_CALIBRATION
#define BATTERY_CALIBRATION 1.0f
#endif
constexpr int M2=3,M1=2,BATTERY=4,ENABLE_5V=5,SDA_PIN=6,SCL_PIN=7,PWM_PIN=21,ENC_A=20,ENC_SW=9,ENC_B=10;
constexpr bool EnableActiveHigh=true;
// This encoder has a detent every half quadrature cycle.
constexpr int EncoderTransitionsPerDetent=2;
