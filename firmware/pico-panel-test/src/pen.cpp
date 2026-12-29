#include "pen.h"
#include <Arduino.h>
#include "screen.h"

namespace pen {

int width(const art::Font& f, const char* s) {
  int w = 0;
  for (; *s; s++) if (*s >= 32 && *s < 127) w += isdigit(*s) ? f.digit : f.glyphs[*s - 32].advance;
  return w;
}

// Digits all take the same room, so a clock doesn't wobble.
void write(const art::Font& f, int x, int baseline, int ramp, const char* s) {
  for (; *s; s++) {
    if (*s < 32 || *s >= 127) continue;
    const art::Glyph& g = f.glyphs[*s - 32];
    int room = isdigit(*s) ? f.digit : g.advance, x0 = x + g.left + (room - g.advance) / 2, i = 0;
    for (int y = baseline - f.up; y < baseline - f.up + f.height; y++) {
      if (y < 0 || y >= screen::STRIP) { i += g.w; continue; }
      uint8_t* to = screen::strip.getBuffer() + y * screen::W;
      for (int c = 0; c < g.w; c++, i++) {
        int v = art::bits[g.at + i / 2] >> (i & 1 ? 4 : 0) & 15, at = x0 + c;
        if (!v || at < 0 || at >= screen::W) continue;
        bool inked = to[at] > ramp && to[at] < ramp + 16;  // letters may overlap a little
        to[at] = inked ? max<int>(to[at], ramp + v) : ramp + v;
      }
    }
    x += room;
  }
}
void writeRight(const art::Font& f, int right, int baseline, int ramp, const char* s) { write(f, right - width(f, s), baseline, ramp, s); }
void writeMiddle(const art::Font& f, int middle, int baseline, int ramp, const char* s) { write(f, middle - width(f, s) / 2, baseline, ramp, s); }

void shorten(const art::Font& f, char* s, int most) {
  int n = strlen(s);
  if (width(f, s) <= most) return;
  while (n > 3 && width(f, s) > most) { s[--n] = 0; s[n - 1] = s[n - 2] = '.'; }
}

}  // namespace pen
