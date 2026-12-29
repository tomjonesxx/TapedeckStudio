// Plays recordings that the Pico streams over. It sends one block for every block we send it, so
// this only has to smooth out the timing.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace playback {
void add(const uint8_t* data, size_t bytes);  // 16-bit stereo
void mix(int16_t* stereo, size_t frames);
void beep(int hz, int ms);                    // mixed in too
extern uint32_t gaps;                         // bench: times it ran dry part way
}
