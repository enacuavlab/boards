#pragma once
#include <cstdint>
constexpr float STANDARD_GRAVITY = 9.80665f;
struct Settings {
  uint32_t version = 1;
  float gyroBias[3] = {0, 0, 0}, accelOffset[3] = {0, 0, 0}, accelScale[3] = {1, 1, 1},
        vertical[3] = {0, 0, 1};
  float gravityReference[3] = {0, 0, 0};
  float batteryDividerRatio = 2;
  uint16_t sampleRate = 104, gyroRangeDps = 250;
  bool gyroValid = false, accelValid = false, verticalValid = false;
  char calibratedAt[32] = {0};
};
struct ImuSample {
  float gyro[3], accel[3];
  bool saturated = false;
};
