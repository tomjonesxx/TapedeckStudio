// A guided test of the selector, on the screen. SAMPLE moves on, so it doesn't depend on the selector.
// Every change on its three wires also goes out over USB: "E <us> <A><B><push>", 1 = not touching.
#pragma once
#include <stdint.h>

namespace knobtest {
constexpr int STEPS = 4;             // right, left, twist fast, press
struct Result { int right, left, clicks, blips, longestMs; uint32_t changes[3]; };
extern Result results[STEPS];
extern int step;                     // 0 intro, 1..STEPS, STEPS + 1 results

void begin(int pinA, int pinB, int pinPush);
void next();                         // false once it's over
bool on();
void turned(int steps);
void pushed(bool down);
void poll();
bool level(int wire);                // right now
bool good(int i);
}
