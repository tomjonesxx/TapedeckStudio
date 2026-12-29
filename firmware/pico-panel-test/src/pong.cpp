#include "pong.h"
#include <Arduino.h>
#include "link_protocol.h"
#include "link_tx.h"

namespace pong {

State now;

namespace {

constexpr float START_SPEED = 0.15f, TOP_SPEED = 0.42f, FASTER = 1.06f;  // pixels per ms
constexpr float COMPUTER_SPEED = 0.115f;
float vx = 0, vy = 0, speed = 0, aim = 0;
int player[2] = {-1, -1};                            // which MPK knob each one has
int serveTo = 1, hits = 0;
uint32_t stageAt = 0, lastAt = 0;

void beep(uint16_t hz, uint8_t ms) {
  uint8_t p[3] = {(uint8_t)hz, (uint8_t)(hz >> 8), ms};
  linktx::urgent(tdlink::BEEP, p, 3);
}

void stage(Stage s) { now.stage = s; stageAt = millis(); }
float inField(float y) { return constrain(y, 0.0f, (float)(H - PADDLE_H)); }
float spread(int most) { return random(-most, most + 1) / 100.0f; }

void serve() {
  now.x = (W - BALL) / 2;
  now.y = random(20, H - 20 - BALL);
  speed = START_SPEED;
  vx = serveTo ? speed : -speed;
  vy = speed * spread(70);
  aim = 0;
  stage(SERVING);
}

void point(int to) {
  now.score[to]++;
  serveTo = !to;                                     // whoever lost it receives
  beep(490, 250);
  if (now.score[to] >= WIN) stage(OVER); else serve();
}

void bounce(int side) {
  float middle = now.paddle[side] + PADDLE_H / 2, off = (now.y + BALL / 2 - middle) / (PADDLE_H / 2 + BALL / 2);
  speed = min(speed * FASTER, TOP_SPEED);
  vx = side ? -speed : speed;
  vy = speed * (off * 0.95f + spread(8));            // the edge of the paddle sends it off steeply
  aim = spread(100) * PADDLE_H * 0.62f;              // the computer doesn't aim perfectly
  hits++;
  beep(459, 60);
}

void step(float ms) {
  float before = now.x;
  now.x += vx * ms;
  now.y += vy * ms;
  if (now.y < 0) { now.y = -now.y; vy = -vy; beep(226, 16); }
  if (now.y > H - BALL) { now.y = 2 * (H - BALL) - now.y; vy = -vy; beep(226, 16); }
  auto level = [](int side) { return now.y + BALL > now.paddle[side] && now.y < now.paddle[side] + PADDLE_H; };
  const float left = LEFT_X + PADDLE_W, right = RIGHT_X - BALL;
  if (vx < 0 && before >= left && now.x < left && level(0)) { now.x = left; bounce(0); }
  else if (vx > 0 && before <= right && now.x > right && level(1)) { now.x = right; bounce(1); }
  if (now.x < -BALL) point(1);
  else if (now.x > W) point(0);
}

void computer(float ms) {
  float want = vx > 0 ? now.y + BALL / 2 - PADDLE_H / 2 + aim : (H - PADDLE_H) / 2.0f, by = COMPUTER_SPEED * ms;
  now.paddle[1] = inField(now.paddle[1] + constrain(want - now.paddle[1], -by, by));
}

}  // namespace

bool tune(uint8_t note) {
  static const int8_t steps[] = {0, -5, -5, -3, -5, -1, 0};  // from the first note
  static uint8_t recent[7];
  static uint32_t lastNote = 0;
  static int have = 0;
  if (millis() - lastNote > 2000) have = 0;
  lastNote = millis();
  if (have == 7) { memmove(recent, recent + 1, 6); have = 6; }
  recent[have++] = note;
  if (have < 7) return false;
  for (int i = 0; i < 7; i++) if (recent[i] - recent[0] != steps[i]) return false;
  have = 0;
  return true;
}

void begin() {
  now = State();
  now.paddle[0] = now.paddle[1] = (H - PADDLE_H) / 2;
  player[0] = player[1] = -1;
  hits = 0;
  randomSeed(micros());
  lastAt = millis();
  stage(WAITING);
  beep(459, 120);
}

void knob(uint8_t number, uint8_t value) {
  if (number == 1 || number >= 120 || number == 64) return;  // the joystick, the sustain pedal, mode messages
  int side = player[0] == number ? 0 : player[1] == number ? 1 : -1;
  if (side < 0) {
    if (now.stage != WAITING) return;                // no joining half way
    side = player[0] < 0 ? 0 : player[1] < 0 ? 1 : -1;
    if (side < 0) return;
    player[side] = number;
    now.joined[side] = true;
    beep(side ? 700 : 600, 80);
  }
  now.paddle[side] = inField((127 - value) * (H - PADDLE_H) / 127.0f);  // clockwise = up
}

void selector(int steps) { now.paddle[0] = inField(now.paddle[0] - steps * 14); }

void tap() {
  if (now.stage == WAITING) { now.score[0] = now.score[1] = 0; serveTo = random(2); serve(); }
  else if (now.stage == OVER && millis() - stageAt > 1000) stage(WAITING);  // same players, or more can join
}

void poll() {
  uint32_t t = millis(), gap = min<uint32_t>(t - lastAt, 100);
  lastAt = t;
  if (now.stage == SERVING && t - stageAt > 900) stage(PLAYING);
  if (now.stage != PLAYING && now.stage != SERVING) return;
  for (; gap && now.stage != OVER; gap--) {
    if (!now.joined[1]) computer(1);
    if (now.stage == PLAYING) step(1);
  }
}

void print() {
  Serial.printf("PONG stage %d joined %d%d score %d-%d hits %d ball %d,%d going %s paddles %d %d speed %d\n", now.stage, now.joined[0], now.joined[1], now.score[0], now.score[1],
                hits, (int)now.x, (int)now.y, vx < 0 ? "left" : "right", (int)now.paddle[0], (int)now.paddle[1], (int)(speed * 1000));
}

}  // namespace pong
