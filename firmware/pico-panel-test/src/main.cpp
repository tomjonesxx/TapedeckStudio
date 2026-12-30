// TapeDeck Studio — Pico panel test.
// Core 1 runs a USB host on GP2 (D+) / GP3 (D-) for the MPK keyboard: notes and
// pads go straight over the link to the Audio Kit, and show in the status bar.
//
// The Audio Kit streams what it hears over GP1 (audio_rx) and RECORD saves it to the microSD
// card on this board (recorder). The phone's commands arrive the same way (app_commands).
//
// ui.cpp draws the screen and flow.cpp decides what the controls do. The sampler itself runs on the
// Audio Kit, and recordings play back through it (player.cpp).
//
// Over USB serial (115200): 'v' flips the screen's colour inversion,
// 'r' rotates it, 'S' sends a screenshot (tools/screenshot.py).

#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>
#include "link_protocol.h"
#include "audio_rx.h"
#include "recorder.h"
#include "app_commands.h"
#include "link_tx.h"
#include "flow.h"
#include "fit.h"
#include "knobtest.h"
#include "pong.h"
#include "player.h"
#include "screen.h"
#include "ui.h"
#include "pio_usb.h"
#include "Adafruit_TinyUSB.h"
#include "host/hcd.h"
#include "pico/util/queue.h"
#include "hardware/watchdog.h"
#include "hardware/uart.h"
#include "hardware/dma.h"

// microSD board (SPI0), on its own bus so card writes and screen drawing don't share wires
const int PIN_SD_MISO = 4, PIN_SD_CS = 5, PIN_SD_SCK = 6, PIN_SD_MOSI = 7;
// GP0 and GP1 are the link to the Audio Kit (link_tx.cpp, audio_rx.cpp)
// Screen (SPI1)
const int PIN_BL = 12, PIN_DC = 8, PIN_RST = 9, PIN_SCK = 10, PIN_MOSI = 11, PIN_CS = 13;
// Controls
const int PIN_REC = 14, PIN_SAMPLE = 15, PIN_RECLED = 16;
const int PIN_CLK = 27, PIN_DT = 18, PIN_PUSH = 19;  // EC11 knob

Adafruit_ST7789 tft(&SPI1, PIN_CS, PIN_DC, PIN_RST);

struct Button {
  int pin; const char* name;
  bool down = false;                          // what the main loop has acted on
  volatile bool steady = false; int count = 0;  // from readButtons()
};
Button buttons[] = {{PIN_REC, "RECORD"}, {PIN_SAMPLE, "SAMPLE"}, {PIN_PUSH, "PUSH"}};
Button& pushButton = buttons[2];

bool recording = false;

// Link state, from the Audio Kit's STATUS frames.
uint32_t lastStatusAt = 0;

// ---------- MPK keyboard: USB host on core 1 ----------

struct MidiMsg { uint8_t bytes[3]; };
queue_t midiQueue;  // core 1 -> core 0, only for showing what was played
Adafruit_USBH_Host USBHost;

void setup1() {
  rp2040.fifo.pop();  // wait until core 0 has made the queue
  pio_usb_configuration_t cfg = PIO_USB_DEFAULT_CONFIG;
  cfg.pin_dp = 2;  // D- is the next pin, GP3
  USBHost.configure_pio_usb(1, &cfg);
  USBHost.begin(1);
}

// Sometimes the keyboard is there but the first conversation with it fails. Then start over, as
// if it had just been plugged in. (The USB library inverts these inputs: 0, 1 = something's there.)
volatile bool mpkMounted = false;
volatile uint32_t mpkRetries = 0;
volatile uint8_t mpkIdx = 0;
// The MPK has its own sounds and speaker. Turn them off: "local control" off (CC 122), and volume
// and expression down in case it ignores that. Said again now and then, in case one gets lost.
void quietMpk() {
  static uint32_t lastAt = 0;
  static int step = 0;
  static bool was = false;
  if (mpkMounted != was) { was = mpkMounted; step = 0; lastAt = millis() + 200; }
  if (!mpkMounted || (int32_t)(millis() - lastAt) < 0) return;
  static const uint8_t cc[3] = {122, 7, 11};
  uint8_t packet[4] = {0x0B, (uint8_t)(0xB0 | (step / 3)), cc[step % 3], 0};
  tuh_midi_packet_write(mpkIdx, packet);
  tuh_midi_write_flush(mpkIdx);
  step = (step + 1) % 48;
  lastAt = millis() + (step ? 4 : 10000);
}

