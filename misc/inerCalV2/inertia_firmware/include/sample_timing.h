#pragma once
#include <cstdint>

// Buffered samples prove the IMU is producing data even when the main loop
// was delayed. FIFO overflow is checked separately before this watchdog.
inline bool sampleTimedOut(uint32_t now, uint32_t lastRead, uint16_t pendingFrames,
                           uint32_t timeoutMs = 1000) {
  return pendingFrames == 0 && uint32_t(now - lastRead) > timeoutMs;
}
