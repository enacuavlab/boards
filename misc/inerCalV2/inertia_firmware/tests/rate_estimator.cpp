#include "rate_estimator.h"
#include <cassert>
#include <cmath>
#include <iostream>

// Polls at ~20 ms with jitter; the FIFO count is floor(rate * t).
int main() {
  for (double rate : {51.3, 104.0, 212.7}) {
    RateEstimator e;
    const uint32_t t0 = UINT32_MAX - 3000000; // crosses micros() rollover
    e.reset(t0);
    uint32_t seed = 1;
    double t = 0;
    for (int i = 0; t < 1.0; i++) {
      t += 0.020 + ((seed = seed * 1103515245 + 12345) >> 16) % 5000 * 1e-6;
      e.add(t0 + uint32_t(t * 1e6), uint32_t(rate * t));
    }
    assert(e.rateHz() == 0); // not enough span yet
    while (t < 20.0) {
      t += 0.020 + ((seed = seed * 1103515245 + 12345) >> 16) % 5000 * 1e-6;
      e.add(t0 + uint32_t(t * 1e6), uint32_t(rate * t));
    }
    assert(std::fabs(e.rateHz() / rate - 1) < 2e-4);
  }
  std::cout << "PASS: output data rate estimate within 0.02 % after 20 s, micros rollover\n";
}
