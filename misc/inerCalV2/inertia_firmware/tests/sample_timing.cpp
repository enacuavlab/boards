#include "sample_timing.h"
#include <cassert>
#include <iostream>

int main() {
  // The main loop was delayed 1.5 s, but a full set of buffered sensor samples
  // is waiting: it must catch up rather than call the IMU unresponsive.
  assert(!sampleTimedOut(2500, 1000, 156));
  assert(!sampleTimedOut(2500, 1000, 1));
  // A genuinely empty FIFO after the deadline must still stop acquisition.
  assert(!sampleTimedOut(2000, 1000, 0));
  assert(sampleTimedOut(2001, 1000, 0));
  // Catch-up reads restart the deadline without adding network delay to the
  // recording's index / sample-rate time base.
  uint32_t lastRead = 2500;
  assert(!sampleTimedOut(2520, lastRead, 0));
  assert(sampleTimedOut(3501, lastRead, 0));
  const uint32_t beforeWrap = UINT32_MAX - 499;
  assert(!sampleTimedOut(500, beforeWrap, 0));
  assert(sampleTimedOut(501, beforeWrap, 0));
  assert(!sampleTimedOut(501, beforeWrap, 104));
  std::cout << "PASS: buffered catch-up after network delay, actual sample starvation, deadline and rollover\n";
}