void loop1() {
  static uint32_t waitingSince = millis();
  USBHost.task();
  quietMpk();
  if (mpkMounted || gpio_get(2) || !gpio_get(3)) {
    if (mpkMounted) waitingSince = millis();
    return;
  }
  if (millis() - waitingSince < 3000) return;
  waitingSince = millis();
  mpkRetries = mpkRetries + 1;
  hcd_event_device_remove(1, false);
  hcd_event_device_attach(1, false);
}

extern "C" {
void tuh_midi_mount_cb(uint8_t idx, const tuh_midi_mount_cb_t*) {
  mpkIdx = idx;
  mpkMounted = true;
  MidiMsg m = {{0xFF, 1, idx}};  // marker: keyboard plugged in
  queue_try_add(&midiQueue, &m);
}
void tuh_midi_umount_cb(uint8_t idx) {
  mpkMounted = false;
  MidiMsg m = {{0xFF, 0, idx}};  // marker: keyboard removed
  queue_try_add(&midiQueue, &m);
}
void tuh_midi_rx_cb(uint8_t idx, uint32_t) {
  uint8_t packet[4];
  while (tuh_midi_packet_read(idx, packet)) {
    uint8_t cin = packet[0] & 0x0F;
    if (cin >= 0x8 && cin <= 0xE) {  // channel voice messages only
      MidiMsg m = {{packet[1], packet[2], packet[3]}};
      linktx::urgent(tdlink::MIDI, m.bytes, 3);
      queue_try_add(&midiQueue, &m);
    }
  }
}
}

bool inverted = false;  // this panel shows true colours with inversion off
int rotation = 3;  // landscape, header along the top

void showMidi(const MidiMsg& m) {
  char line[32];
  uint8_t type = m.bytes[0] & 0xF0;
  bool pad = (m.bytes[0] & 0x0F) == 9;
  if (type == 0xB0 && flow::now.view == flow::PONG) { pong::knob(m.bytes[1], m.bytes[2]); return; }
  if (type == 0x90 && m.bytes[2] > 0)
    snprintf(line, sizeof line, "%s v%u", flow::slotName(pad ? tdlink::KIND_PAD : tdlink::KIND_KEY, m.bytes[1]), m.bytes[2]);
  else if (type == 0xB0) snprintf(line, sizeof line, "Knob%u %u", m.bytes[1], m.bytes[2]);
  else if (type == 0xE0) snprintf(line, sizeof line, "Bend %d", ((m.bytes[2] << 7) | m.bytes[1]) - 8192);
  else return;  // note off, pressure: keep showing the hit
  ui::lastPlayed(line);
  if (type == 0x90 && pad) ui::padPlayed(m.bytes[1]);
  if (type == 0x90) flow::struck(pad ? tdlink::KIND_PAD : tdlink::KIND_KEY, m.bytes[1]);
}

// ---------- Backlight: dims when nobody has touched anything for a while ----------
const uint8_t BRIGHT = 255, DIMMED = 30;      // out of 255
const uint32_t DIM_AFTER_MS = 2 * 60 * 1000;
uint32_t lastTouchAt = 0;
int blLevel = 0, blTarget = BRIGHT;

void touched() { lastTouchAt = millis(); blTarget = BRIGHT; }

void updateBacklight() {
  if (millis() - lastTouchAt > DIM_AFTER_MS) blTarget = DIMMED;
  if (blLevel == blTarget) return;
  // Brighten at once, fade down gently.
  blLevel = blTarget > blLevel ? blTarget : max(blTarget, blLevel - 3);
  analogWrite(PIN_BL, blLevel);
}

void setupScreen() {
  screen::wait();
  SPI1.setSCK(PIN_SCK);
  SPI1.setTX(PIN_MOSI);
  tft.init(240, 320);
  // Only after tft.init: that starts SPI1, which claims GP12 as its default input pin.
  pinMode(PIN_BL, OUTPUT_12MA);
  analogWriteFreq(25000);  // above hearing, so it can't whine into the audio
  blLevel = 0;
  touched();
  updateBacklight();
  tft.setSPISpeed(40000000);
  tft.setRotation(rotation);
  tft.invertDisplay(inverted);
  screen::begin(tft);
  ui::redraw();
}

