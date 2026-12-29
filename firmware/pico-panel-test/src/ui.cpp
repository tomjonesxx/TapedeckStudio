#include "ui.h"
#include <Arduino.h>
#include <math.h>
#include "cassette.h"
#include "pen.h"
#include "halves_art.h"
#include "audio_link.h"
#include "link_protocol.h"
#include "flow.h"
#include "fit.h"
#include "knobtest.h"
#include "pong.h"
#include "player.h"
#include "recorder.h"
#include "screen.h"

namespace ui {

using namespace screen;
Model model;

namespace {

constexpr int TOP_H = 44, MID_H = 144, BAR_H = 24;
static_assert(TOP_H + MID_H + BAR_H == SEEN_END - SEEN_TOP && MID_H <= STRIP && MID_H == pong::H);
constexpr int TOP_Y = SEEN_TOP, MID_Y = TOP_Y + TOP_H, BAR_Y = MID_Y + MID_H;
GFXcanvas8& g = strip;

// ---------- Loudness history: one value every 512 samples (11.6 ms) ----------
constexpr int FRAMES_PER_LEVEL = 512;
constexpr uint32_t QUEUE = 256;
volatile uint16_t queued[QUEUE];
volatile uint32_t levelsIn = 0;
uint32_t levelsOut = 0;

uint8_t live[W] = {0};                          // scaled for drawing, a circle
int liveAt = 0;                                 // oldest

bool wasRecording = false;

uint8_t sampleWave[300], shapes[audiolink::MAX_SLOTS * audiolink::SHAPE_BYTES];
int shapeBytes = 0;
char played[32] = "", noticeText[32] = "";
uint32_t playedAt = 0, noticeUntil = 0;
bool topDirty = true, midDirty = true, barDirty = true, edgesDirty = true;

// Quiet sounds would be invisible on a straight scale.
// Height of the waveform for a peak. Starts above LINEIN's own noise (peaks up to about 90 with nothing
// playing), so silence is a clean line. Only the picture: recordings aren't touched.
constexpr int QUIET = 200;
uint8_t scaled(uint16_t peak) { return (uint8_t)(255 * powf(max(0, min<int>(peak, 32767) - QUIET) / (32767.0f - QUIET), 0.6f)); }

void readLevels() {
  uint32_t in = levelsIn;
  if (in - levelsOut > QUEUE) levelsOut = in - QUEUE;
  while (levelsOut != in) {
    uint8_t v = scaled(queued[levelsOut++ % QUEUE]);
    live[liveAt] = v;
    liveAt = (liveAt + 1) % W;
  }
}

// ---------- Drawing helpers ----------
void text(int x, int y, int size, uint8_t colour, const char* s) {
  g.setTextSize(size);
  g.setTextColor(colour);
  g.setCursor(x, y);
  g.print(s);
}
int width(const char* s, int size) { return (int)strlen(s) * 6 * size - size; }
void textRight(int x, int y, int size, uint8_t colour, const char* s) { text(x - width(s, size), y, size, colour, s); }
void textMiddle(int y, int size, uint8_t colour, const char* s) { text((W - width(s, size)) / 2, y, size, colour, s); }

using pen::width, pen::write, pen::writeRight, pen::writeMiddle;

void drawLive(int middle, int half, uint8_t colour) {
  g.drawFastHLine(0, middle, W, art::FAINT);
  for (int x = 0; x < W; x++) {
    int h = live[(liveAt + x) % W] * half / 255;
    if (h) g.drawFastVLine(x, middle - h, h * 2 + 1, colour);
  }
}

bool badNews() { return strncmp(noticeText, "Saved ", 6) && strncmp(noticeText, "Samples saved", 13) && strncmp(noticeText, "Saving", 6); }

void clock(char* out, size_t n, uint32_t s) {
  if (s >= 3600) snprintf(out, n, "%lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  else snprintf(out, n, "%lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60));
}
void lengthText(char* out, size_t n, int ms) { snprintf(out, n, "%d.%02ds", ms / 1000, ms % 1000 / 10); }
void noEnding(char* name) { int n = strlen(name); if (n > 4 && !strcasecmp(name + n - 4, ".wav")) name[n - 4] = 0; }

// ---------- Top: the stripes and the title, like the card in a cassette case ----------
void drawTop() {
  g.fillRect(0, 0, W, TOP_H, art::PAPER);
  const uint8_t stripes[] = {art::RED, art::ORANGE, art::YELLOW, art::TEAL};
  for (int i = 0; i < 4; i++) g.fillRect(0, i * 2, W, 2, stripes[i]);
  const auto& n = flow::now;
  char title[40] = "", right[32] = "";
  switch (n.view) {
    case flow::RECORDINGS:
      strcpy(title, "Recordings");
      if (n.loading) strcpy(right, "Reading the card..."); else snprintf(right, sizeof right, "%d on the card", (int)flow::recordings.size());
      break;
    case flow::PLAYER: snprintf(title, sizeof title, "%s", player::name()); noEnding(title); break;
    case flow::SAMPLING: strcpy(title, "Recording a sample"); break;
    case flow::TRIM: strcpy(title, "Trim"); lengthText(right, sizeof right, n.end - n.start); strcat(right, " long"); break;
    case flow::ASSIGN: strcpy(title, "Tap a pad or press a key"); break;
    case flow::MOVE: snprintf(title, sizeof title, "Move %s to...", flow::slotLabel(flow::current.kind, flow::current.note)); break;
    case flow::MESSAGE: strcpy(title, n.good ? "All done" : "Hold on"); break;
    case flow::SLOTS: strcpy(title, "Samples"); if (!flow::slots.empty()) strcpy(right, "Hit one to find it"); break;
    case flow::SLOT: strcpy(title, flow::slotLabel(flow::current.kind, flow::current.note)); lengthText(right, sizeof right, flow::current.ms); break;
    case flow::KNOB_TEST: strcpy(title, "Selector test"); break;
    case flow::PONG: strcpy(title, "Pong"); break;
    default: break;
  }
  int edge = 304;
  if (recorder::isRecording()) {                 // always in sight
    clock(right, sizeof right, recorder::seconds());
    edge -= width(art::ROW, right);
    write(art::ROW, edge, 33, art::RED_ON, right);
    edge -= 11;
    g.fillCircle(edge, 27, 5, art::RED);
    edge -= 5;
  } else {
    edge -= width(art::SMALL, right);
    write(art::SMALL, edge, 33, art::DIM_ON, right);
  }
  const art::Font& f = width(art::NAME, title) <= edge - 26 ? art::NAME : art::ROW;
  pen::shorten(f, title, edge - 26);
  write(f, 16, 34, art::INK_ON, title);
}

// ---------- Middle: lists and buttons. Whatever the selector is on is solid ink ----------
constexpr int ROW_H = 22, FOOT_Y = 117, FOOT_H = 24;

void paper() { g.fillRect(0, 0, W, MID_H, art::PAPER); }

// Clears what's inside it.
void outline(int x, int y, int w, int h, int thick, uint8_t c) {
  g.fillRoundRect(x, y, w, h, 5, c);
  g.fillRoundRect(x + thick, y + thick, w - 2 * thick, h - 2 * thick, max(5 - thick, 1), art::PAPER);
}

void button(int x, int w, int y, int h, const char* t, bool on, bool lit = false) {
  if (on) g.fillRoundRect(x, y, w, h, 5, art::INK); else outline(x, y, w, h, lit ? 2 : 1, lit ? art::TEAL : art::GREY);
  writeMiddle(art::ROW, x + w / 2, y + h / 2 + 6, on ? art::PAPER_ON : lit ? art::TEAL_ON : art::INK_ON, t);
}

// The way back: always the last thing on the screen, bottom right.
void backArrow(bool on, int y = FOOT_Y, int h = FOOT_H) {
  const int x = 260, w = 44, mid = y + h / 2;
  if (on) g.fillRoundRect(x, y, w, h, 5, art::INK); else outline(x, y, w, h, 1, art::GREY);
  uint8_t c = on ? art::PAPER : art::INK;
  g.fillTriangle(x + 9, mid, x + 18, mid - 6, x + 18, mid + 6, c);
  g.fillRect(x + 18, mid - 1, 17, 3, c);
}

void drawRow(int i, bool on, char* left, const char* right) {
  int y = i * ROW_H;
  if (on) g.fillRoundRect(8, y, W - 16, ROW_H - 1, 5, art::INK);
  else g.drawFastHLine(16, y + ROW_H - 1, W - 32, art::FAINT);
  pen::shorten(art::ROW, left, 280 - width(art::ROW, right));
  write(art::ROW, 16, y + 18, on ? art::PAPER_ON : art::INK_ON, left);
  writeRight(art::ROW, 304, y + 18, on ? art::PAPER_ON : art::DIM_ON, right);
}

// One page of a list. row(i, left, right) gives the text for row i.
template <typename F> void drawList(F row) {
  flow::Page p = flow::page();
  int at;
  flow::Pick pick = flow::picked(at);
  for (int i = 0; i < p.rows; i++) {
    char left[40] = "", right[16] = "";
    row(p.first + i, left, right);
    drawRow(i, pick == flow::ROW && at == p.first + i, left, right);
  }
  if (p.pages > 1) {
    if (p.prev) button(16, 66, FOOT_Y, FOOT_H, "Prev", pick == flow::PREV);
    if (p.next) button(90, 66, FOOT_Y, FOOT_H, "Next", pick == flow::NEXT);
    char t[20];
    snprintf(t, sizeof t, "Page %d of %d", flow::now.page + 1, p.pages);
    writeMiddle(art::SMALL, 208, FOOT_Y + 17, art::DIM_ON, t);
  }
  backArrow(pick == flow::BACK);
}

void drawRecordings() {
  drawList([](int i, char* left, char* right) {
    const auto& r = flow::recordings[i];
    snprintf(left, 40, "%s", r.name.c_str());
    noEnding(left);
    clock(right, 16, r.seconds);
  });
  if (flow::recordings.empty() && !flow::now.loading) writeMiddle(art::NAME, W / 2, 62, art::INK_ON, "No recordings yet");
}

void drawPlayer() {
  const int X = 16, Y = 4, WW = 288, HH = 74, MID = Y + HH / 2;
  uint32_t len = max<uint32_t>(player::length(), 1), at = min(player::position(), len);
  int head = (uint64_t)at * (WW - 1) / len;
  const auto& n = flow::now;
  if (n.sel == 0) outline(X - 4, Y - 4, WW + 8, HH + 8, n.editing ? 4 : 2, art::INK);
  g.fillRect(X, Y, WW, HH, art::PANEL);
  for (int x = 0; x < WW; x++) {
    int from = x * 300 / WW;
    if (from >= player::waveReady()) break;
    int h = max(1, player::wave()[from] * (HH / 2 - 4) / 255);
    g.drawFastVLine(X + x, MID - h, h * 2, x < head ? art::TEAL : art::GREY);
  }
  g.fillRect(X + min(head, WW - 3), Y, 3, HH, n.editing ? art::RED : art::INK);
  char a[12], b[12], t[32];
  clock(a, sizeof a, at / 1000); clock(b, sizeof b, len / 1000);
  snprintf(t, sizeof t, "%s / %s", a, b);
  write(art::NAME, 16, 107, art::INK_ON, t);
  if (player::error()[0]) writeRight(art::SMALL, 304, 105, art::RED_ON, player::error());
  else if (n.sel == 0) writeRight(art::SMALL, 304, 105, art::DIM_ON, n.editing ? "Turn to move through it" : "Click to move through it");
  button(16, 130, FOOT_Y, FOOT_H, player::playing() ? "Pause" : "Play", n.sel == 1);
  button(154, 98, FOOT_Y, FOOT_H, "2x", n.sel == 2, player::fast());
  if (n.sel == 2 && player::fast()) g.fillCircle(232, FOOT_Y + FOOT_H / 2, 4, art::TEAL);
  backArrow(n.sel == 3);
}

// ---------- Middle: sampler ----------
void drawSampling() {
  uint32_t ms = min<uint32_t>(millis() - flow::now.samplingSince, 5000);
  drawLive(48, 42, art::TEAL);
  g.fillRoundRect(16, 100, 288, 8, 4, art::PANEL);
  if (int w = 288 * ms / 5000; w > 8) g.fillRoundRect(16, 100, w, 8, 4, art::RED);
  char t[24];
  snprintf(t, sizeof t, "%d.%d s left", (int)(5000 - ms) / 1000, (int)(5000 - ms) % 1000 / 100);
  write(art::NAME, 16, 135, art::INK_ON, t);
  writeRight(art::SMALL, 304, 134, art::DIM_ON, "Press SAMPLE to stop");
}

void trimBox(int x, int w, const char* label, int ms, bool on, bool editing) {
  const int y = 82, h = 40;
  bool solid = editing || (on && ms < 0);
  if (solid) g.fillRoundRect(x, y, w, h, 5, art::INK); else outline(x, y, w, h, on ? 3 : 1, on ? art::INK : art::GREY);
  int ink = solid ? art::PAPER_ON : art::INK_ON;
  if (ms < 0) { writeMiddle(art::NAME, x + w / 2, y + 28, ink, label); return; }
  char t[12];
  lengthText(t, sizeof t, ms);
  write(art::SMALL, x + 10, y + 15, solid ? art::PAPER_ON : art::DIM_ON, label);
  write(art::ROW, x + 10, y + 35, ink, t);
}

void drawTrim() {
  const auto& n = flow::now;
  const int X = 16, Y = 2, WW = 288, HH = 74, MID = Y + HH / 2;
  int span = max(5000 - n.from, 1);              // only the part that was recorded, across the whole width
  int a = constrain((n.start - n.from) * WW / span, 0, WW - 3), b = constrain((n.end - n.from) * WW / span, a + 3, WW);
  g.fillRect(X, Y, WW, HH, art::PANEL);
  g.fillRect(X + a, Y, b - a, HH, art::CHOSEN);
  for (int x = 0; x < WW; x++) {
    int h = max(1, sampleWave[min(299, (n.from + x * span / WW) * 300 / 5000)] * (HH / 2 - 4) / 255);
    g.drawFastVLine(X + x, MID - h, h * 2, x >= a && x < b ? art::TEAL : art::GREY);
  }
  uint8_t ca = n.sel == 0 ? art::RED : art::INK, cb = n.sel == 1 ? art::RED : art::INK;
  int l = X + a, r = X + b;
  g.fillRect(l, Y, 3, HH, ca);
  g.fillTriangle(l, Y, l + 10, Y, l, Y + 10, ca);
  g.fillRect(r - 3, Y, 3, HH, cb);
  g.fillTriangle(r - 1, Y + HH - 1, r - 11, Y + HH - 1, r - 1, Y + HH - 11, cb);
  trimBox(16, 78, "Start", n.start - n.from, n.sel == 0, n.editing && n.sel == 0);
  trimBox(100, 78, "End", n.end - n.from, n.sel == 1, n.editing && n.sel == 1);
  trimBox(184, 70, "Done", -1, n.sel == 2, false);
  backArrow(n.sel == 3, 82, 40);
  writeMiddle(art::SMALL, W / 2, 138, art::DIM_ON, n.editing ? "Turn to move it, click when it's right" : "Turn to choose, click to change. Keys play it");
}

// Where the MPK's pads are, and the notes they send: bank A then bank B, each with pads 5-8 above 1-4.
constexpr uint8_t PAD_NOTES[2][8] = {{40, 41, 42, 43, 36, 37, 38, 39}, {48, 49, 50, 51, 44, 45, 46, 47}};
int padBank = 0;                                 // the last one played

const uint8_t* shapeOf(uint8_t kind, int note) {  // note -1: any
  for (int i = 0; i + (int)audiolink::SHAPE_BYTES <= shapeBytes; i += audiolink::SHAPE_BYTES)
    if (shapes[i] == kind && (note < 0 || shapes[i + 1] == note)) return shapes + i + 2;
  return nullptr;
}

// The pads as they are on the MPK. Taken ones have their sound on them; the free ones glow gently.
void drawAssign() {
  static const uint8_t colours[] = {art::RED, art::ORANGE, art::YELLOW, art::TEAL};
  int glow = art::TEAL_ON + 9 + (int)(6 * sinf(millis() / 260.0f));
  for (int p = 0; p < 8; p++) {
    int x = 16 + p % 4 * 73 + (p % 4) / 2, y = 2 + p / 4 * 51, note = PAD_NOTES[padBank][p];
    if (const uint8_t* shape = shapeOf(tdlink::KIND_PAD, note)) {
      bool moving = flow::now.view == flow::MOVE && flow::current.kind == tdlink::KIND_PAD && flow::current.note == note;
      g.fillRoundRect(x, y + 3, 67, 43, 7, art::INK);
      g.fillRoundRect(x, y, 67, 43, 7, colours[p % 4]);
      if (moving) for (int i = 0; i < 3; i++) g.drawRoundRect(x + i, y + i, 67 - 2 * i, 43 - 2 * i, 7 - i, art::INK);
      uint8_t c = p % 4 == 2 ? art::INK : art::PAPER;
      for (int i = 0; i < (int)audiolink::SHAPE; i++) { int h = max(1, shape[i] * 14 / 255); g.fillRect(x + 9 + i * 2, y + 21 - h, 1, h * 2, c); }
    } else {
      g.fillRoundRect(x, y, 67, 46, 7, glow);
      g.fillRoundRect(x + 2, y + 2, 63, 42, 5, art::PANEL);
      g.fillRect(x + 27, y + 22, 13, 3, glow);
      g.fillRect(x + 32, y + 17, 3, 13, glow);
    }
  }
  bool taken = shapeOf(tdlink::KIND_KEY, -1);
  for (int i = 0; i < 15; i++) {
    int x = 16 + i * 96 / 5, w = 18;
    g.fillRect(x, 107, w, 29, art::GREY);
    g.fillRect(x + 1, 108, w - 2, 27, taken ? art::TEAL_ON + 6 : art::PAPER);
  }
  for (int i : {0, 1, 3, 4, 5, 7, 8, 10, 11, 12}) g.fillRect(16 + (i + 1) * 96 / 5 - 6, 107, 10, 17, art::INK);
}

void drawMessage() {
  const auto& n = flow::now;
  char m[40];
  strcpy(m, n.message);
  const art::Font& f = width(art::TIME, m) <= 268 ? art::TIME : art::ROW;
  outline(16, 16, 288, 100, 3, n.good ? art::TEAL : art::RED);
  writeMiddle(f, W / 2, n.detail[0] ? 62 : 76, n.good ? art::TEAL_ON : art::RED_ON, m);
  writeMiddle(art::SMALL, W / 2, 92, art::INK_ON, n.detail);
}

void drawSlots() {
  drawList([](int i, char* left, char* right) {
    const auto& s = flow::slots[i];
    strcpy(left, flow::slotLabel(s.kind, s.note));
    lengthText(right, 16, s.ms);
  });
  if (!flow::slots.empty()) return;
  writeMiddle(art::NAME, W / 2, 40, art::INK_ON, "Nothing assigned yet");
  writeMiddle(art::SMALL, W / 2, 70, art::TEAL_ON, "Tap SAMPLE to take the last 5 seconds");
  writeMiddle(art::SMALL, W / 2, 90, art::TEAL_ON, "Hold SAMPLE to record the next 5");
}

void drawSlot() {
  static const char* names[] = {"Play it", "Move it", "Delete it"};
  for (int i = 0; i < 3; i++) {
    char left[32];
    strcpy(left, i == 2 && flow::now.sure ? "Click again to delete" : names[i]);
    drawRow(i, flow::now.sel == i, left, "");
  }
  backArrow(flow::now.sel == 3);
}

// ---------- Middle: tests and Pong, in plain letters on black ----------
void title(const char* t, uint8_t colour = TEAL) {
  g.fillRect(0, 0, W, MID_H, BLACK);
  text(10, 4, 2, colour, t);
}

void count(int x, const char* label, int n, uint8_t colour) {
  char t[8];
  snprintf(t, sizeof t, "%d", n);
  text(x + (76 - width(t, 4)) / 2, 48, 4, colour, t);
  text(x + (76 - width(label, 1)) / 2, 84, 1, DIM, label);
}

void drawKnobTest() {
  using namespace knobtest;
  static const char* asks[] = {"Turn RIGHT 10 clicks", "Turn LEFT 10 clicks", "Twist fast, both ways", "Press 5 times"};
  static const char* hints[] = {"Slowly, and don't press it", "Slowly, and don't press it", "For about 5 seconds, and don't press it", "Don't turn it"};
  char t[48];
  if (step == 0) {
    title("SELECTOR TEST");
    textMiddle(40, 2, WHITE, "4 short steps");
    textMiddle(70, 1, TEAL, "Do what each screen says, then press SAMPLE");
    textMiddle(108, 2, AMBER, "Press SAMPLE to start");
    return;
  }
  if (step > STEPS) {
    title("RESULTS");
    static const char* names[] = {"Right", "Left", "Fast", "Press"};
    for (int i = 0; i < STEPS; i++) {
      const Result& r = results[i];
      int y = 27 + i * 24;
      text(10, y, 2, WHITE, names[i]);
      snprintf(t, sizeof t, "right %d  left %d  clicks %d", r.right, r.left, r.clicks);
      text(84, y + 4, 1, DIM, t);
      textRight(W - 10, y, 2, good(i) ? GREEN : AMBER, good(i) ? "OK" : "BAD");
    }
    textMiddle(128, 1, AMBER, "Press SAMPLE to finish");
    return;
  }
  const Result& r = results[step - 1];
  snprintf(t, sizeof t, "%d of %d", step, STEPS);
  title(asks[step - 1], WHITE);
  textRight(W - 10, 9, 1, DIM, t);
  textMiddle(28, 1, TEAL, hints[step - 1]);
  bool press = step == 4;
  count(10, "left", r.left, r.left && (press || step == 1) ? AMBER : WHITE);
  count(86, "right", r.right, r.right && (press || step == 2) ? AMBER : WHITE);
  count(162, "clicks", r.clicks, r.clicks && !press ? AMBER : WHITE);
  count(238, "ignored blips", r.blips, r.blips ? AMBER : WHITE);
  static const char* wires[] = {"Turn A", "Turn B", "Push"};
  for (int i = 0; i < 3; i++) {               // lit while that contact is touching
    int x = 40 + i * 90;
    if (level(i)) g.drawCircle(x, 109, 5, DIM); else g.fillCircle(x, 109, 5, GREEN);
    text(x + 10, 106, 1, DIM, wires[i]);
  }
  textMiddle(128, 1, AMBER, "Press SAMPLE when done");
}

uint32_t frames = 0;

bool ballOn() { return millis() / 150 % 2; }

void drawPong() {
  using pong::LEFT_X, pong::RIGHT_X, pong::PADDLE_W, pong::PADDLE_H, pong::BALL;
  using pong::WAITING, pong::SERVING, pong::PLAYING, pong::OVER;
  const pong::State& n = pong::now;
  g.fillRect(0, 0, W, MID_H, BLACK);
  for (int y = 2; y < MID_H; y += 12) g.fillRect(W / 2 - 1, y, 2, 6, DIM);
  char t[8];
  for (int i = 0; i < 2; i++) {
    snprintf(t, sizeof t, "%d", n.score[i]);
    text(i ? W / 2 + 28 : W / 2 - 28 - width(t, 4), 8, 4, DIM, t);
  }
  g.fillRect(LEFT_X, (int)n.paddle[0], PADDLE_W, PADDLE_H, WHITE);
  g.fillRect(RIGHT_X, (int)n.paddle[1], PADDLE_W, PADDLE_H, WHITE);
  if (n.stage == PLAYING || (n.stage == SERVING && ballOn())) g.fillRect((int)n.x, (int)n.y, BALL, BALL, WHITE);
  if (n.stage == WAITING) {
    g.fillRect(40, 38, 240, 88, BLACK);
    textMiddle(40, 4, WHITE, "PONG");
    textMiddle(78, 1, TEAL, !n.joined[0] ? "Turn an MPK knob to join" : !n.joined[1] ? "Player 2: turn another knob to join" : "Both players in");
    textMiddle(92, 1, DIM, n.joined[1] ? "Left against right" : "Or play against the computer");
    textMiddle(112, 1, AMBER, "Tap a pad to start");
  }
  if (n.stage == OVER) {
    g.fillRect(40, 50, 240, 64, BLACK);
    textMiddle(54, 3, GREEN, n.score[0] > n.score[1] ? (n.joined[1] ? "LEFT WINS" : "YOU WIN!") : (n.joined[1] ? "RIGHT WINS" : "I WIN!"));
    textMiddle(94, 1, AMBER, "Tap a pad to play again");
  }
}

// Sending the whole middle takes too long for a game, so between points only what moved is sent.
void showPong(bool all) {
  using namespace pong;
  struct Box { int x, y, w, h; };
  static Box shown[3];
  static int was = -1;
  const State& n = pong::now;
  bool ball = n.stage == PLAYING || (n.stage == SERVING && ballOn());
  Box box[3] = {{LEFT_X, (int)n.paddle[0], PADDLE_W, PADDLE_H}, {RIGHT_X, (int)n.paddle[1], PADDLE_W, PADDLE_H}, {(int)n.x, (int)n.y, ball ? BALL : 0, BALL}};
  int look = ((n.stage == WAITING ? 1 : n.stage == OVER ? 2 : 0) << 12) | (n.joined[0] << 11) | (n.joined[1] << 10) | (n.score[0] << 5) | n.score[1];
  drawPong();
  if (all || look != was) screen::show(MID_Y, MID_H);
  else for (int i = 0; i < 3; i++) {
    Box a = shown[i], b = box[i];
    if (!memcmp(&a, &b, sizeof a)) continue;
    if (!a.w) a = b;
    if (!b.w) b = a;
    int x0 = max(0, min(a.x, b.x)), x1 = min(screen::W, max(a.x + a.w, b.x + b.w)), y0 = max(0, min(a.y, b.y)), y1 = min(MID_H, max(a.y + a.h, b.y + b.h));
    if (x1 > x0 && y1 > y0) screen::showPart(MID_Y, x0, y0, x1 - x0, y1 - y0);
  }
  memcpy(shown, box, sizeof box);
  was = look;
}

void drawMiddle() {
  if (flow::now.view != flow::PONG && flow::now.view != flow::KNOB_TEST) paper();
  switch (flow::now.view) {
    case flow::HOME: break;                        // the cassette
    case flow::RECORDINGS: drawRecordings(); break;
    case flow::PLAYER: drawPlayer(); break;
    case flow::SAMPLING: drawSampling(); break;
    case flow::TRIM: drawTrim(); break;
    case flow::ASSIGN: drawAssign(); break;
    case flow::MOVE: drawAssign(); break;
    case flow::MESSAGE: drawMessage(); break;
    case flow::SLOTS: drawSlots(); break;
    case flow::SLOT: drawSlot(); break;
    case flow::KNOB_TEST: drawKnobTest(); break;
    case flow::PONG: drawPong(); break;
    case flow::FIT: break;                         // has the whole screen: drawFit
  }
}

// ---------- The whole screen: finding the edges of the case (fit.h) ----------
void drawFit(int y0) {                          // the part of the screen that starts at row y0
  using namespace fit;
  static const char* names[] = {"TOP", "BOTTOM", "LEFT", "RIGHT", "ALL DONE"};
  const Box& b = fit::box;
  int w = b.right - b.left, h = b.bottom - b.top;
  g.fillRect(0, 0, W, STRIP, RED);
  g.fillRect(b.left, b.top - y0, w, h, BLACK);
  g.drawRect(b.left, b.top - y0, w, h, edge == DONE ? GREEN : DIM);
  if (edge == TOP) g.fillRect(b.left, b.top - y0, w, 2, AMBER);
  if (edge == BOTTOM) g.fillRect(b.left, b.bottom - 2 - y0, w, 2, AMBER);
  if (edge == LEFT) g.fillRect(b.left, b.top - y0, 2, h, AMBER);
  if (edge == RIGHT) g.fillRect(b.right - 2, b.top - y0, 2, h, AMBER);
  textMiddle(64 - y0, 3, edge == DONE ? GREEN : AMBER, names[edge]);
  char t[48];
  if (edge == DONE) {
    snprintf(t, sizeof t, "%d x %d", w, h);
    textMiddle(100 - y0, 2, WHITE, t);
    textMiddle(136 - y0, 1, WHITE, "You should see a green line on all four sides");
    textMiddle(156 - y0, 1, WHITE, "Press SAMPLE to finish");
    textMiddle(170 - y0, 1, DIM, "Or push the selector to go round again");
    return;
  }
  textMiddle(98 - y0, 1, WHITE, "Turn the selector until the red has gone");
  textMiddle(112 - y0, 1, WHITE, "and you can just see the yellow line");
  textMiddle(136 - y0, 1, TEAL, edge < LEFT ? "Right = down    Left = up" : "Right = right    Left = left");
  textMiddle(160 - y0, 1, WHITE, "Then push the selector");
  snprintf(t, sizeof t, "%d of 4", edge + 1);
  textMiddle(176 - y0, 1, DIM, t);
}

// ---------- The main screen while recording: the cassette ----------
static_assert(cassette::LABEL_H + cassette::REELS_H == SEEN_END - SEEN_TOP);
constexpr int REELS_Y = SEEN_TOP + cassette::LABEL_H;

uint32_t reelsMs = 0;                            // bench: how long the whole lower half took to draw
constexpr int NO_CARD = -2;
int pretendFull = -1;                            // bench: percent

bool showCassette() { return flow::now.view == flow::HOME && recorder::isRecording(); }
bool showHalves() { return flow::now.view == flow::HOME && !recorder::isRecording(); }
uint8_t loudest() { return max(model.meterL, model.meterR); }

bool cardIn() { return recorder::cardOk() && pretendFull != NO_CARD; }
bool timeLeft(char* out, size_t n) {              // true when it's running out
  int64_t space = cardIn() ? recorder::freeBytes() : -1;
  uint32_t mins = max<int64_t>(space, 0) / (44100 * 4) / 60;
  *out = 0;
  if (space >= 0) snprintf(out, n, mins >= 120 ? "%lu h left" : "%lu min left", (unsigned long)(mins >= 120 ? mins / 60 : mins));
  return space >= 0 && mins < 30;
}

void drawLabel() {
  char name[24], time[12], left[24];
  bool low = timeLeft(left, sizeof left), news = noticeText[0];
  snprintf(name, sizeof name, "%s", recorder::name());
  noEnding(name);
  uint32_t s = recorder::seconds();
  snprintf(time, sizeof time, "%02lu:%02lu:%02lu", (unsigned long)(s / 3600), (unsigned long)(s / 60 % 60), (unsigned long)(s % 60));
  cassette::label({name, time, news ? noticeText : "Recording", left, true, news && badNews(), low, flow::now.sel == 1 ? "Click for recordings" : nullptr}, loudest());
}

void drawReels() { cassette::reels(flow::now.sel == 2 ? "Click for samples" : nullptr); }

// ---------- The main screen otherwise: two big choices (halves_art.h) ----------
// In two pieces, because it's taller than the strip: the heading with the first rows of the picture, then the rest.
constexpr int HEAD_H = 49, UPPER = 19, LOWER = halves::HEIGHT - UPPER;
static_assert(HEAD_H + halves::HEIGHT == SEEN_END - SEEN_TOP && LOWER <= STRIP);
int half = 0;                                    // which picture: 0 = Recordings chosen ... 4 = Samples chosen

bool halvesDue = false;                          // all of it needs sending

void drawHead() {
  g.fillRect(0, 0, W, HEAD_H, art::PAPER);
  char title[48] = "Ready to record", left[24];
  bool low = timeLeft(left, sizeof left), alarm = false;
  if (noticeText[0]) { strlcpy(title, noticeText, sizeof title); alarm = badNews(); noEnding(title); }
  else if (!model.linked) { strcpy(title, "Audio Kit not connected"); alarm = true; }
  else if (!cardIn()) { strcpy(title, "Put an SD card in"); alarm = true; }
  int room = 278 - width(art::SMALL, left);
  const art::Font& f = width(art::NAME, title) <= room ? art::NAME : width(art::ROW, title) <= room ? art::ROW : art::SMALL;
  pen::shorten(f, title, room);
  write(f, 16, 34, alarm ? art::RED_ON : art::INK_ON, title);
  writeRight(art::SMALL, 304, 33, low ? art::RED_ON : art::DIM_ON, left);
  cassette::line(loudest());
}
void drawUpper() { memcpy(g.getBuffer() + HEAD_H * W, halves::pictures[half], UPPER * W); }
void drawLower() { memcpy(g.getBuffer(), halves::pictures[half] + UPPER * W, LOWER * W); }

void pollHalves(bool fresh) {
  static uint32_t headAt = 0, lineAt = 0, movedAt = 0;
  static int lowerDue = 0;
  static uint8_t level = 0;
  uint32_t now = millis();
  int aim = flow::now.sel == 2 ? halves::PICTURES - 1 : 0;
  if (fresh) half = aim;                         // it only slides while you watch
  if (lowerDue) { lowerDue = 0; drawLower(); show(SEEN_TOP + HEAD_H + UPPER, LOWER); return; }
  if (fresh || midDirty) {
    if (fresh) topDirty = midDirty = barDirty = false;
    midDirty = false;
    if (fresh || half == aim) {
      drawHead();
      drawUpper();
      lowerDue = fresh;
      show(SEEN_TOP, HEAD_H + UPPER);
      return;
    }
  }
  if (half != aim) {
    if (now - movedAt < 30) return;
    movedAt = now;
    half += aim > half ? 1 : -1;
    drawUpper();
    lowerDue = 1;
    showPart(SEEN_TOP, 0, HEAD_H, W, UPPER);
    frames++;
    return;
  }
  if (topDirty || barDirty || now - headAt >= 1000) {
    topDirty = barDirty = false;
    headAt = now;
    level = loudest();
    drawHead();
    show(SEEN_TOP, HEAD_H);
  } else if (level != loudest() && now - lineAt >= 25) {
    lineAt = now;
    level = loudest();
    cassette::line(level);
    showPart(SEEN_TOP, cassette::LINE_X, cassette::LINE_Y, cassette::LINE_W, cassette::LINE_H);
  }
}

bool fillCassette() {
  if (pretendFull >= 0) return cassette::fill(pretendFull / 100.0f);
  int64_t all = recorder::cardBytes(), space = recorder::freeBytes();
  return all > 0 && space >= 0 && cassette::fill(1 - (float)space / all);
}

// Only what moves is sent, except when the writing or the amount of tape changes.
void pollCassette(bool fresh) {
  using namespace cassette;
  static uint32_t movedAt = 0, second = 0, labelAt = 0;
  static bool reelsDue = false, moving = false;
  static uint8_t level = 0;
  uint32_t now = millis(), s = recorder::seconds();
  if (fresh || midDirty || fillCassette()) reelsDue = true;
  if (topDirty || barDirty || midDirty || s != second || now - labelAt >= 1000) {
    topDirty = barDirty = midDirty = false;
    second = s;
    labelAt = now;
    level = loudest();
    drawLabel();
    show(SEEN_TOP, LABEL_H);
  } else if (reelsDue) {
    reelsDue = false;
    drawReels();
    reelsMs = millis() - now;
    show(REELS_Y, REELS_H);
  } else if (now - movedAt >= 25) {
    moving = turn(min<uint32_t>(now - movedAt, 200), true);
    movedAt = now;
    if (moving) {
      hubs();
      showPart(REELS_Y, HUB_LX, HUB_Y, HUB, HUB);
      showPart(REELS_Y, HUB_RX, HUB_Y, HUB, HUB);
      frames++;
    }
    if (level != loudest()) {
      level = loudest();
      wait();
      line(level);
      showPart(SEEN_TOP, LINE_X, LINE_Y, LINE_W, LINE_H);
    }
  }
}

// ---------- Bottom: what's connected, and news ----------
void drawBar() {
  g.fillRect(0, 0, W, BAR_H, art::PAPER);
  if (!noticeText[0] && (flow::now.view == flow::ASSIGN || flow::now.view == flow::MOVE)) {
    write(art::SMALL, 16, 17, art::DIM_ON, shapeOf(tdlink::KIND_KEY, -1) ? "A key replaces what's on the keys" : "A key puts it on all the keys");
    backArrow(true, 0, 22);
    return;
  }
  const char* s = noticeText[0] ? noticeText : !model.linked ? "Audio Kit not connected" : millis() - playedAt < 2000 ? played : "";
  if (width(art::SMALL, s) < 170) {
    int x = 21;
    for (auto [name, on] : {std::pair{"MPK", model.keyboard}, std::pair{"Phone", model.phone}}) {
      if (on) g.fillCircle(x, 12, 4, art::TEAL); else g.drawCircle(x, 12, 4, art::INK_ON + 8);
      write(art::SMALL, x + 10, 17, art::INK_ON, name);
      x += 28 + width(art::SMALL, name);
    }
  }
  writeRight(art::SMALL, 304, 17, noticeText[0] ? (badNews() ? art::RED_ON : art::INK_ON) : model.linked ? art::INK_ON : art::RED_ON, s);
}

}  // namespace

