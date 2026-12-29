#include "knobtest.h"
#include <Arduino.h>
#include "flow.h"

namespace knobtest {

Result results[STEPS];
int step = 0;

namespace {
int pins[3];
bool running = false;
repeating_timer_t timer;
constexpr uint32_t RING = 1024;
volatile uint32_t ring[RING], head = 0;
uint32_t tail = 0, pushAt = 0;
uint8_t was = 0;

uint8_t levels() { return gpio_get(pins[0]) << 2 | gpio_get(pins[1]) << 1 | gpio_get(pins[2]); }
Result* now() { return step >= 1 && step <= STEPS ? &results[step - 1] : nullptr; }

bool watch(repeating_timer_t*) {       // ten thousand times a second
  uint8_t v = levels();
  if (v != was) { ring[head % RING] = (time_us_32() & 0x1FFFFFFF) << 3 | v; head = head + 1; }
  if ((was & 1) && !(v & 1)) pushAt = time_us_32();
  if (Result* r = now()) {
    for (int i = 0; i < 3; i++) if ((v ^ was) >> (2 - i) & 1) r->changes[i]++;
    if (!(was & 1) && (v & 1)) {
      int us = time_us_32() - pushAt;
      if (us < 12000) r->blips++;
      r->longestMs = max(r->longestMs, us / 1000);
    }
  }
  was = v;
  return true;
}
}  // namespace

void begin(int a, int b, int push) {
  pins[0] = a; pins[1] = b; pins[2] = push;
  memset(results, 0, sizeof results);
  step = 0;
  was = levels();
  head = tail = 0;
  if (!running) add_repeating_timer_us(-100, watch, nullptr, &timer);
  running = true;
  flow::show(flow::KNOB_TEST);
  Serial.printf("KNOBTEST start, wires %d%d%d\n", was >> 2, was >> 1 & 1, was & 1);
}

bool on() { return running; }

void next() {
  if (Result* r = now())
    Serial.printf("KNOBTEST step %d: right %d left %d clicks %d blips %d longest %d ms, changes A %lu B %lu push %lu\n", step, r->right, r->left, r->clicks, r->blips,
                  r->longestMs, (unsigned long)r->changes[0], (unsigned long)r->changes[1], (unsigned long)r->changes[2]);
  if (++step > STEPS + 1) {
    cancel_repeating_timer(&timer);
    running = false;
    Serial.println("KNOBTEST end");
    flow::show(flow::HOME);
  } else Serial.printf("KNOBTEST now %d\n", step);
}

void turned(int n) { if (Result* r = now()) (n > 0 ? r->right : r->left) += abs(n); }
void pushed(bool down) { if (Result* r = now()) r->clicks += down; }

void poll() {
  static uint32_t drawnAt = 0;
  if (millis() - drawnAt > 60) { drawnAt = millis(); flow::dirty = true; }
  for (int i = 0; i < 40 && tail != head; i++) {
    if (head - tail > RING) { Serial.printf("E lost %lu\n", (unsigned long)(head - tail - RING)); tail = head - RING; }
    uint32_t e = ring[tail++ % RING];
    Serial.printf("E %lu %d%d%d\n", (unsigned long)(e >> 3), (int)(e >> 2 & 1), (int)(e >> 1 & 1), (int)(e & 1));
  }
}

bool level(int w) { return gpio_get(pins[w]); }

bool good(int i) {
  const Result& r = results[i];
  switch (i) {
    case 0: return r.right >= 9 && r.right <= 11 && !r.left && !r.clicks;
    case 1: return r.left >= 9 && r.left <= 11 && !r.right && !r.clicks;
    case 2: return r.right > 3 && r.left > 3 && !r.clicks;
    default: return r.clicks == 5 && !r.right && !r.left;
  }
}

}  // namespace knobtest
