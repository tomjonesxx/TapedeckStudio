// The Easter egg. From the main screen, play "shave and a haircut, two bits" on the MPK's keys, in any
// key: C G G A G - B C. Then the first two MPK knobs to be turned are the paddles; the selector works
// as the left one too. With one player, the Pico plays the right. Recording always comes first: it
// won't start during one, and starting one ends the game.
#pragma once
#include <stdint.h>

namespace pong {

constexpr int W = 320, H = 144;                       // the middle of the screen
constexpr int PADDLE_W = 5, PADDLE_H = 30, LEFT_X = 12, RIGHT_X = W - 12 - PADDLE_W, BALL = 6, WIN = 11;
enum Stage : uint8_t { WAITING, SERVING, PLAYING, OVER };

struct State {
  Stage stage = WAITING;
  bool joined[2] = {};
  int score[2] = {};
  float paddle[2] = {}, x = 0, y = 0;                 // top edges, and the ball's top left corner
};
extern State now;

bool tune(uint8_t note);                              // true when the secret tune has just been finished
void begin();
void knob(uint8_t number, uint8_t value);             // an MPK knob, 0..127
void selector(int steps);
void tap();                                           // a pad, a key or a click: start
void poll();
void print();                                         // bench

}  // namespace pong
