#include "sensor_service.h"
#include "sample_timing.h"

namespace {
class Lock {
  SemaphoreHandle_t mutex_;

public:
  explicit Lock(SemaphoreHandle_t mutex) : mutex_(mutex) {
    xSemaphoreTake(mutex_, portMAX_DELAY);
  }
  ~Lock() {
    xSemaphoreGive(mutex_);
  }
};
// Generous: configure() itself waits 80 ms for the sensor to settle.
constexpr TickType_t RequestTimeout = pdMS_TO_TICKS(1000);
constexpr TickType_t PollInterval = pdMS_TO_TICKS(20);
} // namespace

bool SensorService::begin() {
  mutex_ = xSemaphoreCreateMutex();
  done_ = xSemaphoreCreateBinary();
  events_ = xQueueCreate(8, sizeof(SensorEvent));
  if (!mutex_ || !done_ || !events_)
    return false;
  if (!imu_.begin())
    return false;
  // Decide once, on the real part, whether FIFO burst reads are safe. An
  // inconclusive probe keeps the slower word-by-word reads.
  const bool configured = imu_.configure(104, 250);
  if (configured)
    imu_.probeBurst();
  imu_.powerDown();
  if (!configured)
    return false;
  data_.burstFifo = imu_.burst;
  if (xTaskCreate(taskEntry, "imu", TaskStackBytes, this, 2, &task_) != pdPASS) {
    task_ = nullptr;
    return false;
  }
  data_.ready = true;
  return true;
}

bool SensorService::submit(const Request &request) {
  if (!task_)
    return false;
  request_ = request;
  xSemaphoreTake(done_, 0); // discard a completion left by a timed-out request
  xTaskNotify(task_, CommandBit, eSetBits);
  if (xSemaphoreTake(done_, RequestTimeout) != pdTRUE)
    return false;
  return requestResult_;
}
bool SensorService::startPreview(const Settings &settings) {
  Request r;
  r.command = Command::Start;
  r.mode = SensorMode::Preview;
  r.settings = settings;
  return submit(r);
}
bool SensorService::startAcquisition(const Settings &settings) {
  Request r;
  r.command = Command::Start;
  r.mode = SensorMode::Acquisition;
  r.settings = settings;
  return submit(r);
}
bool SensorService::startCalibration(CalibrationKind kind, const Settings &settings) {
  Request r;
  r.command = Command::Start;
  r.mode = SensorMode::Calibration;
  r.kind = kind;
  r.settings = settings;
  return submit(r);
}
bool SensorService::captureFace() {
  Request r;
  r.command = Command::CaptureFace;
  return submit(r);
}
void SensorService::stop() {
  Request r;
  r.command = Command::Stop;
  submit(r);
}

// ---- sensor task side ----

