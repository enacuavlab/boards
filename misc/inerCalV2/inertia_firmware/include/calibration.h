#pragma once
#include "model.h"
#include <algorithm>
#include <cmath>
enum class CalibrationKind { Quick, SixFace, Vertical };
inline const char *calibrationName(CalibrationKind kind) {
  return kind == CalibrationKind::Quick     ? "quick"
         : kind == CalibrationKind::SixFace ? "six_face"
                                            : "vertical";
}
// A bounded window plus a 120 s total deadline protects calibration from inactivity.
class Calibration {
public:
  static constexpr uint16_t VerticalSeconds = 5;
  CalibrationKind kind;
  int face = 0;
  uint32_t n = 0, target = 0;
  bool waiting = false;
  Settings candidate;
  double sumG[3] = {}, sumA[3] = {}, sqG[3] = {}, sqA[3] = {};
  double verticalFirstHalf[3] = {};
  uint16_t rateHz = 104;
  bool verticalComplete = false;
  float faces[6][3] = {}, biases[6][3] = {};
  void resetWindow() {
    n = 0;
    for (int i = 0; i < 3; i++)
      sumG[i] = sumA[i] = sqG[i] = sqA[i] = 0;
    for (double &value : verticalFirstHalf)
      value = 0;
  }
  void begin(CalibrationKind k, const Settings &s, int rate) {
    kind = k;
    candidate = s;
    face = 0;
    waiting = k == CalibrationKind::SixFace;
    rateHz = rate;
    verticalComplete = false;
    target = rate * (k == CalibrationKind::Vertical ? VerticalSeconds : 3);
    resetWindow();
  }
  void add(const ImuSample &s) {
    if (waiting)
      return;
    n++;
    for (int i = 0; i < 3; i++) {
      sumG[i] += s.gyro[i];
      sqG[i] += double(s.gyro[i]) * s.gyro[i];
      float a = kind == CalibrationKind::Vertical
                    ? (s.accel[i] - candidate.accelOffset[i]) * candidate.accelScale[i]
                    : s.accel[i];
      sumA[i] += a;
      sqA[i] += double(a) * a;
      if (kind == CalibrationKind::Vertical && n <= target / 2)
        verticalFirstHalf[i] += a;
    }
  }
  // Empty means accepted window.
  // No candidate values are changed until a complete valid result exists.
  const char *finishWindow() {
    if (!n || n < target)
      return "Incomplete calibration window";
    float a[3], g[3], an = 0, av = 0, gv = 0;
    for (int i = 0; i < 3; i++) {
      if (!std::isfinite(sumA[i]) || !std::isfinite(sumG[i]) || !std::isfinite(sqA[i]) ||
          !std::isfinite(sqG[i]))
        return "Invalid sensor values: retry calibration";
      const double meanA = sumA[i] / n, meanG = sumG[i] / n;
      a[i] = meanA;
      g[i] = meanG;
      an += a[i] * a[i];
      av += std::max(0., sqA[i] / n - meanA * meanA);
      gv += std::max(0., sqG[i] / n - meanG * meanG);
    }
    an = sqrt(an);
    if (kind == CalibrationKind::Vertical)
      return finishVertical(a, an, av);
    // Motion detection uses only full-window variance (sum of XYZ variances).
    // Constant sensor bias and differences from the first sample are not motion.
    constexpr float MaxGyroVariance = 0.00008f, MaxAccelVariance = 0.025f;
    if (gv > MaxGyroVariance)
      return "Gyro variance too high: keep the sensor still and retry";
    if (av > MaxAccelVariance)
      return "Acceleration variance too high: keep the sensor still and retry";
    if (kind == CalibrationKind::Quick) {
      for (int i = 0; i < 3; i++) {
        candidate.gyroBias[i] = g[i];
        candidate.gravityReference[i] = a[i];
      }
      candidate.gyroValid = true;
    } else {
      int axis = face / 2;
      float sign = face % 2 ? -1 : 1;
      if (a[axis] * sign < 0.95f * an)
        return "Incorrect face: align the indicated sensor axis vertically";
      for (int i = 0; i < 3; i++) {
        faces[face][i] = a[i];
        biases[face][i] = g[i];
      }
      face++;
      waiting = true;
      if (face == 6) {
        for (int i = 0; i < 3; i++) {
          float positive = faces[i * 2][i], negative = faces[i * 2 + 1][i];
          float scale = 2 * STANDARD_GRAVITY / (positive - negative);
          if (!std::isfinite(scale) || scale < 0.8f || scale > 1.2f)
            return "Invalid accelerometer span";
          candidate.accelOffset[i] = (positive + negative) / 2;
          candidate.accelScale[i] = scale;
          candidate.gyroBias[i] = 0;
          for (int j = 0; j < 6; j++)
            candidate.gyroBias[i] += biases[j][i] / 6;
        }
        candidate.accelValid = candidate.gyroValid = true;
        candidate.verticalValid = false;
      }
    }
    return "";
  }
  float windowFraction() const {
    return waiting || !target ? 0.0f : std::min(1.0f, float(n) / target);
  }
  float overallFraction() const {
    return kind == CalibrationKind::SixFace ? (face + windowFraction()) / 6.0f : windowFraction();
  }
  float remainingSeconds(uint16_t rate) const {
    return rate ? target * (1.0f - windowFraction()) / rate : 0.0f;
  }
  const char *name() const {
    return calibrationName(kind);
  }
  bool complete() const {
    if (kind == CalibrationKind::Vertical)
      return verticalComplete;
    return kind != CalibrationKind::SixFace || face == 6;
  }

private:
  const char *finishVertical(const float mean[3], float norm, float variance) {
    // A short window must tolerate differences between opposite swing phases.
    // Reject gross drift, without requiring a stationary suspended pendulum.
    constexpr float MaxMeanDifference = 0.12f * STANDARD_GRAVITY;
    constexpr float MaxDynamicRms = 0.20f * STANDARD_GRAVITY;
    const uint32_t halfSamples = n / 2;
    double disagreement = 0;
    for (int axis = 0; axis < 3; axis++) {
      const double first = verticalFirstHalf[axis];
      const double delta = first / halfSamples - (sumA[axis] - first) / (n - halfSamples);
      disagreement += delta * delta;
    }
    // Gyro motion is deliberately NOT gated: rotation about the physical
    // vertical is precisely what the suspended pendulum is expected to do.
    const char *failure = nullptr;
    if (!std::isfinite(norm) || norm < 0.9f * STANDARD_GRAVITY || norm > 1.1f * STANDARD_GRAVITY)
      failure = "Mean acceleration is not gravity-like; reduce motion and retry";
    else if (!std::isfinite(variance) || variance > MaxDynamicRms * MaxDynamicRms)
      failure = "Motion remains too large; reduce swing and retry";
    else if (!std::isfinite(disagreement) || disagreement > MaxMeanDifference * MaxMeanDifference)
      failure = "Vertical average has not converged; reduce swing and retry";
    if (failure)
      return failure;
    for (int axis = 0; axis < 3; axis++)
      candidate.vertical[axis] = mean[axis] / norm;
    candidate.verticalValid = true;
    verticalComplete = true;
    return "";
  }
};
