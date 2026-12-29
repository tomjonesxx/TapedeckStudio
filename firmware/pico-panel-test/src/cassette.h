// The main screen while recording: a cassette being recorded. The label has the writing, and the tape winds from the
// left spool to the right as the card fills up. The artwork comes from tools/cassette_art.py.
// Each function draws into the strip; ui.cpp sends it.
#pragma once
#include <stdint.h>

namespace cassette {

constexpr int LABEL_H = 88, REELS_H = 124;               // the two halves; together, all that shows
constexpr int HUB_LX = 50, HUB_RX = 214, HUB_Y = 22, HUB = 56;  // in the lower half
constexpr int LINE_X = 16, LINE_Y = 44, LINE_W = 288, LINE_H = 4;  // the loudness line, in the upper half

struct Words {
  const char *title, *right, *status, *left;             // big, big, small, small
  bool dot, alarm, low;                                  // the red dot; the status in red; what's left in red
  const char* pick;                                      // or null: the selector is on this half, and what a click does
};
void label(const Words& w, uint8_t level);
void line(uint8_t level);
bool fill(float used);                                   // how full the card is, 0..1; true if the spools now look different
void reels(const char* pick);                            // pick: as for the label
bool turn(uint32_t ms, bool running);                    // gets going and stops gently; false once it has stopped
void hubs();

}  // namespace cassette
