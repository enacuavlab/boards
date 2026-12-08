#include "sample_ring.h"
#include <cassert>
#include <iostream>

int main() {
  SampleRing<4> ring;
  float out[8];
  assert(!ring.size() && ring.peek(out, 8) == 0 && !ring.consume(1) && ring.consume(0));
  for (int i = 0; i < 4; i++)
    assert(ring.push(float(i)));
  assert(!ring.push(99)); // full: never overwrites unsent samples
  assert(ring.size() == 4 && ring.highWater() == 4);
  // Peek does not release: a failed send keeps the batch.
  assert(ring.peek(out, 3) == 3 && out[0] == 0 && out[2] == 2);
  assert(ring.peek(out, 8) == 4 && ring.size() == 4);
  assert(!ring.consume(5) && ring.size() == 4);
  assert(ring.consume(3) && ring.size() == 1);
  // Wrap-around keeps order.
  for (int i = 4; i < 7; i++)
    assert(ring.push(float(i)));
  assert(ring.peek(out, 8) == 4);
  for (int i = 0; i < 4; i++)
    assert(out[i] == float(3 + i));
  assert(ring.highWater() == 4);
  ring.reset();
  assert(!ring.size() && !ring.highWater() && ring.push(1) && ring.highWater() == 1);
  std::cout << "PASS: sample ring order, wrap-around, peek without release, full rejection, "
               "high water\n";
}