// Buttons are read every millisecond, and must hold still for STEADY_MS to count.
constexpr int STEADY_MS = 12;
volatile uint32_t blips = 0;  // knob pushes too short to count
bool readButtons(repeating_timer_t*) {
  for (auto& b : buttons) {
    bool low = !gpio_get(b.pin);
    // This knob's push contact also closes halfway through every click of a turn, while both turn
    // contacts are closed (measured: tools/knob_before.log, knob_after.log). So a push can't start
    // then. If the knob has stopped just off a click, with one of them closed, it takes a bit longer.
    int need = STEADY_MS;
    if (b.pin == PIN_PUSH && low && !b.steady) {
      bool a = gpio_get(PIN_CLK), c = gpio_get(PIN_DT);
      if (!a && !c) low = false;
      else if (!a || !c) need = 60;
    }
    if (low == b.steady) { if (b.count && low == false && b.pin == PIN_PUSH) blips = blips + 1; b.count = 0; }
    else if ((b.count = b.count + 1) >= need) { b.steady = low; b.count = 0; }
  }
  return true;
}

volatile int knobSteps = 0;
void knobISR() {
  static uint8_t last = 3;
  static const int8_t table[16] = {0,-1,1,0, 1,0,0,-1, -1,0,0,1, 0,1,-1,0};
  static int8_t acc = 0;
  uint8_t now = (digitalRead(PIN_CLK) << 1) | digitalRead(PIN_DT);
  if (now == last) return;
  acc += table[(last << 2) | now];
  last = now;
  if (now == 3) {  // both high = resting on a click; start afresh so errors can't build up
    if (acc >= 2) knobSteps--;      // left
    else if (acc <= -2) knobSteps++;  // right
    acc = 0;
  }
}

// Bench ('w'): SD wiring check, bit-banged slowly. First sees which pins something
// outside is driving (only the board's MISO should be), then sends the card's
// reset command with the other three wires in every order. A healthy reply is 01.
uint8_t bbByte(int sck, int mosi, int miso, uint8_t out) {
  uint8_t in = 0;
  for (int i = 7; i >= 0; i--) {
    digitalWrite(mosi, (out >> i) & 1); delayMicroseconds(4);
    digitalWrite(sck, HIGH); delayMicroseconds(4);
    in = (in << 1) | digitalRead(miso);
    digitalWrite(sck, LOW);
  }
  return in;
}
uint8_t bbReset(int cs, int sck, int mosi, int miso) {
  pinMode(miso, INPUT_PULLUP);
  for (int p : {cs, sck, mosi}) pinMode(p, OUTPUT);
  digitalWrite(cs, HIGH); digitalWrite(sck, LOW);
  for (int i = 0; i < 12; i++) bbByte(sck, mosi, miso, 0xFF);
  digitalWrite(cs, LOW);
  for (uint8_t b : {0x40, 0, 0, 0, 0, 0x95}) bbByte(sck, mosi, miso, b);
  uint8_t r = 0xFF;
  for (int i = 0; i < 10 && r == 0xFF; i++) r = bbByte(sck, mosi, miso, 0xFF);
  digitalWrite(cs, HIGH);
  bbByte(sck, mosi, miso, 0xFF);
  for (int p : {cs, sck, mosi}) pinMode(p, INPUT);
  return r;
}
void sdWiring() {
  recorder::stop();
  recorder::unmount();  // press RECORD to use the card again
  SPI.end();
  const int pins[4] = {PIN_SD_MISO, PIN_SD_CS, PIN_SD_SCK, PIN_SD_MOSI};
  const char* names[4] = {"MISO", "CS", "SCK", "MOSI"};
  for (int i = 0; i < 4; i++) {
    pinMode(pins[i], INPUT_PULLUP); delay(2); int up = digitalRead(pins[i]);
    pinMode(pins[i], INPUT_PULLDOWN); delay(2); int down = digitalRead(pins[i]);
    pinMode(pins[i], INPUT);
    Serial.printf("GP%d (%s): %s\n", pins[i], names[i], up == down ? (up ? "held high" : "held low") : "nothing driving it");
  }
  Serial.printf("reset reply as wired: %02X\n", bbReset(PIN_SD_CS, PIN_SD_SCK, PIN_SD_MOSI, PIN_SD_MISO));
  const int o[3] = {PIN_SD_CS, PIN_SD_SCK, PIN_SD_MOSI};
  const int perm[5][3] = {{0,2,1},{1,0,2},{1,2,0},{2,0,1},{2,1,0}};
  for (auto& q : perm)
    Serial.printf("reply with CS=GP%d SCK=GP%d MOSI=GP%d: %02X\n", o[q[0]], o[q[1]], o[q[2]], bbReset(o[q[0]], o[q[1]], o[q[2]], PIN_SD_MISO));
  Serial.println("wiring check done");
}