void onAudio(const uint8_t* data, size_t len) {
  static int peak = 0, frames = 0;
  const int16_t* s = (const int16_t*)data;
  for (size_t i = 0; i < len / 2; i++) { int v = abs(s[i]); if (v > peak) peak = v; }
  frames += len / 4;
  if (frames < FRAMES_PER_LEVEL) return;
  queued[levelsIn % QUEUE] = peak;
  levelsIn = levelsIn + 1;
  peak = frames = 0;
}

void shapesChanged(const uint8_t* p, int n) { memcpy(shapes, p, n); shapeBytes = n; midDirty = barDirty = true; }
void padPlayed(uint8_t note) {
  for (int b = 0; b < 2; b++) for (uint8_t n : PAD_NOTES[b]) if (n == note) padBank = b;
}
void waveChanged(const uint8_t wave[300]) { memcpy(sampleWave, wave, sizeof sampleWave); midDirty = true; }

void lastPlayed(const char* t) { snprintf(played, sizeof played, "%s", t); playedAt = millis(); barDirty = true; }
void notice(const char* t) { snprintf(noticeText, sizeof noticeText, "%s", t); noticeUntil = millis() + 4000; barDirty = true; }
void redraw() { edgesDirty = halvesDue = topDirty = midDirty = barDirty = true; }

