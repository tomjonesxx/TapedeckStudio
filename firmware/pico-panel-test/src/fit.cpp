#include "fit.h"
#include <Arduino.h>
#include "flow.h"
#include "screen.h"

namespace fit {

Box box = {screen::SEEN_TOP, screen::SEEN_END, 0, screen::W};
int edge = TOP;

void print() {
  static const char* names[] = {"top", "bottom", "left", "right", "done"};
  Serial.printf("FIT top %d bottom %d left %d right %d, on %s\n", box.top, box.bottom, box.left, box.right, names[edge]);
}

void begin() { edge = TOP; flow::show(flow::FIT); print(); }
bool on() { return flow::now.view == flow::FIT; }

void turned(int n) {                            // clockwise = down, or right
  switch (edge) {
    case TOP: box.top = constrain(box.top + n, 0, 60); break;
    case BOTTOM: box.bottom = constrain(box.bottom + n, 180, screen::H); break;
    case LEFT: box.left = constrain(box.left + n, 0, 60); break;
    case RIGHT: box.right = constrain(box.right + n, 260, screen::W); break;
  }
  flow::dirty = true;
  print();
}

void next() { edge = edge == DONE ? TOP : edge + 1; flow::dirty = true; print(); }
void finish() { Serial.println("FIT finished"); print(); flow::show(flow::HOME); }

}  // namespace fit
