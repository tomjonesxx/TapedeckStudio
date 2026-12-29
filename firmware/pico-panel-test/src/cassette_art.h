// Made by tools/cassette_art.py. Change that, not this.
#pragma once
#include <stdint.h>

namespace art {

constexpr int FIRST = 13, SHADES = 229, HUB = 56, FRAMES = 30;
constexpr uint8_t CLEAR = 255, WINDOW = 93, PAPER = 13, INK = 28, RED = 44, ORANGE = 149, YELLOW = 178, TEAL = 92, FAINT = 238, PANEL = 239, GREY = 240, CHOSEN = 241, INK_ON = 13, RED_ON = 29, PAPER_ON = 45, DIM_ON = 61, TEAL_ON = 77, TAPE_ON = 93, RING_ON = 101, HUB_ON = 105;
struct Glyph { uint32_t at; uint8_t w; int8_t left; uint8_t advance; };
struct Font { uint8_t height, up, digit; Glyph glyphs[95]; };
extern const uint16_t palette[];
extern const uint8_t still[320 * 212], hub[FRAMES * HUB * HUB], bits[];
extern const Font NAME, TIME, ROW, SMALL;

}
