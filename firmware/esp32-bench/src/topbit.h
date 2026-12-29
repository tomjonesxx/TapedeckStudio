// The ES8388 occasionally powers up in a state where one channel's top bit arrives a sample late: each time the
// sound crosses zero, the new sample still has the old one's sign, so near-silence becomes a full-volume crackle.
// (Seen once in about 75 power-ups, 29 Dec 2026, REC_0223. It lasts until the chip is restarted.)
// Everything else about the sample is right, so it can be put back exactly.
#pragma once
#include <stdint.h>
#include <stdlib.h>

// Healthy sound is never touched: nothing is changed until the fault has been proven, by many lone full-height
// spikes in one second while the sound around them is quiet. Music can't do that.
struct TopBit {
  static constexpr int QUIET = 1500, LIKELY = 16384, WINDOW = 44100, MANY = 20;
  int last = 0, before = 0, seen = 0, changed = 0, left = WINDOW;
  bool faulty = false;
  uint32_t repaired = 0;

  void fix(int16_t* s, int frames) {     // every other value: one channel
    for (int i = 0; i < frames; i++, s += 2) {
      int v = *s;
      if ((v < 0) == (last < 0) && abs(v - last) > LIKELY) {
        int meant = v ^ ~0x7FFF;
        if (faulty) {
          *s = (int16_t)(v = meant);
          repaired++;
          changed++;
        } else if (abs(meant) < QUIET && abs(last) < QUIET && abs(before) < QUIET) {
          v = meant;                     // for judging the next one
          if (++seen >= MANY) faulty = true;
        }
      }
      before = last;
      last = v;
      if (--left == 0) {
        if (faulty && !changed && !seen) faulty = false;
        left = WINDOW;
        seen = changed = 0;
      }
    }
  }
};
