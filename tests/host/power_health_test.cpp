#include "esphome/components/hatch_plus_power/health.h"
#include <cassert>
using namespace esphome::hatch_plus_power;

int main() {
  // What set Power Owner Fault, in words.
  assert(power_fault_text(0) == "none");
  assert(power_fault_text(FAULT_CHIP_MISSING) == "power chip not answering");
  assert(power_fault_text(FAULT_ADC_SETUP | FAULT_LOAD_WRITE) == "ADC set-up; light enable write");
  assert(power_fault_text(0x1ff).find("power-off write") != std::string::npos);
  assert(power_fault_text(0xfe00) == "none");  // bits nobody sets name nothing

  AmplifierWatch watch;
  // Sound starts and the enable follows within the grace time: never a problem.
  assert(!watch.update(true, false, 1000) && !watch.problem);
  assert(!watch.update(true, false, 1000 + AmplifierWatch::GRACE_MS - 1) && !watch.problem);
  assert(!watch.update(true, true, 5000) && !watch.problem);
  // Sound wanted and the enable stays off: a problem once the grace time is up, said once.
  assert(!watch.update(true, false, 10000));
  assert(watch.update(true, false, 10000 + AmplifierWatch::GRACE_MS) && watch.problem);
  assert(!watch.update(true, false, 20000) && watch.problem);
  // It takes after all: over, said once.
  assert(watch.update(true, true, 21000) && !watch.problem);
  // Nothing playing with the enable off is the normal rest state.
  assert(!watch.update(false, false, 30000) && !watch.problem);
  // A problem ends when the sound is stopped, and a new one needs its own grace time.
  watch.update(true, false, 40000); watch.update(true, false, 50000);
  assert(watch.problem && watch.update(false, false, 50001) && !watch.problem);
  assert(!watch.update(true, false, 50002) && !watch.problem);
  // The millisecond counter wrapping in the middle of the wait does not matter.
  AmplifierWatch wrap;
  wrap.update(true, false, 0xfffffff0u);
  assert(!wrap.problem && wrap.update(true, false, 0xfffffff0u + AmplifierWatch::GRACE_MS) && wrap.problem);
  // Failed requests are counted.
  watch.failed(); watch.failed();
  assert(watch.failures == 2);
  return 0;
}
