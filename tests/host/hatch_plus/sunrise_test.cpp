// The colours of a schedule's sunrise (sunrise.h): from deep red through orange and amber to the schedule's own.
#include "sunrise.h"
#include <cassert>
#include <cmath>
#include <cstdio>
using namespace esphome::hatch_plus;
static bool near(float a, float b, float d = 1e-5f) { return std::fabs(a - b) <= d; }
// Never above the strongest channel of the end, white never going down, red never going up, green rising as far as
// amber; and from amber on every channel goes one way only, to its end.
static void check_way(const float target[4]) {
  const float top = std::max(std::max(target[0], target[1]), std::max(target[2], target[3]));
  float before[4], at[4];
  sunrise::colour(0.0f, target, before);
  assert(near(before[0], top) && before[1] == 0.0f && before[2] == 0.0f && before[3] == 0.0f);   // deep red
  int way[4] = {0, 0, 0, 0};
  for (int step = 1; step <= 1000; step++) {
    const float p = static_cast<float>(step) / 1000.0f;
    sunrise::colour(p, target, at);
    for (int i = 0; i < 4; i++) {
      assert(at[i] >= 0.0f && at[i] <= top + 1e-6f);
      const float lo = std::min(target[i], i == 0 ? top : 0.0f), hi = std::max(target[i], i == 0 ? top : i == 1 ? top * sunrise::AMBER[1] : i == 2 ? top * sunrise::AMBER[2] : 0.0f);
      assert(at[i] >= lo - 1e-6f && at[i] <= hi + 1e-6f);                    // no channel overshoots
    }
    assert(at[3] >= before[3] - 1e-6f);                                       // white only ever comes in
    assert(at[0] <= before[0] + 1e-6f);                                       // red only ever goes down to its end
    if (p <= sunrise::AMBER_AT) {
      assert(at[1] >= before[1] - 1e-6f && at[3] == 0.0f);                    // green rises; no white yet
    } else {
      for (int i = 0; i < 4; i++) {
        const float d = at[i] - before[i];
        const int dir = d > 1e-6f ? 1 : d < -1e-6f ? -1 : 0;
        if (step > 601 && dir != 0) { assert(way[i] == 0 || way[i] == dir); way[i] = dir; }
      }
    }
    for (int i = 0; i < 4; i++) before[i] = at[i];
  }
  for (int i = 0; i < 4; i++) assert(at[i] == target[i]);                     // the end: exactly
}
int main() {
  const float targets[][4] = {
      {1.0f, 1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f, 1.0f}, {0.0f, 1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f, 0.0f},
      {1.0f, 0.0f, 0.0f, 0.0f}, {0.2f, 0.5f, 0.31f, 0.11f}, {0.0f, 0.6f, 0.6f, 0.3f}, {1.0f, 0.55f, 0.1f, 0.4f}};
  for (const auto &t : targets) check_way(t);
  {
    const float target[4] = {0.2f, 0.4f, 1.0f, 0.8f};
    float at[4];
    sunrise::colour(0.0f, target, at);
    assert(at[0] == 1.0f && at[1] == 0.0f && at[2] == 0.0f && at[3] == 0.0f);
    sunrise::colour(-3.0f, target, at); assert(at[0] == 1.0f && at[1] == 0.0f);
    sunrise::colour(std::nanf(""), target, at); assert(at[0] == 1.0f && at[1] == 0.0f);
    // Half-way: orange to amber. Red high, green between a third and two thirds of it, next to no blue, no white.
    sunrise::colour(0.5f, target, at);
    std::printf("half-way: %.3f %.3f %.3f %.3f\n", at[0], at[1], at[2], at[3]);
    assert(at[0] > 0.9f && at[1] > at[0] / 3.0f && at[1] < at[0] * 2.0f / 3.0f && at[2] < 0.05f && at[3] == 0.0f);
    // White comes late: none up to amber, less than half of it at 0.75, all of it at the end.
    sunrise::colour(0.6f, target, at); assert(at[3] == 0.0f);
    sunrise::colour(0.75f, target, at); assert(at[3] > 0.0f && at[3] < 0.4f);
    sunrise::colour(1.0f, target, at);
    for (int i = 0; i < 4; i++) assert(at[i] == target[i]);
    sunrise::colour(7.0f, target, at);
    for (int i = 0; i < 4; i++) assert(at[i] == target[i]);
    // A dimmer colour: the whole way is scaled to its strongest channel.
    const float dim[4] = {0.1f, 0.5f, 0.2f, 0.0f};
    sunrise::colour(0.0f, dim, at); assert(at[0] == 0.5f && at[1] == 0.0f);
    sunrise::colour(0.5f, dim, at); assert(at[0] == 0.5f && at[1] > 0.5f / 3.0f && at[1] < 1.0f / 3.0f);
    // Nothing to end at: nothing on the way.
    const float dark[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    sunrise::colour(0.3f, dark, at);
    for (int i = 0; i < 4; i++) assert(at[i] == 0.0f);
  }
  {  // The brightness: even in light (the light goes with the square of the brightness), the end exactly.
    assert(sunrise::brightness(0.0f, 0.6f) == 0.0f && sunrise::brightness(1.0f, 0.6f) == 0.6f && sunrise::brightness(2.0f, 0.6f) == 0.6f);
    assert(near(sunrise::brightness(0.25f, 0.6f), 0.3f) && near(sunrise::brightness(0.5f, 1.0f), std::sqrt(0.5f)));
    float last = 0.0f;
    for (int step = 1; step <= 100; step++) {
      const float b = sunrise::brightness(static_cast<float>(step) / 100.0f, 0.37f);
      assert(b > last && b <= 0.37f);
      last = b;
    }
  }
  std::printf("sunrise colours: ok\n");
  return 0;
}
