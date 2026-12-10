// The level a light follows (speaker_source/audio_level.h), on made-up sounds stepped every 20 ms.
#include <cassert>
#include <cmath>
#include <cstdio>
#include "audio_level.h"
using esphome::speaker_source::level::Meter;

int main() {
  const uint32_t DT = 20;
  {  // A whispered story over a faint steady hiss: syllables for 3 s, then 3 s with only the hiss, again and again.
    Meter m; float voice = 0.0f, quiet = 0.0f; int nv = 0, nq = 0;
    for (int i = 0; i < 3000; i++) {
      const int ms = i * DT, in_sentence = (ms / 3000) % 2 == 0;
      const float syllable = (ms / 150) % 2 ? 0.05f : 0.02f;            // a quiet recording: 5 % of full scale at most
      const float level = m.step(in_sentence ? syllable : 0.006f, DT);  // the hiss alone: 0.6 %
      if (ms < 12000) continue;                                         // let it settle
      const int into = ms % 3000;
      if (in_sentence && into > 500) { voice += level; nv++; }
      if (!in_sentence && into > 1500) { quiet += level; nq++; }
    }
    voice /= nv; quiet /= nq;
    std::printf("whisper: voice %.2f, the hiss between %.2f\n", voice, quiet);
    assert(voice > 0.45f && quiet < 0.15f);          // the light is up for the voice and down between sentences
  }
  {  // The swing alone (what it was before) could not tell them apart: the hiss settled where a steady sound sits.
    Meter m; for (int i = 0; i < 2000; i++) m.step(0.006f, DT);
    const float swing = (m.fast / std::fmax(m.slow, 0.02f) - 0.7f) / 0.7f;
    assert(swing < 0.01f || m.level < 0.6f);
  }
  {  // A steady sound (white noise): the light holds steady, a little above the middle.
    Meter m; float lo = 1.0f, hi = 0.0f;
    for (int i = 0; i < 3000; i++) { const float l = m.step(0.20f + 0.01f * ((i * 7) % 3 - 1), DT); if (i > 1500) { lo = std::fmin(lo, l); hi = std::fmax(hi, l); } }
    std::printf("steady: %.2f..%.2f\n", lo, hi);
    assert(lo > 0.45f && hi < 0.8f && hi - lo < 0.2f);
  }
  {  // Music with a beat twice a second: up on the beat, well down between.
    Meter m; float beat = 0.0f, gap = 1.0f;
    for (int i = 0; i < 3000; i++) {
      const int into = (i * DT) % 500;
      const float l = m.step(into < 60 ? 0.6f : 0.25f, DT);
      if (i > 1500) { if (into < 60) beat = std::fmax(beat, l); if (into > 300) gap = std::fmin(gap, l); }
    }
    std::printf("beat: %.2f on it, %.2f between\n", beat, gap);
    assert(beat > 0.9f && gap < 0.4f);
  }
  {  // Silence is 0, and after a loud passage a quiet one counts again within half a minute.
    Meter m; for (int i = 0; i < 500; i++) m.step(0.6f, DT);
    assert(m.step(0.0f, 2000) == 0.0f || m.fast < 0.004f);
    float l = 0.0f; for (int i = 0; i < 1500; i++) l = m.step((i / 8) % 2 ? 0.05f : 0.02f, DT);
    assert(l > 0.3f);
    for (int i = 0; i < 200; i++) l = m.step(0.0f, DT);
    assert(l == 0.0f);
  }
  return 0;
}