// Bench ('s'): write 4 MB, read it back and check every byte. The longest single
// write matters most: it decides how much audio must be buffered while recording.
// Only touches its own file, PICOTEST.BIN, and removes it afterwards.
void sdTest() {
  SPI.setRX(PIN_SD_MISO); SPI.setSCK(PIN_SD_SCK); SPI.setTX(PIN_SD_MOSI);
  if (!SD.begin(PIN_SD_CS, 20000000)) { Serial.println("SD: card not found"); return; }
  Serial.printf("SD: card found, %llu MB, FAT%d\n", SD.size64() / 1000000ULL, SD.fatType());
  const size_t BUF = 8192;
  if (recorder::isRecording()) { Serial.println("SD: stop recording first"); return; }
  uint8_t* buf = (uint8_t*)malloc(BUF * 2);
  if (!buf) { Serial.println("SD: not enough memory"); return; }
  uint8_t* in = buf + BUF;
  const int BLOCKS = 512;
  const char* name = "/PICOTEST.BIN";
  auto fill = [&](int b) { for (size_t i = 0; i < BUF; i++) buf[i] = (i * 31 + b * 7 + (i >> 8)) & 0xFF; };
  if (SD.exists(name)) SD.remove(name);
  File f = SD.open(name, FILE_WRITE);
  if (!f) { Serial.println("SD: can't create the test file"); free(buf); return; }
  uint32_t total = 0, worst = 0, slow = 0, bad = 0;
  for (int b = 0; b < BLOCKS; b++) {
    fill(b);
    uint32_t t = micros();
    if (f.write(buf, BUF) != BUF) bad++;
    t = micros() - t;
    total += t; worst = max(worst, t); if (t > 46000) slow++;  // 46 ms = 8 KB of 44.1 kHz stereo
  }
  f.close();
  Serial.printf("SD: write %lu KB/s, longest %lu ms, %lu slow, %lu failed\n",
                (unsigned long)(4096ULL * 1000000 / total), (unsigned long)(worst / 1000), (unsigned long)slow, (unsigned long)bad);
  f = SD.open(name, FILE_READ);
  uint32_t wrong = 0; total = 0;
  for (int b = 0; f && b < BLOCKS; b++) {
    fill(b);
    uint32_t t = micros();
    int n = f.read(in, BUF);
    total += micros() - t;
    if (n != (int)BUF || memcmp(in, buf, BUF)) wrong++;
  }
  if (!f) wrong = BLOCKS; else f.close();
  free(buf);
  SD.remove(name);
  Serial.printf("SD: read %lu KB/s, %lu of %d blocks wrong\n", (unsigned long)(total ? 4096ULL * 1000000 / total : 0), (unsigned long)wrong, BLOCKS);
}

// Bench ('c'): screen wiring check, then restart the screen. An unpowered screen
// drags its signal wires low; a powered one (or a wire that's off) leaves them alone.
void screenWiring() {
  screen::wait();
  SPI1.end();
  const int pins[6] = {PIN_BL, PIN_DC, PIN_RST, PIN_SCK, PIN_MOSI, PIN_CS};
  const char* names[6] = {"BL", "DC", "RST", "SCK", "MOSI", "CS"};
  for (int i = 0; i < 6; i++) {
    pinMode(pins[i], INPUT_PULLUP); delay(5); int up = digitalRead(pins[i]);
    pinMode(pins[i], INPUT_PULLDOWN); delay(5); int down = digitalRead(pins[i]);
    Serial.printf("GP%d (%s): %s\n", pins[i], names[i], up == down ? (up ? "held high" : "held low") : "nothing driving it");
  }
  // Can the backlight pin be pulled up at all? Weakest drive, so a short does no harm.
  pinMode(PIN_BL, OUTPUT_2MA); digitalWrite(PIN_BL, HIGH); delay(5);
  bool blHigh = digitalRead(PIN_BL);
  Serial.printf("BL driven high reads: %s\n", blHigh ? "high, OK" : "LOW, shorted to ground");
  analogReadResolution(12);
  uint32_t v = 0;
  for (int i = 0; i < 64; i++) v += analogRead(29);  // the Pico wires VSYS / 3 to GP29
  Serial.printf("VSYS: %.2f V\n", v / 64.0f * 3.3f / 4095 * 3);
  setupScreen();
  Serial.println("screen check done, screen restarted");
}