void SensorService::handleRequest() {
  const Request r = request_;
  bool ok = false;
  switch (r.command) {
  case Command::Start:
    if (r.mode == SensorMode::Acquisition) {
      Lock lock(mutex_);
      ring_.reset();
      data_.captured = data_.saturated = 0;
    } else if (r.mode == SensorMode::Calibration) {
      Lock lock(mutex_);
      calibration_.begin(r.kind, r.settings, r.settings.sampleRate);
      calibrationKnown_ = true;
    }
    ok = configure(r.settings, r.mode);
    break;
  case Command::CaptureFace: {
    bool waiting;
    {
      Lock lock(mutex_);
      waiting = mode_ == SensorMode::Calibration && calibration_.waiting;
    }
    // Restart the FIFO so the window holds only samples taken on the new face.
    ok = waiting && configure(settings_, SensorMode::Calibration);
    if (ok) {
      Lock lock(mutex_);
      calibration_.resetWindow();
      calibration_.waiting = false;
    }
    break;
  }
  case Command::Stop:
    powerDown();
    ok = true;
    break;
  case Command::None:
    break;
  }
  // A new generation makes every event still queued from before stale.
  // CaptureFace continues the same calibration and keeps its generation.
  if (r.command != Command::CaptureFace)
    generation_++;
  {
    Lock lock(mutex_);
    data_.generation = generation_;
  }
  requestResult_ = ok;
  xSemaphoreGive(done_);
}
bool SensorService::configure(const Settings &settings, SensorMode mode) {
  mode_ = SensorMode::Off;
  {
    Lock lock(mutex_);
    data_.mode = SensorMode::Off;
    data_.hasReading = false;
  }
  if (!imu_.configure(settings.sampleRate, settings.gyroRangeDps)) {
    imu_.powerDown();
    return false;
  }
  settings_ = settings;
  rate_.reset(micros());
  framesRead_ = 0;
  const uint32_t now = millis();
  lastServiceAt_ = lastSampleAt_ = now;
  mode_ = mode;
  Lock lock(mutex_);
  data_.lastSampleAt = now;
  data_.maxServiceGapMs = 0;
  data_.measuredRateHz = 0;
  data_.mode = mode;
  return true;
}
void SensorService::powerDown() {
  mode_ = SensorMode::Off;
  imu_.powerDown();
  Lock lock(mutex_);
  data_.mode = SensorMode::Off;
}
void SensorService::emit(SensorEventType type, const char *code, const char *message) {
  const SensorEvent event{type, generation_, code, message};
  if (xQueueSend(events_, &event, 0) != pdTRUE) {
    Lock lock(mutex_);
    data_.droppedEvents++;
  }
}
void SensorService::fail(const char *code, const char *message) {
  powerDown();
  emit(SensorEventType::Fault, code, message);
}
// Returns true when frames are still pending in the sensor FIFO.
bool SensorService::poll() {
  if (mode_ == SensorMode::Off)
    return false;
  const uint32_t now = millis();
  const uint32_t gap = now - lastServiceAt_;
  lastServiceAt_ = now;
  uint16_t count = 0;
  bool overflow = false;
  const uint32_t statusAt = micros();
  if (!imu_.available(count, overflow)) {
    fail("imu_io", "Sensor communication or FIFO alignment failure");
    return false;
  }
  if (overflow) {
    fail("fifo_overflow", "Sensor FIFO overflowed: samples were lost");
    return false;
  }
  if (sampleTimedOut(now, lastSampleAt_, count)) {
    fail("sample_timeout", "Sensor stopped producing samples");
    return false;
  }
  // Frames produced by statusAt: those already read plus those waiting.
  rate_.add(statusAt, framesRead_ + count);
  {
    Lock lock(mutex_);
    data_.maxServiceGapMs = std::max(data_.maxServiceGapMs, gap);
    data_.measuredRateHz = rate_.rateHz();
  }
  uint16_t remaining = std::min(count, MaxFramesPerPoll);
  ImuSample frames[Imu::MaxBurstFrames];
  while (remaining && mode_ != SensorMode::Off) {
    const uint8_t n = std::min<uint16_t>(remaining, imu_.burst ? Imu::MaxBurstFrames : 1);
    if (!imu_.readFrames(frames, n)) {
      fail("imu_io", "Sensor read failed");
      return false;
    }
    lastSampleAt_ = millis();
    framesRead_ += n;
    remaining -= n;
    if (!process(frames, n))
      return false;
  }
  return count > MaxFramesPerPoll;
}
// Applies decoded frames to shared state. Returns false once the operation ended.
bool SensorService::process(const ImuSample *samples, uint16_t count) {
  const char *failCode = nullptr, *failMessage = nullptr;
  bool warning = false, complete = false;
  {
    Lock lock(mutex_);
    data_.latest = samples[count - 1];
    data_.hasReading = true;
    data_.lastSampleAt = lastSampleAt_;
    for (uint16_t i = 0; i < count && !failCode; i++) {
      const ImuSample &s = samples[i];
      if (mode_ == SensorMode::Acquisition) {
        float value = 0;
        for (int axis = 0; axis < 3; axis++)
          value += (s.gyro[axis] - settings_.gyroBias[axis]) * settings_.vertical[axis];
        if (!ring_.push(value)) {
          failCode = "sample_buffer_overflow";
          failMessage = "Device buffer full: the connection is too slow for this sample rate";
          break;
        }
        data_.captured++;
        if (s.saturated)
          data_.saturated++;
      } else if (mode_ == SensorMode::Calibration && !calibration_.waiting) {
        if (s.saturated) {
          failCode = "sensor_saturation";
          failMessage = "Sensor saturated: keep the sensor still and retry";
          break;
        }
        calibration_.add(s);
        if (calibration_.n < calibration_.target)
          continue;
        const char *failure = calibration_.finishWindow();
        if (*failure) {
          if (calibration_.kind == CalibrationKind::SixFace && calibration_.face < 6) {
            calibration_.waiting = true;
            calibration_.resetWindow();
            failMessage = failure;
            warning = true;
          } else {
            failCode = "calibration_rejected";
            failMessage = failure;
          }
        } else
          complete = calibration_.complete();
        // Frames after a finished window belong to no window: drop them.
        break;
      }
    }
  }
  if (failCode) {
    fail(failCode, failMessage);
    return false;
  }
  if (warning)
    emit(SensorEventType::CalibrationWarning, "calibration_motion", failMessage);
  if (complete) {
    powerDown();
    emit(SensorEventType::CalibrationComplete, "calibration_complete", "Calibration complete");
    return false;
  }
  return true;
}
void SensorService::taskEntry(void *context) {
  auto &service = *static_cast<SensorService *>(context);
  bool pending = false;
  for (;;) {
    uint32_t bits = 0;
    const TickType_t wait = pending                            ? 0
                            : service.mode_ == SensorMode::Off ? portMAX_DELAY
                                                               : PollInterval;
    xTaskNotifyWait(0, UINT32_MAX, &bits, wait);
    if (bits & CommandBit)
      service.handleRequest();
    pending = service.poll();
  }
}

