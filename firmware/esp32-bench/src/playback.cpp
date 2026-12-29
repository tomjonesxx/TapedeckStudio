#include "playback.h"
#include <Arduino.h>

namespace playback {
namespace {
constexpr uint32_t RING = 8192;               // frames
constexpr uint32_t READY = 256 * 8;           // start once this much has arrived (46 ms)
int16_t ring[RING * 2];
uint32_t in = 0, out = 0, lastAt = 0, dryAt = 0;
bool going = false;
uint32_t beepLeft = 0, beepPhase = 0, beepStep = 0;
}  // namespace

uint32_t gaps = 0;

void add(const uint8_t* data, size_t bytes) {
  size_t frames = bytes / 4;
  lastAt = millis();
  if (dryAt && lastAt - dryAt < 500) gaps++;    // ran out, then more came: that was a gap, not the end
  dryAt = 0;
  if (in - out + frames > RING) return;
  for (size_t i = 0; i < frames; i++, in++) memcpy(&ring[in % RING * 2], data + i * 4, 4);
}

void beep(int hz, int ms) { beepStep = (uint32_t)((uint64_t)hz * 0x100000000ull / 44100); beepLeft = ms * 441 / 10; }

void mix(int16_t* s, size_t frames) {
  for (size_t f = 0; f < frames && beepLeft; f++, beepLeft--) {
    int v = (beepPhase & 0x80000000 ? 1 : -1) * (int)min<uint32_t>(3500, beepLeft * 40);  // fades at the end
    beepPhase += beepStep;
    for (int c = 0; c < 2; c++) s[2 * f + c] = constrain(s[2 * f + c] + v, -32768, 32767);
  }
  bool ended = millis() - lastAt > 80;
  if (!going) {
    if (in == out || (in - out < READY && !ended)) return;
    going = true;
  }
  for (size_t f = 0; f < frames; f++) {
    if (in == out) { going = false; dryAt = millis(); return; }
    for (int c = 0; c < 2; c++) s[2 * f + c] = constrain(s[2 * f + c] + ring[out % RING * 2 + c], -32768, 32767);
    out++;
  }
}

}  // namespace playback
