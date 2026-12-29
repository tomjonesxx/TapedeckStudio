// Made by tools/halves_art.py. Change that, not this.
#pragma once
#include <stdint.h>

namespace halves {

constexpr int HEIGHT = 163, PICTURES = 5, FIRST = 93, SHADES = 145;
extern const uint16_t palette[SHADES];
extern const uint8_t pictures[PICTURES][320 * HEIGHT];

}
