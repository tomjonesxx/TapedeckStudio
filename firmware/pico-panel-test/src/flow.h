// Which screen we're on, and what the knob, SAMPLE, keys and pads do there. ui.cpp draws it.
//
// Turning moves through what's on the screen, top left to bottom right, and stops at each end. The
// last thing is always the back arrow. Long lists come a page at a time.
//
// Home: two choices, one always picked: Recordings (left) or Samples (right). While recording it's the
// cassette instead, and turning picks for 6 s.
//   Recordings -> one recording, playing.   Samples -> one sample: play, move, delete.
// SAMPLE from anywhere: tap = last 5 s, hold = record the next 5 s. Then trim, then assign.
// Holding the knob always goes back home.
#pragma once
#include <Arduino.h>
#include <vector>
#include "audio_link.h"

namespace flow {

enum View : uint8_t { HOME, RECORDINGS, PLAYER, SAMPLING, TRIM, ASSIGN, MESSAGE, SLOTS, SLOT, MOVE, KNOB_TEST, PONG, FIT };
struct Recording { String name; uint32_t seconds; };
struct Slot { uint8_t kind, note; uint16_t ms; };

struct State {
  View view = HOME;
  int sel = 0;                   // home: 1 recordings, 2 samples, 0 neither (only while recording). Otherwise counts from the top left
  int page = 0;                  // of a list
  bool editing = false;          // the knob is moving an end (trim) or the position (player)
  uint16_t from = 0, start = 0, end = 0;  // ms
  uint32_t samplingSince = 0;
  bool loading = false;          // the recordings list is still being read
  bool sure = false;             // delete was clicked once
  char message[40] = "", detail[48] = "";
  bool good = true;              // the message is good news
};
extern State now;
extern std::vector<Recording> recordings;
extern std::vector<Slot> slots;
extern Slot current;             // the one being looked at or moved
extern bool dirty;               // the screen needs redrawing

enum Pick : uint8_t { ROW, PREV, NEXT, BACK };
constexpr int PER_PAGE = 5;
struct Page { int first, rows, pages; bool prev, next; };
Page page();                     // of the list on screen
Pick picked(int& row);           // what the knob is on in a list; row counts from the start of the list

void begin();
void show(View v);
void turn(int steps);
void knob(bool down);
void sample(bool down);
void struck(uint8_t kind, uint8_t note);
void kitState(const audiolink::SampleState& s);
void kitSlots(const uint8_t* data, size_t len);
void poll();
const char* slotName(uint8_t kind, uint8_t note);  // "Pad C2", "Key F#4"
const char* slotLabel(uint8_t kind, uint8_t note);  // the same, but "All keys (C 4)" for the sample on the keys

}  // namespace flow
