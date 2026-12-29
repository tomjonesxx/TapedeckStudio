// Plays recordings from the card through the Audio Kit, and draws their waveform. Uses the
// recorder's big buffer, so it only works while nothing is being recorded.
#pragma once
#include <stdint.h>

namespace player {

void begin();
bool open(const char* name);     // false if it isn't a recording we can play: see error()
void close();
void play();                     // from the start, or from where it was paused
void pause();
void seek(uint32_t ms);           // carries on playing if it was
void setFast(bool on);           // 2x speed, and an octave up, like tape
bool fast();
void halt();                     // at once: the recorder needs the buffer back
void poll();                     // from the main loop
bool playing();
const char* name();
const char* error();
uint32_t position();             // ms
uint32_t length();               // ms
const uint8_t* wave();           // 300 columns, 255 = loudest
int waveReady();                 // how many of them have been read so far

}  // namespace player
