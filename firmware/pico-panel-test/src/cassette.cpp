#include "cassette.h"
#include <Arduino.h>
#include <math.h>
#include "pen.h"
#include "screen.h"

namespace cassette {

namespace {

constexpr int W = screen::W;
constexpr int LX = 78, RX = 242, MID = 50;               // the hubs' middles, in the lower half
constexpr float EMPTY = 24, FULL = 84;                   // radius of the tape on a spool
float left = FULL, right = EMPTY, turnedL = 0, turnedR = 0;  // turned: in pictures of the hub

using namespace pen;
uint8_t* row(int y) { return screen::strip.getBuffer() + y * W; }

// One spool's tape, where the little window shows it. The bottom half is the top half in a mirror.
// Sums with fractions are slow on this chip, so anything clearly outside is skipped first.
void tape(int cx, float r) {
  int far = 4 * (r + 1) * (r + 1);                       // in half dots, squared
  for (int y = 24; y < MID; y++) {
    uint8_t *to = row(y), *mirror = row(2 * MID - 1 - y);
    int dy = 2 * (MID - y) - 1;
    for (int x = 120; x < 200; x++) {
      int dx = 2 * (x - cx) + 1, square = dx * dx + dy * dy;
      if (square > far || to[x] != art::WINDOW) continue;
      float d = sqrtf(square) * 0.5f, in = r - d + 0.5f;
      if (in <= 0) continue;
      uint8_t c = art::TAPE_ON + 7;
      if (in < 1) c = art::TAPE_ON + (int)(in * 7);
      else if (int hundredths = (int)(d * 100) - 2900; hundredths > 0) {  // a darker ring every 7 dots, from 30
        int off = abs(hundredths % 700 - 100);
        if (off < 100) c = art::RING_ON + (100 - off) * 3 / 100;
      }
      to[x] = mirror[x] = c;
    }
  }
}

void hub(int x0, float turned) {
  const uint8_t* from = art::hub + ((int)turned % art::FRAMES) * HUB * HUB;
  for (int y = 0; y < HUB; y++) {
    uint8_t* to = row(HUB_Y + y) + x0;
    memcpy(to, art::still + (LABEL_H + HUB_Y + y) * W + x0, HUB);
    for (int x = 0; x < HUB; x++, from++) if (*from != art::CLEAR) to[x] = *from;
  }
}

}  // namespace

void line(uint8_t level) {
  int w = LINE_W * level / 255;
  for (int y = 0; y < LINE_H; y++) {
    uint8_t* to = row(LINE_Y + y) + LINE_X;
    memset(to, y == 1 || y == 2 ? art::FAINT : art::INK_ON, LINE_W);
    memset(to, art::RED_ON + 15, w);
  }
}

// Round the half the selector is on.
static void frame(int h) {
  for (int i = 0; i < 3; i++) screen::strip.drawRect(i, i, W - 2 * i, h - 2 * i, art::INK_ON + 15);
}
static void tab(int baseline, const char* s) {
  int w = width(art::SMALL, s) + 20, x = (W - w) / 2;
  screen::strip.fillRoundRect(x, baseline - 15, w, 21, 6, art::INK_ON + 15);
  write(art::SMALL, x + 10, baseline, art::PAPER_ON, s);
}

void label(const Words& w, uint8_t level) {
  memcpy(row(0), art::still, LABEL_H * W);
  write(art::NAME, 16, 36, art::INK_ON, w.title);
  writeRight(art::TIME, 304, 36, art::INK_ON, w.right);
  line(level);
  if (w.pick) { frame(LABEL_H); tab(71, w.pick); return; }
  if (w.dot) screen::strip.fillCircle(21, 66, 5, art::RED_ON + 15);
  write(art::SMALL, w.dot ? 33 : 16, 71, w.alarm ? art::RED_ON : art::INK_ON, w.status);
  writeRight(art::SMALL, 304, 71, w.low ? art::RED_ON : art::INK_ON, w.left);
}

bool fill(float used) {
  used = constrain(used, 0.0f, 1.0f);
  auto radius = [](float f) { return sqrtf(EMPTY * EMPTY + f * (FULL * FULL - EMPTY * EMPTY)); };
  float l = radius(1 - used), r = radius(used);
  if (fabsf(l - left) < 0.3f && fabsf(r - right) < 0.3f) return false;
  left = l;
  right = r;
  return true;
}

void reels(const char* pick) {
  memcpy(row(0), art::still + LABEL_H * W, REELS_H * W);
  tape(LX, left);
  tape(RX, right);
  hubs();
  if (pick) { frame(REELS_H); tab(115, pick); }
}

bool turn(uint32_t ms, bool running) {                    // the less tape on it, the faster a spool turns
  constexpr float TOP = 75 * 57.3f / 2 / 1000;            // tape moves 75 dots a second; a picture is 2 degrees
  static float speed = 0;
  speed = constrain(speed + (running ? 1 : -1) * TOP * ms / 400, 0.0f, TOP);
  turnedL = fmodf(turnedL + ms * speed / left, art::FRAMES);
  turnedR = fmodf(turnedR + ms * speed / right, art::FRAMES);
  return speed > 0;
}

void hubs() { hub(HUB_LX, turnedL); hub(HUB_RX, turnedR); }

}  // namespace cassette
