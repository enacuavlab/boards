#pragma once
#include <Arduino.h>
namespace Config {
constexpr char FirmwareVersion[] = "1.0.17";
// LED1 (GPIO10): battery alarm; LED2 (GPIO21): system / WiFi status.
constexpr int Wake = 3, Battery = 4, ImuInterrupt = 5, Sda = 6, Scl = 7, Led2 = 21, Button = 20,
              Led1 = 10;
constexpr int LED_ON = LOW, LED_OFF = HIGH;
// Buttons connect to ground; change both wiring and wake polarity if needed.
constexpr int ButtonPressed = LOW;
constexpr uint32_t DebounceMs = 35, LongPressMs = 2000, InactivityMs = 300000,
                   AcquisitionGraceMs = 120000;
constexpr uint32_t StaTimeoutMs = 30000, CriticalConfirmMs = 5000, CalibrationTimeoutMs = 120000;
constexpr uint32_t LedFastHalfMs = 125, LedSlowHalfMs = 500;
constexpr float Gravity = 9.80665f;
} // namespace Config
inline void setLed1(bool on) {
  digitalWrite(Config::Led1, on ? Config::LED_ON : Config::LED_OFF);
}
inline void setLed2(bool on) {
  digitalWrite(Config::Led2, on ? Config::LED_ON : Config::LED_OFF);
}