void poll() {
  static uint32_t topAt = 0, midAt = 0;
  static Model shown;
  static bool faded = true;
  uint32_t now = millis();

  bool rec = recorder::isRecording();
  readLevels();
  if (rec != wasRecording) { wasRecording = rec; topDirty = midDirty = true; }

  if (noticeText[0] && (int32_t)(now - noticeUntil) > 0) { noticeText[0] = 0; barDirty = true; }
  bool old = now - playedAt >= 2000;
  if (old != faded) { faded = old; barDirty = true; }
  if (model.linked != shown.linked || model.keyboard != shown.keyboard || model.phone != shown.phone) barDirty = true;
  if (model.linked != shown.linked) midDirty = true;
  if (flow::dirty) { flow::dirty = false; topDirty = midDirty = true; }
  shown = model;

  if (!ready()) return;                          // one section at a time
  static int fitRow = 0;
  static bool wasFit = false;
  bool isFit = flow::now.view == flow::FIT;
  if (isFit != wasFit) { wasFit = isFit; fitRow = 0; redraw(); }
  if (isFit) {                                   // in two halves
    if (!midDirty && !fitRow) return;
    if (!fitRow) midDirty = false;
    drawFit(fitRow);
    show(fitRow, H / 2);
    fitRow = fitRow ? 0 : H / 2;
    return;
  }
  if (edgesDirty) {                              // the rows behind the case
    edgesDirty = false;
    g.fillRect(0, 0, W, max(SEEN_TOP, H - SEEN_END), BLACK);
    show(0, SEEN_TOP);
    show(SEEN_END, H - SEEN_END);
    return;
  }
  static bool wasCassette = false;
  bool tape = showCassette(), fresh = tape && !wasCassette;
  if (tape != wasCassette) { wasCassette = tape; topDirty = midDirty = barDirty = true; }
  static bool wasHalves = false;
  bool two = showHalves(), freshTwo = two && !wasHalves;
  if (two != wasHalves) {
    wasHalves = two;
    topDirty = midDirty = barDirty = true;
    recolour(two ? halves::palette : art::palette + halves::FIRST - art::FIRST, halves::FIRST, halves::SHADES);
  }
  if (two) { pollHalves(freshTwo || halvesDue); halvesDue = false; return; }
  if (tape) { pollCassette(fresh); return; }
  if (barDirty) { barDirty = false; drawBar(); show(BAR_Y, BAR_H); return; }
  if (topDirty || now - topAt >= (rec ? 200u : 1000u)) { topDirty = false; topAt = now; drawTop(); show(TOP_Y, TOP_H); return; }
  static int waveShown = 0;
  if (flow::now.view == flow::PLAYER && waveShown != player::waveReady()) { waveShown = player::waveReady(); midDirty = true; }
  static bool wasPlaying = false;
  if (player::playing() != wasPlaying) { wasPlaying = !wasPlaying; midDirty = true; }
  bool game = flow::now.view == flow::PONG, pads = flow::now.view == flow::ASSIGN || flow::now.view == flow::MOVE;
  bool moving = game || flow::now.view == flow::SAMPLING || pads || player::playing();
  if (midDirty || (moving && now - midAt >= (game ? 12u : pads ? 90u : 45u))) {
    bool all = midDirty;
    midDirty = false;
    midAt = now;
    if (game) showPong(all);
    else { drawMiddle(); show(MID_Y, MID_H); }
    frames++;
  }
}

