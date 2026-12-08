#include "sample_batch.h"
#include "sample_ring.h"
#include <cassert>
#include <iostream>

// Simulates the sensor task producing into the ring and the loop delivering
// batches with the policy, through a WiFi stall, then a stop flush.
int main() {
  for (uint32_t rate : {52, 104, 208}) {
    SampleRing<8192> ring;
    float batch[SampleBatch::MaxSamples];
    uint32_t captured = 0, delivered = 0, messages = 0, lastSent = 0;
    uint32_t caughtUpAt = 0;
    const uint32_t stallFrom = 2000, stallTo = 5000, stopAt = 12000;
    bool flushing = false;
    for (uint32_t now = 1; now <= 20000; now++) {
      if (!flushing) {
        while (captured < uint64_t(now) * rate / 1000) {
          assert(ring.push(float(captured)));
          captured++;
        }
      }
      if (now == stopAt)
        flushing = true;
      if (flushing && !ring.size())
        break;
      const bool stalled = now >= stallFrom && now < stallTo;
      if (stalled || !SampleBatch::due(now, lastSent, ring.size(), flushing))
        continue;
      const size_t n = ring.peek(batch, SampleBatch::MaxSamples);
      assert(n >= 1 && n <= SampleBatch::MaxSamples);
      for (size_t i = 0; i < n; i++)
        assert(batch[i] == float(delivered + i)); // order, no loss, no duplicate
      assert(ring.consume(n));
      delivered += n;
      messages++;
      if (!flushing && now < stallFrom)
        assert(now - lastSent >= SampleBatch::IntervalMs); // 10 Hz in normal operation
      lastSent = now;
      if (now > stallTo && !caughtUpAt && ring.size() < SampleBatch::CatchUpThreshold)
        caughtUpAt = now;
    }
    assert(delivered == captured && !ring.size());
    // A 3 s stall is recovered within 0.5 s after the link returns.
    assert(caughtUpAt && caughtUpAt - stallTo < 500);
    assert(ring.highWater() >= (stallTo - stallFrom) * rate / 1000);
    (void)messages;
  }
  // Policy edges and timer rollover.
  assert(!SampleBatch::due(1000, 0, 0, false));
  assert(!SampleBatch::due(1000, 0, 0, true));
  assert(!SampleBatch::due(99, 0, 31, false) && SampleBatch::due(100, 0, 31, false));
  assert(!SampleBatch::due(19, 0, 32, false) && SampleBatch::due(20, 0, 32, false));
  assert(!SampleBatch::due(9, 0, 1, true) && SampleBatch::due(10, 0, 1, true));
  // lastSent 50 ms before wrap: 99 ms elapsed at 48, 100 ms at 49.
  assert(!SampleBatch::due(48, UINT32_MAX - 50, 1, false));
  assert(SampleBatch::due(49, UINT32_MAX - 50, 1, false));
  std::cout << "PASS: 10 Hz streaming, backlog catch-up after a 3 s stall, stop flush, order/count "
               "at all rates, timer rollover\n";
}
