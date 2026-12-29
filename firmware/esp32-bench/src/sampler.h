// TapeDeck sampler. Everything here runs in the audio loop, so nothing needs locks and
// nothing may take more than a few milliseconds.
//
// It always remembers the last 5 s of line-in. The Pico asks for those (or for the next 5 s),
// sets the trim, and then the next key or pad hit gets the result. The Pico owns the screens;
// this only follows its orders (link_protocol.h, SamplerOp).
//
// A pad plays its sample as it was. One sample covers all the keys, and a new one
// replaces it. The key it was put on plays the original pitch, the others higher or lower.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace sampler {

// send(type, data, len) passes screen updates to the Pico (audio_link.h SAMPLE_WAVE / SAMPLE_STATE).
bool begin(void (*send)(uint8_t type, const uint8_t* data, size_t len));

// Line-in first goes into the memory, then the voices are added on top. Stereo frames.
void process(int16_t* stereo, size_t frames);

// Pads are saved to this board's flash. That stalls the audio for moments, so it waits until
// nothing is recording, playing or coming in.
void setRecording(bool on);

void command(const uint8_t* data, size_t len);  // SamplerOp and its parameters
void midi(uint8_t status, uint8_t d1, uint8_t d2);

bool clearSlot(uint8_t kind, uint8_t note);  // also deletes its saved file; false if it was empty
void printState();  // bench

}  // namespace sampler
