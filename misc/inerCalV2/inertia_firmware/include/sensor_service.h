#pragma once
#include "calibration.h"
#include "imu.h"
#include "rate_estimator.h"
#include "sample_ring.h"
#include <freertos/FreeRTOS.h>
#include <freertos/queue.h>
#include <freertos/semphr.h>
#include <freertos/task.h>

enum class SensorMode : uint8_t { Off, Preview, Acquisition, Calibration };
enum class SensorEventType : uint8_t { Fault, CalibrationWarning, CalibrationComplete };

// Every start/stop opens a new generation. Events carry the generation that
// produced them, so a late event can never be applied to a newer operation.
struct SensorEvent {
  SensorEventType type;
  uint32_t generation;
  const char *code;    // stable machine-readable code (string literal)
  const char *message; // human-readable explanation (string literal)
};

struct SensorStatus {
  bool ready = false, burstFifo = false, hasReading = false;
  SensorMode mode = SensorMode::Off;
  uint32_t generation = 0;
  ImuSample latest = {};
  uint32_t lastSampleAt = 0, maxServiceGapMs = 0;
  uint32_t captured = 0, saturated = 0, buffered = 0, bufferHighWater = 0;
  uint32_t droppedEvents = 0, taskStackFreeBytes = 0;
  // Sensor output data rate measured against the ESP32 crystal since the
  // last configuration; 0 until enough time has elapsed.
  float measuredRateHz = 0;
};

struct CalibrationProgress {
  CalibrationKind kind = CalibrationKind::Quick;
  int face = 0;
  bool waiting = false;
  uint32_t collected = 0, target = 0;
  float fraction = 0, overallFraction = 0, remainingS = 0;
};

// Threading model
// - The "imu" task exclusively owns the IMU and the I2C bus after begin().
// - Control (start/stop/face) is a synchronous request: the caller's task
//   blocks until the sensor task has applied it. Only the Arduino loop task
//   issues requests.
// - mutex_ guards only shared memory (ring, counters, calibration state).
//   It is never held across I2C, flash, JSON or network work.
class SensorService {
public:
  static constexpr size_t BufferCapacity = 8192; // 32 KiB: ~39 s at 208 Hz
  static constexpr uint32_t TaskStackBytes = 4096;
  bool begin();
  bool startPreview(const Settings &settings);
  bool startAcquisition(const Settings &settings);
  bool startCalibration(CalibrationKind kind, const Settings &settings);
  bool captureFace();
  void stop();
  // Generation of the operation started by the last successful start/stop.
  uint32_t generation() const {
    return generation_;
  }
  bool nextEvent(SensorEvent &event);
  SensorStatus status(bool includeStack = false);
  size_t buffered();
  CalibrationProgress calibrationProgress();
  Settings calibrationCandidate();
  size_t peek(float *values, size_t limit);
  bool consume(size_t count);
  void IRAM_ATTR notifyFromISR();

private:
  enum class Command : uint8_t { None, Start, CaptureFace, Stop };
  struct Request {
    Command command = Command::None;
    SensorMode mode = SensorMode::Off;
    CalibrationKind kind = CalibrationKind::Quick;
    Settings settings;
  };
  static constexpr uint32_t CommandBit = 1, FifoBit = 2;
  static constexpr uint16_t MaxFramesPerPoll = 32;

  // Sensor-task-owned (never touched by other tasks after begin()).
  Imu imu_;
  Settings settings_;
  SensorMode mode_ = SensorMode::Off;
  uint32_t lastServiceAt_ = 0, lastSampleAt_ = 0;
  RateEstimator rate_;
  uint32_t framesRead_ = 0;
  // Request handshake: written by the caller before notify, read by the task.
  Request request_;
  bool requestResult_ = false;
  uint32_t generation_ = 0; // written by the task while the caller waits
  // Shared, guarded by mutex_.
  SampleRing<BufferCapacity> ring_;
  Calibration calibration_;
  SensorStatus data_;
  bool calibrationKnown_ = false;

  SemaphoreHandle_t mutex_ = nullptr, done_ = nullptr;
  QueueHandle_t events_ = nullptr;
  TaskHandle_t task_ = nullptr;

  bool submit(const Request &request);
  void handleRequest();
  bool configure(const Settings &settings, SensorMode mode);
  void powerDown();
  void emit(SensorEventType type, const char *code, const char *message);
  void fail(const char *code, const char *message);
  bool poll();
  bool process(const ImuSample *samples, uint16_t count);
  static void taskEntry(void *context);
};
