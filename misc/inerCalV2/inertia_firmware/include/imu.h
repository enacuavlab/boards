#pragma once
#include "config.h"
#include "model.h"
#include <Arduino.h>
#include <Wire.h>
class Imu {
  uint8_t address = 0x6a;
  float gyroSensitivity = 0.00875f * PI / 180;
  bool write(uint8_t r, uint8_t v) {
    Wire.beginTransmission(address);
    Wire.write(r);
    Wire.write(v);
    return Wire.endTransmission() == 0;
  }
  bool read(uint8_t r, uint8_t *b, size_t n) {
    Wire.beginTransmission(address);
    Wire.write(r);
    if (Wire.endTransmission(false))
      return false;
    if (Wire.requestFrom(address, uint8_t(n)) != n)
      return false;
    for (size_t i = 0; i < n; i++)
      b[i] = Wire.read();
    return true;
  }
  void decode(const uint8_t *b, ImuSample &s) const {
    s.saturated = false;
    for (int i = 0; i < 6; i++) {
      int16_t v = int16_t(uint16_t(b[2 * i]) | (uint16_t(b[2 * i + 1]) << 8));
      if (abs(int(v)) >= 32700)
        s.saturated = true;
      if (i < 3)
        s.gyro[i] = v * gyroSensitivity;
      else
        s.accel[i - 3] = v * 0.000061f * Config::Gravity;
    }
  }

public:
  bool begin() {
    Wire.begin(Config::Sda, Config::Scl);
    Wire.setClock(400000);
    Wire.setTimeOut(20);
    uint8_t id = 0;
    if (!read(0x0f, &id, 1) || id != 0x6a) {
      address = 0x6b;
      if (!read(0x0f, &id, 1) || id != 0x6a)
        return false;
    }
    if (!write(0x12, 1))
      return false;
    delay(20);
    return write(0x12, 0x44);
  }
  bool configure(uint16_t rate, uint16_t range) {
    uint8_t odr = rate == 52 ? 3 : rate == 104 ? 4 : 5;
    uint8_t fs = range == 250 ? 0 : range == 500 ? 4 : range == 1000 ? 8 : 12;
    gyroSensitivity = 0.00875f * (range / 250.f) * PI / 180;
    // FIFO pattern: Gx,Gy,Gz,Ax,Ay,Az. Equal ODR, no decimation.
    if (!write(0x0a, 0) || !write(0x10, odr << 4) || !write(0x11, (odr << 4) | fs))
      return false;
    delay(80); // discard sensor startup transient before establishing sample index zero
    return write(0x06, 96) && write(0x07, 0) && write(0x08, 0x09) && write(0x09, 0) &&
           write(0x0d, 0x08) && write(0x0a, (odr << 3) | 6);
  }
  bool status(uint16_t &words, uint16_t &pattern, bool &overflow) {
    uint8_t b[4];
    if (!read(0x3a, b, 4))
      return false;
    words = b[0] | ((b[1] & 7) << 8);
    overflow = b[1] & 0x40;
    pattern = b[2] | ((b[3] & 3) << 8);
    return true;
  }
  bool available(uint16_t &frames, bool &overflow) {
    uint16_t words = 0, pattern = 0;
    if (!status(words, pattern, overflow))
      return false;
    if (pattern % 6)
      return false; // alignment loss must never silently mix axes
    frames = words / 6;
    return true;
  }
  static constexpr uint8_t FrameBytes = 12;
  // Wire's default buffer is 128 bytes: at most 10 frames per transaction.
  static constexpr uint8_t MaxBurstFrames = 10;
  // True once probeBurst() proved that a multi-byte read of FIFO_DATA_OUT
  // pops consecutive FIFO words; otherwise words are read one at a time.
  bool burst = false;
  // Reads `count` complete Gx,Gy,Gz,Ax,Ay,Az frames.
  bool readFrames(ImuSample *out, uint8_t count) {
    uint8_t b[MaxBurstFrames * FrameBytes];
    if (!count || count > MaxBurstFrames)
      return false;
    if (burst) {
      if (!read(0x3e, b, count * FrameBytes))
        return false;
    } else {
      for (int w = 0; w < count * 6; w++)
        if (!read(0x3e, b + 2 * w, 2))
          return false;
    }
    for (uint8_t f = 0; f < count; f++)
      decode(b + f * FrameBytes, out[f]);
    return true;
  }
  // Must run on an idle, configured sensor. Discards the frame it reads.
  bool probeBurst() {
    burst = false;
    uint16_t words = 0, pattern = 0;
    bool overflow = false;
    for (int i = 0; i < 20 && words < 12; i++) {
      delay(10);
      if (!status(words, pattern, overflow))
        return false;
    }
    if (words < 12 || pattern)
      return false;
    uint8_t b[FrameBytes];
    if (!read(0x3e, b, FrameBytes) || !status(words, pattern, overflow))
      return false;
    // The FIFO pattern counter names the next word. A burst that only popped
    // FIFO_DATA_OUT once would leave it at 1, not back at the frame start.
    burst = pattern == 0;
    return true;
  }
  void powerDown() {
    write(0x0d, 0);
    write(0x0a, 0);
    write(0x10, 0);
    write(0x11, 0);
  }
};
