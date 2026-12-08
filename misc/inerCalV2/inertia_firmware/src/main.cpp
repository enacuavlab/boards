#include "config.h"
#include "power.h"
#include "sample_batch.h"
#include "sensor_service.h"
#include "settings.h"
#include "transport.h"
#include <Arduino.h>
#include <ArduinoJson.h>
#include <driver/gpio.h>
#include <esp_sleep.h>

Storage storage;
SensorService sensors;
Transport network;
enum class State { Idle, Calibrating, Acquiring, Sleeping };
State state = State::Idle;
// Acquisition stop: the producer is frozen first, then the loop flushes the
// ring before acquisition_stopped. "stopping" is the flushing phase.
struct StopState {
  bool active = false;
  String reason, message;
  uint32_t requestedAt = 0;
} stopping;
const char *stateName() {
  return state == State::Idle          ? "idle"
         : state == State::Calibrating ? "calibrating"
         : state == State::Acquiring   ? (stopping.active ? "stopping" : "acquiring")
                                       : "sleeping";
}
int owner = -1;
String apName, acquisitionId, sleepReason, lastAlert;
uint32_t lastActivity = 0, acquisitionStart = 0, calibrationStart = 0, staStart = 0, lastStatus = 0,
         lastBattery = 0;
uint32_t sequence = 0, sentSamples = 0, lastBatchAt = 0, acquisitionGeneration = 0;
uint32_t sleepRequestedAt = 0, pendingSTA = 0;
// Upper bound for flushing after Stop; ~3 s are needed for a full ring.
constexpr uint32_t StopFlushTimeoutMs = 8000;
void publishImuReading(bool force = false);
BatteryMonitor battery;
bool networkQuiesced = false;
uint32_t lastPreviewAttempt = 0, lastImuPublish = 0, lastCalibrationProgress = 0;
void IRAM_ATTR onFifo() {
  sensors.notifyFromISR();
}
void activity() {
  lastActivity = millis();
}
bool sendDocument(int client, JsonDocument &doc) {
  doc["protocolVersion"] = 1;
  if (doc.overflowed()) {
    String failure = "{\"type\":\"error\",\"protocolVersion\":1,\"code\":\"serialization_"
                     "overflow\",\"message\":\"Device message buffer exceeded\"}";
    network.send(client, failure);
    return false;
  }
  String out;
  serializeJson(doc, out);
  return network.send(client, out);
}
void error(int client, const char *code, const String &message) {
  StaticJsonDocument<384> d;
  d["type"] = "error";
  d["protocolVersion"] = 1;
  d["code"] = code;
  d["message"] = message;
  sendDocument(client, d);
}
void addCalibration(JsonObject c) {
  const auto &s = storage.settings;
  c["gyroValid"] = s.gyroValid;
  c["accelValid"] = s.accelValid;
  c["verticalValid"] = s.verticalValid;
  c["calibratedAt"] = s.calibratedAt;
  JsonArray g = c.createNestedArray("gyroBiasRadS"), o = c.createNestedArray("accelOffsetMps2"),
            a = c.createNestedArray("accelScale"), z = c.createNestedArray("vertical");
  for (int i = 0; i < 3; i++) {
    g.add(s.gyroBias[i]);
    o.add(s.accelOffset[i]);
    a.add(s.accelScale[i]);
    z.add(s.vertical[i]);
  }
}
void status(int client = -1) {
  DynamicJsonDocument d(2048);
  d["type"] = "device_status";
  d["protocolVersion"] = 1;
  d["firmwareVersion"] = Config::FirmwareVersion;
  d["state"] = stateName();
  const auto sensor = sensors.status(true);
  d["imuReady"] = sensor.ready;
  d["fifoBurstRead"] = sensor.burstFifo;
  d["uptimeMs"] = millis();
  d["freeHeapBytes"] = ESP.getFreeHeap();
  d["loopStackFreeBytes"] = uxTaskGetStackHighWaterMark(nullptr);
  d["sensorStackFreeBytes"] = sensor.taskStackFreeBytes;
  d["maxSensorServiceGapMs"] = sensor.maxServiceGapMs;
  if (sensor.measuredRateHz > 0)
    d["measuredRateHz"] = sensor.measuredRateHz;
  d["sampleBufferCapacity"] = SensorService::BufferCapacity;
  d["sampleBufferUsed"] = sensor.buffered;
  d["sampleBufferHighWater"] = sensor.bufferHighWater;
  if (sensor.droppedEvents)
    d["sensorEventsDropped"] = sensor.droppedEvents;
  if (sensor.hasReading)
    d["lastSampleAgeMs"] = uint32_t(millis() - sensor.lastSampleAt);
  d["clients"] = network.clientCount();
  d["networkMode"] = network.isAP() ? "AP" : "STA";
  d["ssid"] = network.isAP() ? apName : storage.ssid;
  d["connected"] = network.connected();
  d["ip"] = network.ip();
  d["batteryV"] = battery.voltage;
  d["batteryLow"] = battery.low;
  // Piecewise LiPo rest-voltage estimate, indicative under load/while charging.
  const float volts[] = {3.0f, 3.4f, 3.6f, 3.7f, 3.8f, 3.9f, 4.0f, 4.1f, 4.2f};
  const int pct[] = {0, 5, 10, 20, 40, 60, 75, 90, 100};
  float percent = 100;
  if (battery.voltage <= volts[0])
    percent = 0;
  else
    for (int i = 1; i < 9; i++)
      if (battery.voltage < volts[i]) {
        percent = pct[i - 1] + (pct[i] - pct[i - 1]) * (battery.voltage - volts[i - 1]) /
                                   (volts[i] - volts[i - 1]);
        break;
      }
  d["batteryPercent"] = percent;
  d["batteryDividerRatio"] = storage.settings.batteryDividerRatio;
  d["sampleRateHz"] = storage.settings.sampleRate;
  d["gyroRangeDps"] = storage.settings.gyroRangeDps;
  d["alert"] = lastAlert;
  addCalibration(d.createNestedObject("calibration"));
  sendDocument(client, d);
}
namespace {
bool appendf(char *buffer, size_t capacity, size_t &length, const char *format, ...) {
  va_list args;
  va_start(args, format);
  const int n = vsnprintf(buffer + length, capacity - length, format, args);
  va_end(args);
  if (n < 0 || size_t(n) >= capacity - length)
    return false;
  length += n;
  return true;
}
} // namespace
// Hot path: up to 128 floats written by hand (no JSON document) into a static
// buffer with WebSocket header room, so each batch is a single TCP write.
float batchValues[SampleBatch::MaxSamples];
uint8_t batchFrame[WEBSOCKETS_MAX_HEADER_SIZE + 2400];
// Sends one batch from the ring. Samples are released only after a
// successful send. Returns false on a transport failure.
bool sendSampleBatch() {
  const size_t count = sensors.peek(batchValues, SampleBatch::MaxSamples);
  if (!count)
    return true;
  const auto sensor = sensors.status();
  const uint32_t generation = acquisitionGeneration;
  char *out = reinterpret_cast<char *>(batchFrame) + WEBSOCKETS_MAX_HEADER_SIZE;
  const size_t capacity = sizeof(batchFrame) - WEBSOCKETS_MAX_HEADER_SIZE;
  size_t length = 0;
  // bufferedSamples: device backlog left after this batch (delivery lag).
  bool ok =
      appendf(out, capacity, length,
              "{\"type\":\"samples\",\"protocolVersion\":1,\"acquisitionId\":\"%s\","
              "\"sequence\":%lu,\"firstIndex\":%lu,\"saturatedSamples\":%lu,"
              "\"bufferedSamples\":%lu,\"omega\":[",
              acquisitionId.c_str(), static_cast<unsigned long>(sequence),
              static_cast<unsigned long>(sentSamples), static_cast<unsigned long>(sensor.saturated),
              static_cast<unsigned long>(sensor.buffered - count));
  for (size_t i = 0; ok && i < count; i++)
    ok = std::isfinite(batchValues[i]) &&
         appendf(out, capacity, length, i ? ",%.7g" : "%.7g", double(batchValues[i]));
  ok = ok && appendf(out, capacity, length, "]");
  if (ok && sensor.measuredRateHz > 0)
    ok = appendf(out, capacity, length, ",\"measuredRateHz\":%.4f", double(sensor.measuredRateHz));
  ok = ok && appendf(out, capacity, length, "}");
  if (!ok) {
    error(owner, "serialization_overflow", "Sample batch could not be encoded");
    return false;
  }
  if (!network.sendFramed(uint8_t(owner), batchFrame, length))
    return false;
  // A disconnect callback may have ended this acquisition during the send.
  if (state != State::Acquiring || generation != acquisitionGeneration)
    return true;
  sensors.consume(count);
  sentSamples += count;
  sequence++;
  lastBatchAt = millis();
  return true;
}
void finishAcquisition() {
  if (state != State::Acquiring || !stopping.active)
    return;
  const auto sensor = sensors.status();
  const uint32_t unsent = sensor.buffered;
  StaticJsonDocument<768> d;
  d["type"] = "acquisition_stopped";
  d["acquisitionId"] = acquisitionId;
  d["reason"] = stopping.reason;
  if (stopping.message.length())
    d["message"] = stopping.message;
  d["capturedSamples"] = sensor.captured;
  d["emittedSamples"] = sentSamples;
  d["unsentSamples"] = unsent;
  d["saturatedSamples"] = sensor.saturated;
  d["incomplete"] = stopping.reason != "manual" || unsent;
  d["durationS"] = float(sensor.captured) / storage.settings.sampleRate;
  // Sensor ODR against the ESP32 crystal; nominal sampleRateHz is the time base.
  if (sensor.measuredRateHz > 0)
    d["measuredRateHz"] = sensor.measuredRateHz;
  d["maxSensorServiceGapMs"] = sensor.maxServiceGapMs;
  d["sampleBufferCapacity"] = SensorService::BufferCapacity;
  d["sampleBufferHighWater"] = sensor.bufferHighWater;
  if (sensor.hasReading)
    d["lastSampleAgeMs"] = uint32_t(millis() - sensor.lastSampleAt);
  state = State::Idle;
  stopping.active = false;
  owner = -1;
  sendDocument(-1, d);
  status();
}
// Freezes the producer, so the stop has a finite end, then announces the
// flush. Network callbacks may call this; it never sends sample batches.
void beginStop(const String &reason, const String &message = "") {
  if (state != State::Acquiring || stopping.active)
    return;
  stopping.active = true;
  stopping.reason = reason;
  stopping.message = message;
  stopping.requestedAt = millis();
  sensors.stop();
  // A sensor fault raised just before this stop decides the outcome: the
  // recording really is incomplete even if the user pressed Stop.
  SensorEvent event;
  while (sensors.nextEvent(event))
    if (event.type == SensorEventType::Fault && event.generation == acquisitionGeneration) {
      stopping.reason = event.code;
      stopping.message = event.message;
      lastAlert = event.message;
    }
  StaticJsonDocument<256> d;
  d["type"] = "acquisition_stopping";
  d["acquisitionId"] = acquisitionId;
  d["reason"] = stopping.reason;
  d["pendingSamples"] = uint32_t(sensors.buffered());
  sendDocument(owner, d);
}
// Ends immediately: the owner is gone or unreachable, nothing can be flushed.
void abortAcquisition(const String &reason, const String &message) {
  beginStop(reason, message);
  if (state != State::Acquiring)
    return;
  if (stopping.reason == "manual" || stopping.reason == "stop_flush_timeout") {
    stopping.reason = reason;
    stopping.message = message;
  }
  finishAcquisition();
}
// For callers outside network callbacks that cannot wait for the loop
// (sleep, WiFi reset): flush within a bounded time, then finish.
void stopAcquisitionNow(const String &reason, const String &message) {
  beginStop(reason, message);
  while (state == State::Acquiring && sensors.buffered() &&
         millis() - stopping.requestedAt < 1000) {
    if (!sendSampleBatch()) {
      abortAcquisition("transport_failed", "Network send failed while flushing samples");
      return;
    }
  }
  finishAcquisition();
}
// Loop-side streaming and stop flushing.
void serviceAcquisition() {
  if (state != State::Acquiring)
    return;
  const uint32_t now = millis();
  const size_t buffered = sensors.buffered();
  if (stopping.active && !buffered) {
    finishAcquisition();
    return;
  }
  if (stopping.active && now - stopping.requestedAt >= StopFlushTimeoutMs) {
    if (stopping.reason == "manual") {
      stopping.reason = "stop_flush_timeout";
      stopping.message = "Network too slow: the last samples could not be delivered";
    }
    finishAcquisition();
    return;
  }
  if (!SampleBatch::due(now, lastBatchAt, buffered, stopping.active))
    return;
  if (!sendSampleBatch())
    abortAcquisition("transport_failed", "Network send failed: samples could not be delivered");
}
void calibrationResult(bool ok, const String &message, bool cancelled = false) {
  sensors.stop();
  StaticJsonDocument<512> d;
  d["type"] = "calibration_result";
  d["kind"] = calibrationName(sensors.calibrationProgress().kind);
  d["success"] = ok;
  d["cancelled"] = cancelled;
  d["message"] = message;
  sendDocument(-1, d);
  state = State::Idle;
  owner = -1;
  status();
}
void progress() {
  StaticJsonDocument<512> d;
  d["type"] = "calibration_progress";
  const auto p = sensors.calibrationProgress();
  d["kind"] = calibrationName(p.kind);
  d["face"] = p.face;
  d["waitingForFace"] = p.waiting;
  d["fraction"] = p.fraction;
  d["overallFraction"] = p.overallFraction;
  d["collectedSamples"] = p.collected;
  d["targetSamples"] = p.target;
  d["remainingS"] = p.remainingS;
  if (p.kind == CalibrationKind::Vertical)
    d["message"] = "Averaging residual pendulum motion";
  lastCalibrationProgress = millis();
  sendDocument(owner, d);
}
void requestSleep(const String &reason) {
  if (state == State::Sleeping)
    return;
  stopAcquisitionNow(reason, "Device going to sleep (" + reason + ")");
  if (state == State::Calibrating)
    calibrationResult(false, "Interrupted: " + reason);
  state = State::Sleeping;
  sensors.stop();
  sleepReason = reason;
  sleepRequestedAt = millis();
  StaticJsonDocument<256> d;
  d["type"] = "sleeping";
  d["reason"] = reason;
  sendDocument(-1, d);
  setLed1(false);
  setLed2(false);
}
void enterSleep() {
  sensors.stop();
  setLed1(false);
  setLed2(false);
  gpio_hold_en(gpio_num_t(Config::Led1));
  gpio_hold_en(gpio_num_t(Config::Led2));
  gpio_deep_sleep_hold_en();
  esp_deep_sleep_enable_gpio_wakeup(1ULL << Config::Wake, Config::ButtonPressed == LOW
                                                              ? ESP_GPIO_WAKEUP_GPIO_LOW
                                                              : ESP_GPIO_WAKEUP_GPIO_HIGH);
  esp_deep_sleep_start();
}
struct Button {
  int pin;
  bool raw = false, pressed = false, armed = false, fired = false;
  uint32_t changed = 0, downAt = 0;
  explicit Button(int p) : pin(p) {}
  void begin(bool requireRelease = false) {
    pinMode(pin, Config::ButtonPressed == LOW ? INPUT_PULLUP : INPUT_PULLDOWN);
    raw = pressed = digitalRead(pin) == Config::ButtonPressed;
    armed = !pressed || !requireRelease;
    changed = downAt = millis();
  }
  bool update() {
    bool r = digitalRead(pin) == Config::ButtonPressed;
    uint32_t now = millis();
    if (r != raw) {
      raw = r;
      changed = now;
    }
    if (now - changed >= Config::DebounceMs && pressed != raw) {
      pressed = raw;
      activity();
      if (!pressed) {
        armed = true;
        fired = false;
      } else
        downAt = now;
    }
    if (armed && pressed && !fired && now - downAt >= Config::LongPressMs) {
      fired = true;
      return true;
    }
    return false;
  }
} wake(Config::Wake), configButton(Config::Button);
void startAP() {
  network.startAP(apName);
}
void beginSTA() {
  network.startSTA(storage.ssid, storage.password);
  staStart = millis();
}
void onMessage(uint8_t client, uint8_t *payload, size_t length) {
  if (length > 1536) {
    error(client, "message_too_large", "Maximum command size is 1536 bytes");
    return;
  }
  // Called inside the WebSocket receive stack. Keep JSON storage on the heap,
  // including metadata for other branches: GCC reserves stack locals up front.
  DynamicJsonDocument d(2048);
  if (d.capacity() == 0) {
    error(client, "out_of_memory", "Cannot allocate command buffer");
    return;
  }
  if (deserializeJson(d, payload, length)) {
    error(client, "invalid_json", "Invalid JSON command");
    return;
  }
  String type = d["type"] | "";
  if (type == "get_status") {
    status(client);
    if (state != State::Sleeping)
      publishImuReading(true);
    return;
  }
  if (type == "user_activity") {
    activity();
    return;
  }
  if (state == State::Sleeping) {
    error(client, "sleeping", "Device is entering sleep");
    return;
  }
  activity();
  if (type == "stop_acquisition") {
    if (state != State::Acquiring || owner != client) {
      error(client, "not_owner", "No acquisition owned by this connection");
      return;
    }
    // The loop flushes buffered samples, then sends acquisition_stopped.
    beginStop("manual");
    return;
  }
  if (type == "cancel_calibration") {
    if (state == State::Calibrating && owner == client)
      calibrationResult(false, "Calibration cancelled. Previous calibration kept.", true);
    else
      error(client, "not_owner", "No calibration owned by this connection");
    return;
  }
  if (type == "calibration_face") {
    if (state != State::Calibrating || owner != client || !sensors.calibrationProgress().waiting) {
      error(client, "invalid_state", "No face awaiting capture");
      return;
    }
    if (!sensors.captureFace()) {
      calibrationResult(false, "IMU communication failed");
      return;
    }
    progress();
    return;
  }
  if (state != State::Idle || pendingSTA) {
    error(client, "busy", "Stop the current operation first");
    return;
  }
  if (type == "start_acquisition" || type == "start_calibration") {
    if (!sensors.status().ready) {
      error(client, "imu_missing", "LSM6DSL not detected");
      return;
    }
    if (type == "start_acquisition" &&
        (!storage.settings.gyroValid || !storage.settings.verticalValid)) {
      error(client, "calibration_required", "Calibrate gyro and vertical axis before acquiring");
      return;
    }
    bool configured = false;
    if (type == "start_calibration") {
      String kind = d["kind"] | "";
      if (kind != "quick" && kind != "six_face" && kind != "vertical") {
        error(client, "invalid_calibration", "Unknown calibration");
        return;
      }
      Settings candidate = storage.settings;
      String date = d["calibratedAt"] | "";
      if (date.length() == 24 && date.endsWith("Z"))
        date.toCharArray(candidate.calibratedAt, sizeof(candidate.calibratedAt));
      configured = sensors.startCalibration(kind == "quick"      ? CalibrationKind::Quick
                                            : kind == "six_face" ? CalibrationKind::SixFace
                                                                 : CalibrationKind::Vertical,
                                            candidate);
      if (configured) {
        state = State::Calibrating;
        owner = client;
        calibrationStart = millis();
      }
    } else
      configured = sensors.startAcquisition(storage.settings);
    if (!configured) {
      sensors.stop();
      state = State::Idle;
      owner = -1;
      lastAlert = "Cannot configure the IMU";
      error(client, "imu_io", "Cannot configure the IMU: check the sensor connection");
      return;
    }
    if (type == "start_acquisition") {
      state = State::Acquiring;
      stopping.active = false;
      owner = client;
      acquisitionStart = lastBatchAt = millis();
      acquisitionGeneration = sensors.generation();
      sequence = sentSamples = 0;
      acquisitionId = String(uint32_t(esp_random()), HEX) + "-" + String(millis());
      DynamicJsonDocument out(2048);
      out["type"] = "acquisition_started";
      out["protocolVersion"] = 1;
      out["firmwareVersion"] = Config::FirmwareVersion;
      out["acquisitionId"] = acquisitionId;
      out["sampleRateHz"] = storage.settings.sampleRate;
      out["gyroRangeDps"] = storage.settings.gyroRangeDps;
      out["timeBase"] = "t=index/sampleRateHz; sensor ODR, nominal clock";
      out["sampleBufferCapacity"] = SensorService::BufferCapacity;
      out["units"]["time"] = "s";
      out["units"]["omega"] = "rad/s";
      out["calibrationMode"] = storage.settings.accelValid ? "six_face+vertical" : "quick+vertical";
      addCalibration(out.createNestedObject("calibration"));
      sendDocument(client, out);
    } else
      progress();
    status();
    return;
  }
  if (type == "save_settings") {
    if (!d["sampleRateHz"].is<int>() || !d["gyroRangeDps"].is<int>() ||
        !d["batteryDividerRatio"].is<float>()) {
      error(client, "invalid_settings", "Missing numeric settings");
      return;
    }
    int rate = d["sampleRateHz"], range = d["gyroRangeDps"];
    float divider = d["batteryDividerRatio"];
    if ((rate != 52 && rate != 104 && rate != 208) ||
        (range != 250 && range != 500 && range != 1000 && range != 2000) ||
        !std::isfinite(divider) || divider < 1 || divider > 10) {
      error(client, "invalid_settings",
            "Rates: 52/104/208 Hz, ranges: 250/500/1000/2000 dps, divider: 1–10");
      return;
    }
    auto s = storage.settings;
    s.sampleRate = rate;
    s.gyroRangeDps = range;
    s.batteryDividerRatio = divider;
    if (!storage.save(s))
      error(client, "storage_failed", "Cannot persist settings");
    else {
      battery.reset();
      sensors.stop(); // the preview restarts with the new rate and range
    }
    status();
    return;
  }
  if (type == "save_wifi") {
    String ssid = d["ssid"] | "", pass = d["password"] | "";
    if (ssid.length() < 1 || ssid.length() > 32 || pass.length() < 8 || pass.length() > 63) {
      error(client, "invalid_wifi", "SSID must be 1–32 bytes; WPA2 passphrase 8–63 bytes");
      return;
    }
    if (!storage.saveWifi(ssid, pass)) {
      error(client, "storage_failed", "Cannot persist WiFi credentials");
      return;
    }
    StaticJsonDocument<128> out;
    out["type"] = "wifi_saved";
    sendDocument(client, out);
    pendingSTA = millis();
    return;
  }
  error(client, "unknown_command", "Unknown command");
}
void readBattery() {
  uint32_t mv[9];
  for (auto &v : mv)
    v = analogReadMilliVolts(Config::Battery);
  for (int i = 0; i < 9; i++)
    for (int j = i + 1; j < 9; j++)
      if (mv[j] < mv[i]) {
        auto t = mv[i];
        mv[i] = mv[j];
        mv[j] = t;
      }
  float v = 0;
  for (int i = 2; i < 7; i++)
    v += mv[i] / 5000.f * storage.settings.batteryDividerRatio;
  if (battery.update(v, millis(), Config::CriticalConfirmMs))
    requestSleep("battery_critical");
  if (state != State::Sleeping)
    setLed1(battery.low);
}
void previewFailed(const String &reason) {
  sensors.stop();
  lastPreviewAttempt = millis();
  StaticJsonDocument<256> d;
  d["type"] = "imu_reading";
  d["valid"] = false;
  d["reason"] = reason;
  sendDocument(-1, d);
}
void serviceImuPreview() {
  if (state != State::Idle)
    return;
  const auto sensor = sensors.status();
  if (!sensor.ready || !network.clientCount()) {
    if (sensor.mode == SensorMode::Preview)
      sensors.stop();
    return;
  }
  if (sensor.mode == SensorMode::Off && millis() - lastPreviewAttempt >= 1000) {
    lastPreviewAttempt = millis();
    if (!sensors.startPreview(storage.settings))
      previewFailed("Cannot read the IMU — retrying");
  }
}
void publishImuReading(bool force) {
  const uint32_t now = millis();
  // 5 Hz live values; 1 Hz while acquiring, to leave airtime to the samples.
  const uint32_t interval = state == State::Acquiring ? 1000 : 200;
  if ((!force && now - lastImuPublish < interval) || !network.clientCount())
    return;
  const auto sensor = sensors.status();
  if (!sensor.hasReading || uint32_t(now - sensor.lastSampleAt) >= 1000)
    return;
  lastImuPublish = now;
  const auto &sample = sensor.latest;
  StaticJsonDocument<512> d;
  d["type"] = "imu_reading";
  d["valid"] = true;
  d["saturated"] = sample.saturated;
  d["sampleAgeMs"] = uint32_t(now - sensor.lastSampleAt);
  auto gyro = d.createNestedArray("gyroRadS");
  auto accel = d.createNestedArray("accelMps2");
  const auto &settings = storage.settings;
  float gyroVertical = 0, accelVertical = 0;
  for (int i = 0; i < 3; i++) {
    const float g = sample.gyro[i] - settings.gyroBias[i];
    const float a = (sample.accel[i] - settings.accelOffset[i]) * settings.accelScale[i];
    gyro.add(g);
    accel.add(a);
    gyroVertical += g * settings.vertical[i];
    accelVertical += a * settings.vertical[i];
  }
  if (settings.verticalValid) {
    d["gyroVerticalRadS"] = gyroVertical;
    d["accelVerticalMps2"] = accelVertical;
  }
  sendDocument(-1, d);
}
// Applies sensor task events to the operation that is still current.
void handleSensorEvents() {
  SensorEvent event;
  while (sensors.nextEvent(event)) {
    if (event.generation != sensors.generation())
      continue; // from an operation that has already ended
    if (event.type == SensorEventType::Fault) {
      const auto sensor = sensors.status();
      lastAlert = event.message;
      Serial.printf("IMU fault %s (%s): buffered=%lu, maxServiceGapMs=%lu\n", event.code,
                    event.message, static_cast<unsigned long>(sensor.buffered),
                    static_cast<unsigned long>(sensor.maxServiceGapMs));
      if (state == State::Acquiring)
        beginStop(event.code, event.message);
      else if (state == State::Calibrating)
        calibrationResult(false, event.message);
      else
        previewFailed(event.message);
      return;
    }
    if (state != State::Calibrating)
      continue;
    if (event.type == SensorEventType::CalibrationComplete) {
      const bool ok = storage.save(sensors.calibrationCandidate());
      calibrationResult(ok, ok ? "Calibration saved" : "Failed to save calibration");
      return;
    }
    if (event.type == SensorEventType::CalibrationWarning) {
      error(owner, event.code, event.message);
      progress();
    }
  }
}
void sensorLoop() {
  handleSensorEvents();
  publishImuReading();
  if (state == State::Calibrating && millis() - lastCalibrationProgress >= 250)
    progress();
}
void setup() {
  // Latch high before enabling output, then release deep-sleep holds.
  digitalWrite(Config::Led1, Config::LED_OFF);
  digitalWrite(Config::Led2, Config::LED_OFF);
  pinMode(Config::Led1, OUTPUT);
  pinMode(Config::Led2, OUTPUT);
  gpio_deep_sleep_hold_dis();
  gpio_hold_dis(gpio_num_t(Config::Led1));
  gpio_hold_dis(gpio_num_t(Config::Led2));
  setLed1(false);
  setLed2(false);
  Serial.begin(115200);
  Serial.printf("Inertia Meter %s\n", Config::FirmwareVersion);
  wake.begin(true);
  configButton.begin();
  storage.begin();
  pinMode(Config::Battery, INPUT);
  analogReadResolution(12);
  analogSetPinAttenuation(Config::Battery, ADC_11db);
  if (sensors.begin())
    Serial.printf("IMU ready, FIFO %s reads\n", sensors.status().burstFifo ? "burst" : "word");
  else {
    lastAlert = "IMU not detected";
    Serial.println("IMU / sensor task initialization failed");
  }
  pinMode(Config::ImuInterrupt, INPUT);
  attachInterrupt(digitalPinToInterrupt(Config::ImuInterrupt), onFifo, RISING);
  uint64_t mac = ESP.getEfuseMac();
  char suffix[7];
  snprintf(suffix, sizeof(suffix), "%06X", unsigned(mac & 0xffffff));
  apName = String("Inertia-") + suffix;
  network.onMessage = onMessage;
  network.onConnect = [](uint8_t id) { status(id); };
  network.onDisconnect = [](uint8_t id) {
    if (owner == id) {
      if (state == State::Acquiring)
        abortAcquisition("client_disconnected", "The recording browser disconnected");
      else if (state == State::Calibrating)
        calibrationResult(false, "Client disconnected");
    }
  };
  activity();
  readBattery();
  if (storage.ssid.isEmpty())
    startAP();
  else
    beginSTA();
}
void loop() {
  uint32_t now = millis();
  bool wakeLong = wake.update(), configLong = configButton.update();
  if (wakeLong)
    requestSleep("wake_button");
  if (configLong && state != State::Sleeping) {
    pendingSTA = 0;
    stopAcquisitionNow("wifi_reset", "WiFi reset with the CONFIG button");
    if (state == State::Calibrating)
      calibrationResult(false, "WiFi reset");
    storage.clearWifi();
    startAP();
    activity();
  }
  if (state == State::Sleeping) {
    now = millis();
    if (now - sleepRequestedAt >= 200 && !networkQuiesced) {
      network.stop();
      networkQuiesced = true;
    }
    if (now - sleepRequestedAt >= 200 && !wake.pressed &&
        digitalRead(Config::Wake) != Config::ButtonPressed)
      enterSleep();
    delay(2);
    return;
  }
  // The sensor task keeps filling the ring during network calls. This loop
  // only applies sensor events, publishes snapshots and streams batches.
  serviceImuPreview();
  sensorLoop();
  network.loop();
  if (!network.isAP() && !network.running() && millis() - staStart >= Config::StaTimeoutMs)
    requestSleep("sta_timeout");
  sensorLoop();
  serviceAcquisition();
  now = millis();
  if (pendingSTA && now - pendingSTA >= 200) {
    pendingSTA = 0;
    beginSTA();
  }
  if (now - lastBattery >= 1000) {
    lastBattery = now;
    readBattery();
  }
  if (now - lastStatus >= 2000) {
    lastStatus = now;
    if (network.running())
      status();
  }
  if (state == State::Calibrating && now - calibrationStart >= Config::CalibrationTimeoutMs)
    calibrationResult(false, "Calibration deadline (120 s) exceeded");
  if (inactivityExpired(now, lastActivity, state == State::Acquiring, acquisitionStart,
                        state == State::Calibrating, calibrationStart, Config::InactivityMs,
                        Config::AcquisitionGraceMs, Config::CalibrationTimeoutMs))
    requestSleep("inactivity");
  if (state != State::Sleeping)
    setLed2((now / (network.clientCount() && network.connected() ? Config::LedSlowHalfMs
                                                                 : Config::LedFastHalfMs)) %
                2 ==
            0);
  delay(1);
}