void nextFull() {
  static const int steps[] = {0, 35, 70, 100, NO_CARD, -1};
  static int at = 0;
  pretendFull = steps[at++ % 6];
  Serial.printf("FULL %d\n", pretendFull);
  redraw();
}

void printFrames() {
  static uint32_t since = 0;
  Serial.printf("REELS %lu ms\nFRAMES %lu a second\n", (unsigned long)reelsMs, (unsigned long)(frames * 1000 / max<uint32_t>(1, millis() - since)));
  frames = 0;
  since = millis();
}

void capture() {
  wait();
  bool fitting = flow::now.view == flow::FIT;       // otherwise only what the case leaves showing
  Serial.printf("SHOT %d %d %d\n", W, fitting ? H : SEEN_END - SEEN_TOP, shades());
  capturePalette();
  if (fitting) {
    for (int y : {0, H / 2}) { drawFit(y); screen::capture(H / 2); }
    redraw();
    return;
  }
  if (showCassette()) {
    drawLabel(); screen::capture(cassette::LABEL_H);
    drawReels(); screen::capture(cassette::REELS_H);
    redraw();
    return;
  }
  if (showHalves()) {
    drawHead(); drawUpper(); screen::capture(HEAD_H + UPPER);
    drawLower(); screen::capture(LOWER);
    redraw();
    return;
  }
  drawTop(); screen::capture(TOP_H);
  drawMiddle();
  screen::capture(MID_H);
  drawBar(); screen::capture(BAR_H);
  redraw();
}

}  // namespace ui
