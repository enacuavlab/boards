#include "calibration.h"
#include <cassert>
#include <cstring>
#include <iostream>
void capture(Calibration &c, const ImuSample &s) {
  for (uint32_t i = 0; i < c.target; i++)
    c.add(s);
}
int main() {
  Settings previous;
  previous.gyroBias[0] = .02f;
  previous.gyroValid = true;
  previous.verticalValid = true;
  Calibration c;
  c.begin(CalibrationKind::Quick, previous, 104);
  ImuSample sample = {{.012f, -.004f, .003f}, {0, 0, STANDARD_GRAVITY}};
  capture(c, sample);
  assert(!std::strlen(c.finishWindow()));
  assert(c.candidate.gyroValid);
  assert(std::abs(c.candidate.gyroBias[0] - .012) < 1e-6);
  assert(c.candidate.verticalValid);
  // A moving window must not modify the candidate inherited from storage.
  c.begin(CalibrationKind::Quick, previous, 104);
  for (uint32_t i = 0; i < c.target; i++) {
    sample.gyro[0] = i % 2 ? 1 : -1;
    c.add(sample);
  }
  assert(std::strlen(c.finishWindow()));
  assert(c.candidate.gyroBias[0] == previous.gyroBias[0]);
  // Variance alone determines motion: static offsets and isolated deviations
  // below the full-window variance limit must not falsely reject a still sensor.
  for (int rate : {52, 104, 208}) {
    for (auto kind : {CalibrationKind::Quick, CalibrationKind::SixFace}) {
      for (int scenario = 0; scenario < 5; scenario++) {
        c.begin(kind, previous, rate);
        c.waiting = false;
        for (uint32_t i = 0; i < c.target; i++) {
          const float sign = i % 2 ? 1.f : -1.f;
          ImuSample reading = {{.10f, -.04f, .03f}, {STANDARD_GRAVITY, 0, 0}};
          if (scenario == 1) reading.gyro[2] += sign * .02f;
          if (scenario == 2) reading.accel[1] += sign * .30f;
          if (scenario == 3) {
            for (int axis = 0; axis < 3; axis++) {
              reading.gyro[axis] += sign * .002f;
              reading.accel[axis] += sign * .02f;
            }
          }
          if (scenario == 4 && i == 0) {
            reading.gyro[1] += .02f;
            reading.accel[1] += .20f;
          }
          c.add(reading);
        }
        const char *failure = c.finishWindow();
        if (scenario == 1 || scenario == 2) {
          assert(std::strlen(failure));
          assert(std::strstr(failure, "variance too high"));
          assert(c.face == 0);
          for (int axis = 0; axis < 3; axis++) {
            assert(c.candidate.gyroBias[axis] == previous.gyroBias[axis]);
            assert(c.candidate.vertical[axis] == previous.vertical[axis]);
          }
          c.resetWindow();
          capture(c, {{.10f, 0, 0}, {STANDARD_GRAVITY, 0, 0}});
          assert(!std::strlen(c.finishWindow()));
        } else {
          assert(!std::strlen(failure));
          if (kind == CalibrationKind::Quick)
            assert(std::abs(c.candidate.gyroBias[0] - .1f) < 1e-5f);
        }
      }
    }
  }
  // Known gains/offsets on six known orientations, plus independent gyro bias.
  const float offsets[] = {.10f, -.08f, .05f}, scales[] = {1.02f, .98f, 1.01f};
  c.begin(CalibrationKind::SixFace, previous, 52);
  for (int face = 0; face < 6; face++) {
    c.resetWindow();
    c.waiting = false;
    for (int axis = 0; axis < 3; axis++) {
      sample.accel[axis] =
          offsets[axis] +
          (axis == face / 2 ? (face % 2 ? -1 : 1) * STANDARD_GRAVITY / scales[axis] : 0);
      sample.gyro[axis] = .001f * (axis + 1);
    }
    capture(c, sample);
    assert(!std::strlen(c.finishWindow()));
    if (face < 5)
      assert(!c.complete());
  }
  assert(c.complete() && c.candidate.accelValid && !c.candidate.verticalValid);
  for (int axis = 0; axis < 3; axis++) {
    assert(std::abs(c.candidate.accelOffset[axis] - offsets[axis]) < 1e-5);
    assert(std::abs(c.candidate.accelScale[axis] - scales[axis]) < 1e-5);
  }
  Settings full = c.candidate;
  c.begin(CalibrationKind::Vertical, full, 104);
  for (int i = 0; i < 3; i++) {
    sample.accel[i] = offsets[i] + STANDARD_GRAVITY / std::sqrt(3.f) / scales[i];
    sample.gyro[i] = .003f;
  }
  capture(c, sample);
  assert(!std::strlen(c.finishWindow()));
  for (float v : c.candidate.vertical)
    assert(std::abs(v - 1 / std::sqrt(3.f)) < 1e-5);
  // Wrong face cannot advance the guide.
  c.begin(CalibrationKind::SixFace, previous, 104);
  c.waiting = false;
  sample.accel[0] = 0;
  sample.accel[1] = 0;
  sample.accel[2] = STANDARD_GRAVITY;
  capture(c, sample);
  assert(std::strlen(c.finishWindow()));
  assert(c.face == 0);
  // Gross mean drift fails after five seconds without extending the window.
  c.begin(CalibrationKind::Vertical, Settings{}, 104);
  sample.gyro[0] = sample.gyro[1] = sample.gyro[2] = 0;
  for (uint32_t i = 0; i < c.target; i++) {
    sample.accel[0] = i < c.target / 2 ? -1 : 1;
    sample.accel[2] = STANDARD_GRAVITY;
    c.add(sample);
  }
  assert(std::strlen(c.finishWindow()));
  assert(!c.complete() && c.target == 5 * 104);
  // Waiting for a new face must not display the completed previous window as 100%.
  c.begin(CalibrationKind::SixFace, previous, 104);
  assert(c.windowFraction() == 0 && c.overallFraction() == 0);
  assert(c.remainingSeconds(104) == 3);
  c.waiting = false;
  sample = {{0, 0, 0}, {STANDARD_GRAVITY, 0, 0}};
  for (uint32_t i = 0; i < c.target / 2; i++) c.add(sample);
  assert(c.windowFraction() == 0.5f);
  assert(c.remainingSeconds(104) == 1.5f);
  for (uint32_t i = c.target / 2; i < c.target; i++) c.add(sample);
  assert(!std::strlen(c.finishWindow()));
  assert(c.face == 1 && c.waiting && c.windowFraction() == 0);
  assert(std::abs(c.overallFraction() - 1.0f / 6) < 1e-6);
  assert(c.remainingSeconds(104) == 3);
  std::cout << "PASS: gyro stationarity, six known faces, accelerometer gains/offsets, mounted "
               "projection, face rejection, progress windows\n";
}
