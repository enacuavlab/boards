#pragma once
#include "retention.h"
#include <stddef.h>

namespace servo {
// One full period occupies exactly half the C3 RMT's 48-symbol RAM.
// Refilling an inactive half never changes the period being transmitted.
constexpr size_t PwmPeriodSymbols = 24;
struct PwmPeriod {
  uint32_t symbols[PwmPeriodSymbols];
};

inline PwmPeriod encodePwmPeriod(Waveform wave) {
  PwmPeriod result{};
  // Split the HIGH plateau into positive-duration, adjacent HIGH segments.
  // Reserve the final half-symbol for LOW, even when LOW is only a few us.
  // At 100% all 48 half-symbols are HIGH. No zero-duration EOF markers.
  const bool full = wave.pulse == wave.period;
  const uint32_t highSegments = full ? 48 : 47;
  uint32_t elapsed = 0;
  for (size_t i = 0; i < PwmPeriodSymbols * 2; ++i) {
    uint32_t duration, level;
    if (i < highSegments) {
      const uint32_t end = (i + 1) * wave.pulse / highSegments;
      duration = end - elapsed;
      elapsed = end;
      level = 1;
    } else {
      duration = wave.period - wave.pulse;
      level = 0;
    }
    const uint32_t half = duration | (level << 15);
    result.symbols[i / 2] |= half << ((i % 2) * 16);
  }
  return result;
}
} // namespace servo
