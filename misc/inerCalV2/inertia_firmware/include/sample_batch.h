#pragma once
#include <cstddef>
#include <cstdint>

// Delivery policy for acquisition batches. Samples wait in the sensor ring
// buffer; this only decides when the loop sends the next batch of them.
// - Normal streaming: one batch per 100 ms (10 Hz), whatever the sample rate.
// - Backlog (CatchUpThreshold samples waiting, e.g. after a WiFi stall): one
//   batch per 20 ms, so the device catches up within seconds.
// - Stop flush: one batch per 10 ms until the ring is empty.
// A batch carries up to MaxSamples: large batches during catch-up cut the
// packet count when the radio link is the bottleneck.
struct SampleBatch {
  static constexpr uint8_t CatchUpThreshold = 32, MaxSamples = 128;
  static constexpr uint32_t IntervalMs = 100, CatchUpIntervalMs = 20, FlushIntervalMs = 10;
  static bool due(uint32_t now, uint32_t lastSentAt, size_t buffered, bool flushing) {
    if (!buffered)
      return false;
    const uint32_t elapsed = now - lastSentAt;
    if (flushing)
      return elapsed >= FlushIntervalMs;
    return elapsed >= (buffered >= CatchUpThreshold ? CatchUpIntervalMs : IntervalMs);
  }
};
