// Draws the screen. Top quarter: the recorder. Middle: whatever flow.cpp says. Bottom: status bar.
// Each part is redrawn only when it needs to be.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ui {

struct Model {
  bool linked = false, keyboard = false, phone = false;
  uint8_t meterL = 0, meterR = 0;               // line-in level, 255 = full
};
extern Model model;

void onAudio(const uint8_t* data, size_t len);  // from the audio timer: feeds the waveforms
void shapesChanged(const uint8_t* data, int len);  // audio_link.h, SAMPLE_SHAPES
void padPlayed(uint8_t note);
void waveChanged(const uint8_t wave[300]);
void lastPlayed(const char* text);              // status bar, e.g. "Key C4 v96"
void notice(const char* text);                  // status bar, for 4 s
void redraw();
void poll();
void nextFull();       // bench: pretend the card is 0, 35, 70, 100% full, then missing, then the truth
void printFrames();    // bench: how often the middle has been drawn since last time
void capture();                                 // bench: screenshot over USB

}  // namespace ui