// Bench ('K'): print every raw level change on the knob and spare pins for 20 s.
void knobRaw() {
  const int pins[] = {17, 18, 19, 20, 21, 22, 27, 28};
  for (int p : pins) pinMode(p, INPUT_PULLUP);
  int last[8]; for (int& v : last) v = -1;
  uint32_t t0 = millis();
  while (millis() - t0 < 20000) {
    for (int i = 0; i < 8; i++) {
      int v = digitalRead(pins[i]);
      if (v != last[i]) { Serial.printf("%lu GP%d=%d\n", (unsigned long)(millis() - t0), pins[i], v); last[i] = v; }
    }
    delayMicroseconds(200);
  }
  Serial.println("raw done");
}

// How deep the main loop's stack has ever been: unused memory is filled with a pattern at the start.
constexpr uint32_t STACK_LOW = 0x20041000, STACK_TOP = 0x20042000, PATTERN = 0x5AC3A53C;
void paintStack() {
  uint32_t here = (uint32_t)__builtin_frame_address(0) - 128;
  for (uint32_t* q = (uint32_t*)STACK_LOW; (uint32_t)q < here; q++) *q = PATTERN;
}
uint32_t stackSpare() {
  uint32_t* q = (uint32_t*)STACK_LOW;
  while ((uint32_t)q < STACK_TOP && *q == PATTERN) q++;
  return (uint32_t)q - STACK_LOW;
}

// ---------- Freeze guard ----------
// If the software crashes, or the main loop is stuck for 30 s, the Pico restarts. After three
// starts in a row that didn't last 10 s it goes to loading mode, so it can always be reloaded.
volatile uint32_t loopAliveAt = 0;
repeating_timer_t guardTimer;
constexpr uint32_t GUARD_MAGIC = 0x7D5A0000;

// Remember where a crash happened, for '?' after the restart.
extern "C" void __attribute__((used)) crashed(uint32_t* stack) {
  watchdog_hw->scratch[1] = stack[6];               // where it was
  watchdog_hw->scratch[2] = stack[5];               // who called it
  watchdog_hw->scratch[3] = 0xC4A50000 | get_core_num();
  for (;;) {}
}
extern "C" void __attribute__((naked)) isr_hardfault() { asm("mrs r0, msp\n ldr r1, =crashed\n bx r1\n"); }

void guardBegin() {
  uint32_t v = watchdog_hw->scratch[0], starts = (v & 0xFFFF0000) == GUARD_MAGIC ? (v & 0xFFFF) + 1 : 1;
  watchdog_hw->scratch[0] = GUARD_MAGIC | starts;
  if (starts > 3) { watchdog_hw->scratch[0] = 0; rp2040.rebootToBootloader(); }
  loopAliveAt = millis();
  rp2040.wdt_begin(8000);
  add_repeating_timer_ms(500, [](repeating_timer_t*) {
    if (millis() - loopAliveAt < 30000) rp2040.wdt_reset();
    return true;
  }, nullptr, &guardTimer);
}

