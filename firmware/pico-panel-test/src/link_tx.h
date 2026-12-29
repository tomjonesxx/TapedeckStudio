// Sends to the Audio Kit on GP0 with the serial hardware and DMA, so nothing on this board has to
// wait for it. Keys and controls go first, then playback, then everything else.
// (Don't use PIO for this: it stops the USB host working.)
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace linktx {
void begin();                                                 // after audiorx::begin()
void send(uint8_t type, const uint8_t* data, uint8_t len);    // main loop only; waits if the queue is full
void urgent(uint8_t type, const uint8_t* data, uint8_t len);  // up to 8 bytes. Never waits; safe from either core
// Playback: once for every AUDIO packet received, from the audio timer. `source` then fills a
// 1024-byte block, or returns false if there's nothing to play.
void playbackSource(bool (*source)(uint8_t* out));
void playbackTick();
}
