#pragma once
#include <cstdint>

// Least-squares slope of "frames produced" against the ESP32 crystal clock.
// Each observation is exact in frames and late by at most one sample period,
// so the fitted slope converges on the sensor's true output data rate.
class RateEstimator {
  uint32_t start_ = 0, last_ = 0;
  double n_ = 0, sx_ = 0, sy_ = 0, sxx_ = 0, sxy_ = 0;

public:
  static constexpr uint32_t MinSpanUs = 2000000;
  void reset(uint32_t nowUs) {
    start_ = last_ = nowUs;
    n_ = sx_ = sy_ = sxx_ = sxy_ = 0;
  }
  void add(uint32_t nowUs, uint32_t frames) {
    last_ = nowUs;
    const double x = (nowUs - start_) * 1e-6, y = frames;
    n_++;
    sx_ += x;
    sy_ += y;
    sxx_ += x * x;
    sxy_ += x * y;
  }
  // 0 until observations span MinSpanUs.
  float rateHz() const {
    const double d = n_ * sxx_ - sx_ * sx_;
    if (uint32_t(last_ - start_) < MinSpanUs || d <= 0)
      return 0;
    return float((n_ * sxy_ - sx_ * sy_) / d);
  }
};