void setup() {
  paintStack();
  // Rescue: hold SAMPLE while plugging in to get loading mode. BOOTSEL can't be reached in the case.
  pinMode(PIN_SAMPLE, INPUT_PULLUP);
  delay(10);
  if (digitalRead(PIN_SAMPLE) == LOW) rp2040.rebootToBootloader();
  guardBegin();
  queue_init(&midiQueue, sizeof(MidiMsg), 64);
  Serial.begin(115200);
  audiorx::onAudio([](uint32_t block, const uint8_t* d, size_t n) {
    recorder::onAudio(block, d, n);
    static uint32_t next = 0;
    int32_t ahead = block - next;
    // Sent again for the recorder. Otherwise a step back means the Audio Kit has restarted.
    if (ahead < 0 && ahead > -5000 && recorder::isRecording()) return;
    next = block + 1;
    ui::onAudio(d, n);
    linktx::playbackTick();
  });
  audiorx::begin();
  linktx::begin();
  flow::begin();
  for (auto& b : buttons) pinMode(b.pin, INPUT_PULLUP);
  pinMode(PIN_RECLED, OUTPUT);
  digitalWrite(PIN_RECLED, LOW);
  analogReadResolution(12);
  pinMode(PIN_CLK, INPUT_PULLUP);
  pinMode(PIN_DT, INPUT_PULLUP);
  static repeating_timer_t buttonTimer;
  add_repeating_timer_ms(-1, readButtons, nullptr, &buttonTimer);
  attachInterrupt(digitalPinToInterrupt(PIN_CLK), knobISR, CHANGE);
  attachInterrupt(digitalPinToInterrupt(PIN_DT), knobISR, CHANGE);
  app::begin([](const uint8_t* d, uint8_t n) { linktx::send(tdlink::APP_EVENT, d, n); });
  recorder::mount();
  setupScreen();
  rp2040.fifo.push(1);  // start the USB host on core 1
  Serial.println("TapeDeck panel test running. 'v' = invert colours, 'r' = rotate.");
}

void onPress(Button& b) {
  touched();
  Serial.printf("%s pressed\n", b.name);
  if (b.pin == PIN_REC) {
    if (recorder::isRecording()) {
      if (!recorder::stop()) ui::notice(recorder::lastError());
    } else if (!ui::model.linked) {
      ui::notice("Audio Kit not connected");
    } else if (!recorder::start()) {
      ui::notice(recorder::lastError());
    }
  }
}

