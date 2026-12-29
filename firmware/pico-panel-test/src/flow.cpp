#include "flow.h"
#include <SDFS.h>
#include <algorithm>
#include "link_protocol.h"
#include "link_tx.h"
#include "player.h"
#include "pong.h"
#include "recorder.h"

namespace flow {

State now;
std::vector<Recording> recordings;
std::vector<Slot> slots;
Slot current = {};
bool dirty = true;

namespace {

using namespace tdlink;
constexpr uint32_t HOLD_MS = 400, KNOB_HOLD_MS = 700, HIGHLIGHT_MS = 6000, MESSAGE_MS = 2200;
constexpr int MIN_MS = 20;
constexpr size_t MAX_LISTED = 400;

uint32_t knobAt = 0, sampleAt = 0, touchedAt = 0, messageUntil = 0, trimSentAt = 0;
bool knobDown = false, knobUsed = false, sampleDown = false, sampleUsed = false;
bool trimUnsent = false, hit = false;
View after = HOME;                                // where a message leads
audiolink::SampleState kit = {};
bool kitKnown = false;
Dir dir;
int playing = 0, slotAt = 0;                      // where to come back to in the lists
int homePick = 1;                                 // stays put while you're elsewhere
int32_t scrubTo = -1;
uint32_t scrubSentAt = 0;

int listSize() { return now.view == RECORDINGS ? (now.loading ? 0 : recordings.size()) : now.view == SLOTS ? slots.size() : 0; }

void order(std::initializer_list<uint8_t> bytes) { linktx::urgent(SAMPLER, bytes.begin(), bytes.size()); }

uint8_t modeFor(View v) {
  return v == TRIM ? MODE_AUDITION : v == ASSIGN ? MODE_ASSIGN : v == MOVE ? MODE_MOVE : MODE_PERFORM;
}

void go(View v, int sel = 0) {
  if (now.view == PLAYER && v != PLAYER) player::close();
  if (v != RECORDINGS && v != PLAYER && (now.loading || !recordings.empty())) { recordings.clear(); recordings.shrink_to_fit(); now.loading = false; }
  if (v == HOME) {
    if (sel) homePick = sel;
    sel = recorder::isRecording() ? 0 : homePick;
  }
  now.view = v;
  now.sel = sel;
  now.page = 0;
  scrubTo = -1;
  now.editing = now.sure = false;
  hit = false;
  if (v == MOVE) order({OP_MODE, MODE_MOVE, current.kind, current.note});
  else order({OP_MODE, modeFor(v)});
  dirty = true;
}

// A list, with this row of it picked.
void goList(View v, int row) {
  go(v);
  row = constrain(row, 0, max(0, listSize() - 1));
  now.page = row / PER_PAGE;
  now.sel = row % PER_PAGE;
}

void message(const char* text, const char* detail, bool good, View next = HOME) {
  go(MESSAGE);
  snprintf(now.message, sizeof now.message, "%s", text);
  snprintf(now.detail, sizeof now.detail, "%s", detail);
  now.good = good;
  after = next;
  messageUntil = millis() + MESSAGE_MS;
}

void listRecordings() {
  recordings.clear();
  now.loading = recorder::cardOk();
  if (now.loading) dir = SDFS.openDir("/");
  go(RECORDINGS);
}

void listSome() {                                 // a few at a time, so the screen keeps moving
  for (int i = 0; i < 8; i++) {
    if (recordings.size() >= MAX_LISTED || !dir.next()) {
      std::sort(recordings.begin(), recordings.end(),  // newest first
                [](const Recording& a, const Recording& b) { return strcasecmp(a.name.c_str(), b.name.c_str()) > 0; });
      now.loading = false;
      dirty = true;
      return;
    }
    String n = dir.fileName();
    if (dir.isFile() && n.length() > 4 && n[0] != '.' && !strcasecmp(n.c_str() + n.length() - 4, ".wav"))
      recordings.push_back({n, (uint32_t)(dir.fileSize() / (44100 * 4))});
  }
}

void sendTrim() {
  order({OP_TRIM, (uint8_t)now.start, (uint8_t)(now.start >> 8), (uint8_t)now.end, (uint8_t)(now.end >> 8)});
  trimUnsent = false;
  trimSentAt = millis();
}

void moveEnd(int steps) {                         // the faster you turn, the bigger the steps
  static uint32_t last = 0;
  uint32_t gap = millis() - last;
  last = millis();
  int by = steps * (gap < 35 ? 100 : gap < 70 ? 40 : 10);
  if (now.sel == 0) now.start = constrain(now.start + by, now.from, now.end - MIN_MS);
  else now.end = constrain(now.end + by, now.start + MIN_MS, 5000);
  trimUnsent = true;
}

int options() {
  switch (now.view) {
    case RECORDINGS: case SLOTS: { Page p = page(); return p.rows + p.prev + p.next + 1; }
    case SLOT: return 4;                            // Play, Move, Delete, back
    case PLAYER: return 4;                          // position, Play/Pause, 2x, back
    case TRIM: return 4;                            // Start, End, Done, back
    default: return 0;
  }
}

void turnPage(int by) {
  now.page += by;
  Page p = page();                                // stay on the same button, if it's still there
  now.sel = p.rows + (by > 0 && p.next ? p.prev : 0);
}

void scrub(int steps) {
  static uint32_t last = 0;
  uint32_t gap = millis() - last, len = player::length();
  last = millis();
  int32_t slow = constrain(len / 100, 100, 5000), by = gap < 35 ? max<int32_t>(slow, len / 20) : gap < 70 ? max<int32_t>(slow, len / 50) : slow;
  if (scrubTo < 0) scrubTo = player::position();
  scrubTo = constrain(scrubTo + steps * by, 0, (int32_t)len);
}

void click() {
  switch (now.view) {
    case HOME:
      if (now.sel == 1) listRecordings();
      else if (now.sel == 2) go(SLOTS);
      else now.sel = 1;
      break;
    case RECORDINGS: {
      int row;
      Pick p = picked(row);
      if (p == BACK) { go(HOME, 1); break; }
      if (p != ROW) { turnPage(p == NEXT ? 1 : -1); break; }
      if (recorder::isRecording()) { message("Still recording", "Stop recording first, then play", false, HOME); break; }
      if (!player::open(recordings[row].name.c_str())) { message("Can't play this", player::error(), false, HOME); break; }
      playing = row;
      go(PLAYER, 1);
      player::play();
      break;
    }
    case PLAYER:
      if (now.sel == 0) now.editing = !now.editing;
      else if (now.sel == 1) { if (player::playing()) player::pause(); else player::play(); }
      else if (now.sel == 2) player::setFast(!player::fast());
      else goList(RECORDINGS, playing);
      break;
    case SAMPLING: order({OP_STOP}); break;
    case PONG: pong::tap(); break;
    case TRIM:
      if (now.sel == 3) { go(HOME, 2); break; }
      if (now.sel < 2) { now.editing = !now.editing; if (trimUnsent) sendTrim(); break; }
      sendTrim();
      go(ASSIGN);
      break;
    case ASSIGN: if (!hit) go(TRIM, 2); break;
    case MOVE: if (!hit) go(SLOT, 1); break;
    case MESSAGE: messageUntil = millis(); break;
    case SLOTS: {
      int row;
      Pick p = picked(row);
      if (p == BACK) go(HOME, 2);
      else if (p != ROW) turnPage(p == NEXT ? 1 : -1);
      else { current = slots[row]; slotAt = row; go(SLOT); }
      break;
    }
    case SLOT:
      if (now.sel == 0) order({OP_PLAY, current.kind, current.note});
      else if (now.sel == 3) goList(SLOTS, slotAt);
      else if (recorder::isRecording()) message("Still recording", "Stop recording first, then change this", false, SLOTS);
      else if (now.sel == 1) go(MOVE);
      else if (!now.sure) now.sure = true;
      else {
        order({OP_CLEAR, current.kind, current.note});
        message("Deleted", slotLabel(current.kind, current.note), true, SLOTS);
      }
      break;
  }
  dirty = true;
}

}  // namespace

const char* slotName(uint8_t kind, uint8_t note) {
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  static char buf[12];
  snprintf(buf, sizeof buf, "%s %s%d", kind == KIND_PAD ? "Pad" : "Key", names[note % 12], note / 12 - 1);
  return buf;
}

bool oneForAllKeys() { return std::count_if(slots.begin(), slots.end(), [](const Slot& s) { return s.kind == KIND_KEY; }) == 1; }

const char* slotLabel(uint8_t kind, uint8_t note) {
  static char buf[20];
  if (kind != KIND_KEY || !oneForAllKeys()) return slotName(kind, note);
  snprintf(buf, sizeof buf, "All keys (%s)", slotName(kind, note) + 4);
  return buf;
}

void begin() { player::begin(); go(HOME); }
void show(View v) { go(v); }

Page page() {
  int n = listSize(), pages = max(1, (n + PER_PAGE - 1) / PER_PAGE);
  now.page = constrain(now.page, 0, pages - 1);
  int first = now.page * PER_PAGE;
  return {first, constrain(n - first, 0, PER_PAGE), pages, now.page > 0, now.page < pages - 1};
}

Pick picked(int& row) {
  Page p = page();
  int i = now.sel - p.rows;
  row = p.first + now.sel;
  if (i < 0) return ROW;
  if (p.prev && i-- == 0) return PREV;
  if (p.next && i-- == 0) return NEXT;
  return BACK;
}

void turn(int steps) {
  touchedAt = millis();
  dirty = true;
  if (now.view == PONG) { pong::selector(steps); return; }
  if (knobDown) return;                           // turning while pushed: probably a slip
  if (now.view == HOME) { now.sel = homePick = steps > 0 ? 2 : 1; return; }
  if (now.view == TRIM && now.editing) { moveEnd(steps); return; }
  if (now.view == PLAYER && now.editing) { scrub(steps); return; }
  now.sure = false;
  now.sel = constrain(now.sel + steps, 0, max(0, options() - 1));
}

void knob(bool down) {
  touchedAt = millis();
  if (down) { knobAt = millis(); knobUsed = false; }
  else if (knobDown && !knobUsed) click();
  knobDown = down;
}

void sample(bool down) {
  touchedAt = millis();
  if (down) {
    sampleAt = millis();
    sampleUsed = now.view == SAMPLING;
    if (sampleUsed) order({OP_STOP});
  } else if (sampleDown && !sampleUsed) {
    order({OP_GRAB});
  }
  sampleDown = down;
}

void struck(uint8_t kind, uint8_t note) {
  if (now.view == ASSIGN || now.view == MOVE) hit = true;
  if (now.view == PONG) { pong::tap(); return; }
  if (now.view == HOME && kind == KIND_KEY && pong::tune(note) && !recorder::isRecording()) { go(PONG); pong::begin(); return; }
  if (now.view != SLOTS) return;
  for (size_t i = 0; i < slots.size(); i++)
    if (slots[i].kind == kind && (slots[i].note == note || (kind == KIND_KEY && oneForAllKeys()))) { now.page = i / PER_PAGE; now.sel = i % PER_PAGE; dirty = true; }
}

void kitState(const audiolink::SampleState& s) {
  audiolink::SampleState was = kit;
  kit = s;
  if (!kitKnown) { kitKnown = true; return; }     // whatever happened before we were listening
  if (s.take != was.take && s.take) {
    now.from = s.from; now.start = s.start; now.end = s.end;
    go(TRIM, 2);                                  // on Done: often it needs no trimming
  }
  if (s.eventId == was.eventId || s.event == EVENT_NONE) return;
  char t[40];
  switch (s.event) {
    case EVENT_ASSIGNED:
      if (s.kind == KIND_KEY) {
        snprintf(t, sizeof t, "%s plays it at its own pitch", slotName(s.kind, s.note));
        message("Saved to all keys", t, true);
        break;
      }
      snprintf(t, sizeof t, "Saved to %s", slotName(s.kind, s.note));
      message(t, "", true);
      break;
    case EVENT_MOVED:
      snprintf(t, sizeof t, "Moved to %s", s.kind == KIND_KEY ? "all keys" : slotName(s.kind, s.note));
      message(t, "", true, SLOTS);
      break;
    case EVENT_NO_ROOM: message("No room", "Delete a sample first", false, TRIM); break;
    case EVENT_NOTHING: message("Heard nothing", "Check something's playing into LINEIN", false); break;
  }
}

void kitSlots(const uint8_t* p, size_t len) {
  slots.clear();
  for (size_t i = 0; i + 4 <= len; i += 4) slots.push_back({p[i], p[i + 1], (uint16_t)(p[i + 2] | (p[i + 3] << 8))});
  std::sort(slots.begin(), slots.end(), [](const Slot& a, const Slot& b) { return a.kind != b.kind ? a.kind < b.kind : a.note < b.note; });
  if (now.view == SLOTS) now.sel = min(now.sel, options() - 1);
  dirty = true;
}

void poll() {
  uint32_t t = millis();
  if (knobDown && !knobUsed && t - knobAt > KNOB_HOLD_MS) { knobUsed = true; go(HOME); }
  if (sampleDown && !sampleUsed && t - sampleAt > HOLD_MS) {
    sampleUsed = true;
    order({OP_RECORD});
    go(SAMPLING);
    now.samplingSince = t;
  }
  if (now.view == SAMPLING && t - now.samplingSince > 6500) message("No answer", "Is the Audio Kit on?", false);
  static bool wasRecording = false;
  bool rec = recorder::isRecording();
  if (now.view == HOME) {
    int sel = !rec ? homePick : !wasRecording || t - touchedAt > HIGHLIGHT_MS ? 0 : now.sel;
    if (sel != now.sel) { now.sel = sel; dirty = true; }
  }
  wasRecording = rec;
  if (now.view == MESSAGE && (int32_t)(t - messageUntil) >= 0) { if (after == SLOTS) goList(SLOTS, slotAt); else go(after); }
  if (trimUnsent && t - trimSentAt > 40) sendTrim();
  if (scrubTo >= 0 && t - scrubSentAt > 120) { player::seek(scrubTo); scrubTo = -1; scrubSentAt = t; }
  if (now.loading) listSome();
  // In case the Audio Kit restarted. Not while it's waiting for a key: it may have just had one.
  static uint32_t repeatAt = 0;
  if (t - repeatAt > 1000) {
    repeatAt = t;
    if (now.view != ASSIGN && now.view != MOVE) order({OP_MODE, modeFor(now.view)});
  }
  if (now.view == PONG) { if (recorder::isRecording()) go(HOME); else pong::poll(); }
  player::poll();
}

}  // namespace flow
