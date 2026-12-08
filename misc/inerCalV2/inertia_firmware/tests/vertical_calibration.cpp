#include "calibration.h"
#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>

constexpr double Pi = 3.14159265358979323846;
// A single fixed window: acceptance or failure must never extend the capture.
template <class Signal> const char *run(Calibration &c, Signal signal) {
  assert(c.target == uint32_t(c.rateHz) * 5);
  while (c.n < c.target) c.add(signal(double(c.n) / c.rateHz));
  const char *failure = c.finishWindow();
  assert(c.target == uint32_t(c.rateHz) * 5);
  return failure;
}
void assertUnchanged(const Settings &before, const Settings &after) {
  assert(before.verticalValid == after.verticalValid);
  for (int i = 0; i < 3; i++) {
    assert(before.vertical[i] == after.vertical[i]);
    assert(before.gyroBias[i] == after.gyroBias[i]);
    assert(before.accelOffset[i] == after.accelOffset[i]);
    assert(before.accelScale[i] == after.accelScale[i]);
  }
}
int main() {
  Settings saved;
  saved.gyroValid = saved.accelValid = saved.verticalValid = true;
  saved.vertical[0] = 0.6f; saved.vertical[1] = 0; saved.vertical[2] = 0.8f;
  const float offsets[] = {0.12f, -0.08f, 0.05f}, scales[] = {1.02f, 0.98f, 1.01f};
  for (int i = 0; i < 3; i++) {
    saved.gyroBias[i] = 0.01f * (i + 1);
    saved.accelOffset[i] = offsets[i];
    saved.accelScale[i] = scales[i];
  }
  const double z[] = {0.3, -0.4, std::sqrt(0.75)};
  const double u[] = {0.8, 0.6, 0};
  const double v[] = {-z[2] * u[1], z[2] * u[0], z[0] * u[1] - z[1] * u[0]};
  for (int rate : {52, 104, 208}) {
    for (double period : {0.5, 1.3, 3.7, 4.0, 5.0}) {
      for (double phase : {0.1, 1.4, 2.9}) {
        Calibration c;
        c.begin(CalibrationKind::Vertical, saved, rate);
        const char *failure = run(c, [&](double t) {
          ImuSample s;
          double wave = 2 * Pi * t / period + phase;
          for (int i = 0; i < 3; i++) {
            // Residual torsion + tangential acceleration; arbitrary mounting,
            // and uncalibrated accelerometer values on the input boundary.
            s.gyro[i] = saved.gyroBias[i] + 0.6 * std::sin(wave) * z[i];
            double corrected = STANDARD_GRAVITY * z[i] + 0.8 * std::sin(wave) * u[i] + 0.4 * std::cos(wave) * v[i];
            s.accel[i] = saved.accelOffset[i] + corrected / saved.accelScale[i];
          }
          return s;
        });
        assert(!std::strlen(failure) && c.complete() && c.candidate.verticalValid);
        double error = 0, norm = 0;
        for (int i = 0; i < 3; i++) {
          error += std::pow(c.candidate.vertical[i] - z[i], 2);
          norm += std::pow(c.candidate.vertical[i], 2);
          assert(c.candidate.gyroBias[i] == saved.gyroBias[i]);
        }
        assert(std::sqrt(error) < 0.03); // <1.8 degrees in these simulated conditions
        assert(c.n == uint32_t(rate) * 5);
        assert(std::abs(norm - 1) < 1e-6);
      }
    }
  }
  // Strong differences between the two halves fail promptly, preserving settings.
  Calibration c;
  c.begin(CalibrationKind::Vertical, saved, 104);
  const char *transientFailure = run(c, [&](double t) {
    ImuSample s = {{0, 0, float(0.5 * std::sin(2 * Pi * t))},
                   {t < 2.5 ? 0.8f : -0.8f, 0, STANDARD_GRAVITY}};
    for (int i = 0; i < 3; i++) s.accel[i] = saved.accelOffset[i] + s.accel[i] / saved.accelScale[i];
    return s;
  });
  assert(std::strlen(transientFailure) && !c.complete());
  assertUnchanged(saved, c.candidate);
  // Drift, vigorous translation, and non-gravity means fail within five seconds.
  for (int scenario = 0; scenario < 3; scenario++) {
    c.begin(CalibrationKind::Vertical, saved, 104);
    const char *failure = run(c, [&](double t) {
      ImuSample s = {{0, 0, 0}, {0, 0, STANDARD_GRAVITY}};
      if (scenario == 0) s.accel[0] = 0.8 * t;
      if (scenario == 1) s.accel[0] = 4 * std::sin(2 * Pi * t);
      if (scenario == 2) s.accel[2] = 0;
      for (int i = 0; i < 3; i++) s.accel[i] = saved.accelOffset[i] + s.accel[i] / saved.accelScale[i];
      return s;
    });
    assert(std::strlen(failure) && !c.complete());
    assert(c.n == 5 * 104 && c.target == 5 * 104);
    assertUnchanged(saved, c.candidate);
  }
  // Stationary calibrations retain their gyro-motion rejection.
  for (auto kind : {CalibrationKind::Quick, CalibrationKind::SixFace}) {
    c.begin(kind, saved, 104);
    c.waiting = false;
    while (c.n < c.target) {
      double t = double(c.n) / c.rateHz;
      c.add({{0, 0, float(0.5 * std::sin(2 * Pi * t))}, {STANDARD_GRAVITY, 0, 0}});
    }
    assert(std::strlen(c.finishWindow()));
    assertUnchanged(saved, c.candidate);
  }
  std::cout << "PASS: moving vertical across periods/phases/rates, calibrated axes, fixed five-second averaging, prompt rejection, saved calibration preservation\n";
}
