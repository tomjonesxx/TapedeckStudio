// Finding out how much of the screen the case leaves showing. A box on the screen, with one edge at a
// time moved by the selector: turn = move it, push = next edge, SAMPLE = finish.
// The answer goes out over USB, and into screen.h by hand.
#pragma once

namespace fit {
enum Edge { TOP, BOTTOM, LEFT, RIGHT, DONE };
struct Box { int top, bottom, left, right; };   // bottom and right are the first row and column outside
extern Box box;
extern int edge;

void begin();
bool on();
void turned(int steps);
void next();
void finish();
void print();
}
