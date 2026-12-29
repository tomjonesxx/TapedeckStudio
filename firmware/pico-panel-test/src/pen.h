// Handwriting, in the fonts from tools/cassette_art.py. Draws into the strip.
// A "ramp" is 16 shades from the paper to the ink: art::INK_ON, RED_ON, TEAL_ON, DIM_ON, or PAPER_ON for cream on ink.
#pragma once
#include <stdint.h>
#include "cassette_art.h"

namespace pen {
int width(const art::Font& f, const char* s);
void write(const art::Font& f, int x, int baseline, int ramp, const char* s);
void writeRight(const art::Font& f, int right, int baseline, int ramp, const char* s);
void writeMiddle(const art::Font& f, int middle, int baseline, int ramp, const char* s);
void shorten(const art::Font& f, char* s, int most);     // cuts it, with dots, to fit
}  // namespace pen