void loop() {
  uint32_t now = loopAliveAt = millis();
  if (now > 10000) watchdog_hw->scratch[0] = 0;  // a good start

  for (auto& b : buttons) {
    bool down = b.steady;
    if (down != b.down) {
      b.down = down;
      if (down) onPress(b);
      else Serial.printf("%s released\n", b.name);
      if (knobtest::on()) {
        if (b.pin == PIN_SAMPLE && down) knobtest::next();
        if (b.pin == PIN_PUSH) knobtest::pushed(down);
        continue;
      }
      if (fit::on()) {
        if (b.pin == PIN_PUSH && down) fit::next();
        if (b.pin == PIN_SAMPLE && down) fit::finish();
        continue;
      }
      if (b.pin == PIN_SAMPLE) flow::sample(down);
      if (b.pin == PIN_PUSH) flow::knob(down);
    }
  }

  noInterrupts(); int steps = knobSteps; knobSteps = 0; interrupts();
  if (steps) {
    touched();
    if (knobtest::on()) knobtest::turned(steps); else if (fit::on()) fit::turned(steps); else flow::turn(steps);
    Serial.printf("knob %+d\n", steps);
  }
  static uint8_t wave[300];
  if (audiorx::takeSampleWave(wave)) ui::waveChanged(wave);
  static uint8_t shapeData[audiolink::MAX_SLOTS * audiolink::SHAPE_BYTES];
  int shapeLen = audiorx::takeSampleShapes(shapeData);
  if (shapeLen >= 0) ui::shapesChanged(shapeData, shapeLen);
  uint8_t slotData[128];
  int slotLen = audiorx::takeSampleSlots(slotData);
  if (slotLen >= 0) flow::kitSlots(slotData, slotLen);
  audiolink::SampleState st8;
  if (audiorx::takeSampleState(st8)) {
    static uint8_t storage = 0;
    flow::kitState(st8);
    if (st8.storage != storage) ui::notice(st8.storage == 2 ? "Full: not saved" : st8.storage ? "Saving sample..." : "Samples saved");
    storage = st8.storage;
  }
  flow::poll();
  if (knobtest::on()) knobtest::poll();
  updateBacklight();

  // MPK keyboard
  MidiMsg mm;
  while (queue_try_remove(&midiQueue, &mm)) {
    if (mm.bytes[0] == 0xFF) {
      ui::model.keyboard = mm.bytes[1];
      Serial.println(mm.bytes[1] ? "MPK connected" : "MPK removed");
      continue;
    }
    touched();
    showMidi(mm);
  }

  // Link: read STATUS frames from the Audio Kit.
  uint8_t p[7];
  if (audiorx::takeStatus(p)) {
    ui::model.phone = p[0] & tdlink::ST_BLE_CONNECTED;
    // Up at once, down smoothly (about 25 dB a second), like a hardware meter.
    auto fall = [](uint8_t shown, uint8_t now) { return (uint8_t)max<int>(now, shown - 7); };
    ui::model.meterL = fall(ui::model.meterL, p[5]); ui::model.meterR = fall(ui::model.meterR, p[6]);
    lastStatusAt = now;
    ui::model.linked = true;
  }
  if (ui::model.linked && now - lastStatusAt > 500) {  // Audio Kit went quiet
    ui::model.linked = ui::model.phone = false;
    ui::model.meterL = ui::model.meterR = 0;
    recorder::stop();  // nothing more is coming, so save what we have
  }

  recorder::poll();
  app::poll();
  // However recording started or stopped (button, phone, card trouble), catch up here.
  static uint32_t lastState = 0;
  static bool shownCard = false;
  bool rec = recorder::isRecording(), changed = false;
  if (rec != recording) {
    recording = rec;
    changed = true;
    digitalWrite(PIN_RECLED, rec);
    if (!rec) {
      char t[32];
      if (recorder::lastError()[0]) ui::notice(recorder::lastError());
      else { snprintf(t, sizeof t, "Saved %s", recorder::name()); ui::notice(t); }
    }
  }
  if (recorder::cardOk() != shownCard) { shownCard = !shownCard; changed = true; ui::redraw(); }
  if (ui::model.linked && (changed || now - lastState >= 1000)) {
    uint32_t secs = rec ? recorder::seconds() : 0;
    uint8_t st[5] = {(uint8_t)((rec ? tdlink::ST_RECORDING : 0) | (recorder::cardOk() ? tdlink::ST_SD_OK : 0))};
    memcpy(st + 1, &secs, 4);
    linktx::send(tdlink::REC_STATE, st, 5);
    lastState = now;
  }
  ui::poll();

  while (Serial.available()) {
    char c = Serial.read();
    if (c == 's') sdTest();
    if (c == 'D' && !recorder::isRecording()) {  // bench: send the last recording over USB, or the one in the player
      const char* which = flow::now.view == flow::PLAYER ? player::name() : recorder::name();
      File f = SD.open((String("/") + which).c_str());
      static uint8_t b[512];
      Serial.printf("DUMP %s %lu\n", which, (unsigned long)f.size());
      for (int n; f && (n = f.read(b, sizeof b)) > 0; loopAliveAt = millis()) Serial.write(b, n);
      Serial.println("\nEND");
    }
    // bench: stand in for the controls. g/G = SAMPLE down/up, p/P = knob push down/up, < > = turn,
    // m + 6 hex digits = MIDI message
    if (c == 'g' || c == 'G') flow::sample(c == 'g');
    if (c == 'p' || c == 'P') flow::knob(c == 'p');
    if (c == '<' || c == '>') flow::turn(c == '<' ? -1 : 1);
    if (c == 'S') ui::capture();
    if (c == 'u') ui::nextFull();
    if (c == 'F') ui::printFrames();
    if (c == 'i') { watchdog_hw->scratch[3] = 0; Serial.println("crash record cleared"); }
    if (c == 'm') {
      char h[7] = {0};
      Serial.setTimeout(200);
      if (Serial.readBytes(h, 6) == 6) {
        uint32_t v = strtoul(h, nullptr, 16);
        MidiMsg b = {{(uint8_t)(v >> 16), (uint8_t)(v >> 8), (uint8_t)v}};
        linktx::urgent(tdlink::MIDI, b.bytes, 3);
        queue_try_add(&midiQueue, &b);
      }
    }
    if (c == '?' && (watchdog_hw->scratch[3] & 0xFFFF0000) == 0xC4A50000)
      Serial.printf("LAST CRASH core %lu at %08lx from %08lx\n", watchdog_hw->scratch[3] & 1, watchdog_hw->scratch[1], watchdog_hw->scratch[2]);
    if (c == '?') Serial.printf("VIEW %d sel %d edit %d trim %u-%u-%u slots %d files %d play %d %lu/%lu ms %s page %d blips %lu fast %d\n", flow::now.view, flow::now.sel, flow::now.editing,
                                flow::now.from, flow::now.start, flow::now.end, (int)flow::slots.size(), (int)flow::recordings.size(), player::playing(),
                                (unsigned long)player::position(), (unsigned long)player::length(), player::error(), flow::now.page, (unsigned long)blips, player::fast());
    if (c == 'E') { if (fit::on()) fit::print(); else fit::begin(); }  // bench: how much of the screen shows
    if (c == '?' && flow::now.view == flow::PONG) { pong::print(); ui::printFrames(); }
    if (c == '?') Serial.printf("STACK never used: %lu of %lu\n", (unsigned long)stackSpare(), (unsigned long)(STACK_TOP - STACK_LOW));
    if (c == '?') Serial.printf("STATE keys=%d rec=%d card=%d linked=%d phone=%d file=%s secs=%lu lost=%lu recovered=%lu err='%s' heap=%d retries=%lu\n", ui::model.keyboard, recorder::isRecording(),
                                recorder::cardOk(), ui::model.linked, ui::model.phone, recorder::name(), (unsigned long)recorder::seconds(),
                                (unsigned long)recorder::lostBytes(), (unsigned long)recorder::recoveries(), recorder::lastError(), rp2040.getFreeHeap(), (unsigned long)mpkRetries);
    if (c == 'H') { Serial.println("freezing"); for (;;) {} }  // bench: test the freeze guard
    if (c == 'Z') rp2040.reboot();  // bench: like pulling the plug
    if (c == 'R') onPress(buttons[0]);  // bench: same as pressing RECORD
    if (c == 'x') {  // bench: fast-link counters since the last 'x'
      audiorx::Stats a = audiorx::stats();
      static uint32_t since = 0;
      Serial.printf("LINK %lu ms: %lu bytes, %lu audio, %lu status, %lu bad, %lu missing, %lu uart errors, backlog %lu\n",
                    (unsigned long)(now - since), (unsigned long)a.bytes, (unsigned long)a.audio, (unsigned long)a.status,
                    (unsigned long)a.badCrc, (unsigned long)a.gaps, (unsigned long)a.uartErrors, (unsigned long)a.maxBacklog);
      since = now;
      audiorx::clearStats();
    }
    if (c == 'T') {  // bench: how quickly the wire to the Audio Kit changes, and whether the sender is running
      gpio_init(0); gpio_put(0, 0); gpio_set_dir(0, GPIO_OUT); delay(5);
      uint32_t irq = save_and_disable_interrupts();
      gpio_put(0, 1); uint32_t t = time_us_32(); while (!gpio_get(0) && time_us_32() - t < 5000) {}
      uint32_t up = time_us_32() - t; delayMicroseconds(3000);
      gpio_put(0, 0); t = time_us_32(); while (gpio_get(0) && time_us_32() - t < 5000) {}
      uint32_t down = time_us_32() - t;
      restore_interrupts(irq);
      gpio_put(0, 1); gpio_set_function(0, GPIO_FUNC_UART);
      Serial.printf("WIRE up %lu us, down %lu us; uart cr %lx, dma left %lu busy %d\n", (unsigned long)up, (unsigned long)down, (unsigned long)uart_get_hw(uart0)->cr, (unsigned long)dma_channel_hw_addr(8)->transfer_count, dma_channel_is_busy(8));
    }
    if (c == 'w') sdWiring();
    if (c == 'c') screenWiring();
    if (c == 'K') knobRaw();
    if (c == 'W') { delay(900); Serial.println("stalled 900 ms"); }  // bench: as if the card were slow
    if (c == 'Q') audiorx::spoil(3);  // bench: lose 3 packets
    if (c == 'o') recorder::splitSoon();  // bench: change files, as happens every hour
    if (c == 'Y') { if (knobtest::on()) knobtest::next(); else knobtest::begin(PIN_CLK, PIN_DT, PIN_PUSH); }  // bench: selector test on the screen
    if (c == 'f') Serial.printf("BL pin function %d (4 = PWM, 1 = SPI), level %d\n", gpio_get_function(PIN_BL), blLevel);
    if (c == 'l') {  // bench: dim now, without the wait
      lastTouchAt = millis() - DIM_AFTER_MS - 1;
      Serial.println("dimming now; touch any control to brighten");
    }
    if (c == 'v') { inverted = !inverted; screen::wait(); tft.invertDisplay(inverted); Serial.printf("inversion %s\n", inverted ? "on" : "off"); }
    if (c == 'r') { rotation = (rotation + 2) % 4; screen::wait(); tft.setRotation(rotation); ui::redraw(); Serial.printf("rotation %d\n", rotation); }
  }
  delay(1);
}
