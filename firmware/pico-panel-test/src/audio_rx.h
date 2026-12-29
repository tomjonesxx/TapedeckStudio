// Receives the Audio Kit's fast link on GP1. DMA fills a buffer in the background and a
// 4 ms timer unpacks it, so nothing is lost while the screen draws or the card is busy.
#pragma once
#include <stddef.h>
#include <stdint.h>
#include "audio_link.h"

namespace audiorx {

struct Stats { uint32_t bytes, audio, status, badCrc, gaps, uartErrors, maxBacklog; };

struct Command { uint8_t len; uint8_t data[200]; };

void begin();
// Next command from the phone, if one is waiting.
bool takeCommand(Command& out);
// Called from the timer for every good AUDIO packet. Keep it short.
void onAudio(void (*fn)(uint32_t block, const uint8_t* data, size_t len));
void spoil(int packets);  // bench: treat the next so many as damaged
// Copies the newest STATUS payload; false if there's been none since the last call.
bool takeStatus(uint8_t out[7]);
// The sampler's screen data. Each returns false if nothing has changed since the last call.
bool takeSampleState(audiolink::SampleState& out);
int takeSampleSlots(uint8_t out[128]);  // bytes, or -1
int takeSampleShapes(uint8_t* out);      // room for MAX_SLOTS * SHAPE_BYTES; -1 if nothing new
bool takeSampleWave(uint8_t out[300]);
Stats stats();
void clearStats();

}  // namespace audiorx
