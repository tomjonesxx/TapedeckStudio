// Records the Audio Kit's stream (audio_rx) to WAV files on the Pico's microSD card.
//
// Audio lands in a memory buffer from an interrupt; poll() moves it to the card from the main
// loop. While recording, the WAV header is marked unfinished and the file is saved every 3 s.
// If the power goes, the next start-up repairs the header, so only the last seconds are lost.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace recorder {

bool mount();     // finds the card and repairs an unfinished recording; can take 2 s with no card
void unmount();
bool cardOk();
void onAudio(uint32_t block, const uint8_t* data, size_t len);  // from the audio_rx timer
bool start();
bool stop();      // writes what's left and finishes the file
void poll();      // call often from the main loop
bool isRecording();
uint32_t seconds();
uint32_t recoveries();  // times audio had to be asked for again, and came
uint32_t lostBytes();        // audio that didn't fit in memory or that the card refused
uint32_t maxBuffered();      // most audio waiting for the card, in bytes
int64_t freeBytes();         // -1 until the card has been counted, which takes a few seconds
int64_t cardBytes();         // the size of the card, or 0
void deleted(uint32_t bytes);  // a file was removed, so there's more room
uint8_t* buffer(size_t& size);  // 90 KB for the player, while nothing's being recorded
void beforeStart(void (*fn)());  // called when a recording is about to start
void splitSoon();          // bench: change files now, as happens every hour
const char* name();          // current or last file, no slash
const char* lastError();     // "" if none

}  // namespace recorder