// ---- caller side (loop task) ----

bool SensorService::nextEvent(SensorEvent &event) {
  return events_ && xQueueReceive(events_, &event, 0) == pdTRUE;
}
SensorStatus SensorService::status(bool includeStack) {
  if (!mutex_)
    return {};
  SensorStatus result;
  {
    Lock lock(mutex_);
    result = data_;
    result.buffered = ring_.size();
    result.bufferHighWater = ring_.highWater();
  }
  if (includeStack && task_)
    result.taskStackFreeBytes = uxTaskGetStackHighWaterMark(task_);
  return result;
}
size_t SensorService::buffered() {
  if (!mutex_)
    return 0;
  Lock lock(mutex_);
  return ring_.size();
}
CalibrationProgress SensorService::calibrationProgress() {
  CalibrationProgress p;
  if (!mutex_)
    return p;
  Lock lock(mutex_);
  if (!calibrationKnown_)
    return p;
  p.kind = calibration_.kind;
  p.face = calibration_.face;
  p.waiting = calibration_.waiting;
  p.collected = calibration_.waiting ? 0 : calibration_.n;
  p.target = calibration_.target;
  p.fraction = calibration_.windowFraction();
  p.overallFraction = calibration_.overallFraction();
  p.remainingS = calibration_.remainingSeconds(calibration_.rateHz);
  return p;
}
Settings SensorService::calibrationCandidate() {
  if (!mutex_)
    return {};
  Lock lock(mutex_);
  return calibration_.candidate;
}
size_t SensorService::peek(float *values, size_t limit) {
  if (!mutex_)
    return 0;
  Lock lock(mutex_);
  return ring_.peek(values, limit);
}
bool SensorService::consume(size_t count) {
  if (!mutex_)
    return false;
  Lock lock(mutex_);
  return ring_.consume(count);
}
void IRAM_ATTR SensorService::notifyFromISR() {
  if (!task_)
    return;
  BaseType_t woken = pdFALSE;
  xTaskNotifyFromISR(task_, FifoBit, eSetBits, &woken);
  if (woken)
    portYIELD_FROM_ISR();
}
