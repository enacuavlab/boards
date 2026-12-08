#pragma once
#include <cstdint>

// The raw input is already a trimmed mean of ADC measurements. Thresholds use
// that robust value; display smoothing must not delay protection indefinitely.
class BatteryMonitor {
  bool initialized = false, criticalPending = false;
  uint32_t criticalSince = 0;

public:
  float voltage = 0;
  bool low = false;
  void reset() {
    initialized = false;
    criticalPending = false;
    voltage = 0;
    low = false;
  }
  bool update(float robustVoltage, uint32_t now, uint32_t confirmMs) {
    voltage = initialized ? 0.8f * voltage + 0.2f * robustVoltage : robustVoltage;
    initialized = true;
    if (robustVoltage <= 3.4f)
      low = true;
    else if (robustVoltage >= 3.5f)
      low = false;
    if (robustVoltage > 3.0f) {
      criticalPending = false;
      return false;
    }
    if (!criticalPending) {
      criticalSince = now;
      criticalPending = true;
    }
    return uint32_t(now - criticalSince) >= confirmMs;
  }
};
inline bool inactivityExpired(uint32_t now, uint32_t lastActivity, bool acquiring,
                              uint32_t acquisitionStart, bool calibrating,
                              uint32_t calibrationStart, uint32_t inactivityMs, uint32_t graceMs,
                              uint32_t calibrationDeadlineMs) {
  if (calibrating && uint32_t(now - calibrationStart) < calibrationDeadlineMs)
    return false;
  if (acquiring && uint32_t(now - acquisitionStart) < graceMs)
    return false;
  return uint32_t(now - lastActivity) >= inactivityMs;
}
