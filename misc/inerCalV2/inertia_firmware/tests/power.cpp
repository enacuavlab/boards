#include "power.h"
#include <cassert>
#include <iostream>
int main() {
  BatteryMonitor battery;
  assert(!battery.update(4.1, 0, 5000) && !battery.low);
  battery.update(3.4, 1000, 5000);
  assert(battery.low);
  battery.update(3.45, 2000, 5000);
  assert(battery.low);
  battery.update(3.5, 3000, 5000);
  assert(!battery.low);
  assert(!battery.update(2.9, 4000, 5000));
  assert(!battery.update(2.9, 8000, 5000));
  battery.update(3.1, 8500, 5000);
  assert(!battery.update(3.0, 9000, 5000));
  assert(!battery.update(3.0, 13999, 5000));
  assert(battery.update(3.0, 14000, 5000));
  battery.reset();
  assert(!battery.update(2.9, UINT32_MAX - 1000, 5000));
  assert(battery.update(2.9, 4000, 5000));
  auto inactive = [](uint32_t now, uint32_t last, bool acquiring = false, uint32_t start = 0,
                     bool calibrating = false, uint32_t calStart = 0) {
    return inactivityExpired(now, last, acquiring, start, calibrating, calStart, 300000, 120000,
                             120000);
  };
  assert(!inactive(299999, 0));
  assert(inactive(300000, 0));
  assert(!inactive(300000, 0, true, 290000));
  assert(inactive(410000, 0, true, 290000));
  assert(!inactive(300000, 0, false, 0, true, 290000));
  assert(inactive(410000, 0, false, 0, true, 290000));
  assert(!inactive(410000, 400000, true, 290000)); // later interaction gets a fresh 5 minutes
  assert(inactive(100, UINT32_MAX - 300000));
  std::cout << "PASS: battery thresholds/hysteresis, transient critical dip, exact 3.0 V, "
               "inactivity, grace, calibration deadline, timer rollover\n";
}
