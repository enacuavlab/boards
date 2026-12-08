#pragma once
#include "retention.h"

// Publish a pending complete period. The running transmission is never stopped.
void setPwmWaveform(servo::Waveform wave);
// Only used after servo power has been disabled, before deep sleep.
void stopPwmOutput();
