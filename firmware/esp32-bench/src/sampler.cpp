#include "sampler.h"
#include <Arduino.h>
#include <LittleFS.h>
#include <math.h>
#include <algorithm>
#include "audio_link.h"
#include "link_protocol.h"

namespace sampler {
namespace {

constexpr int SR = 44100;
constexpr int BLOCK = 245;                 // loudness is tracked in 5.6 ms blocks
constexpr int BLOCKS = 900;
constexpr int LEN = BLOCK * BLOCKS;        // exactly 5 s
constexpr int COLUMNS = 300;               // on the Pico's screen
constexpr int MIN_LEN = SR / 50;
constexpr int SILENT = 250;                // -42 dBFS. An idle line-in mostly peaks at 20-60, with blips to 170
constexpr int VOICES = 6, SLOTS = 24;

void (*sendFn)(uint8_t, const uint8_t*, size_t);

// One 5 s loop of memory. Two of these swap roles, so taking a sample copies nothing.
struct Loop {
  int16_t* data = nullptr;
  uint16_t env[BLOCKS] = {0};              // peak of each block
  int w = 0;                               // next write position
  uint16_t peak = 0;                       // of the block being written
  int filled = 0;                          // samples heard so far, up to LEN
};
Loop loops[2];
Loop* rec = &loops[0];                     // listening
Loop* take = &loops[1];                    // the current sample's 5 s
int origin = 0;                            // where the take's oldest sample is
uint32_t heard = 0;                        // samples since power-on

int from = 0, start = 0, length = 0;       // current sample, within the take
float takeGain = 1;
enum State : uint8_t { EMPTY, READY, RECORDING };
State state = EMPTY;
uint8_t mode = tdlink::MODE_PERFORM, moveKind = 0, moveNote = 0;
uint8_t takeId = 0, eventId = 0, event = 0, eventKind = 0, eventNote = 0;

struct Slot { uint8_t kind = 0, note = 0; int16_t* data = nullptr; int len = 0; float gain = 1; bool unsaved = false; uint8_t shape[audiolink::SHAPE] = {0}; };
Slot slots[SLOTS];
struct { bool on = false; uint8_t kind, note; Slot* slot; int16_t* data; int pos, len; float gain; } copy;

struct Voice {
  bool on = false, key = false, releasing = false;
  uint8_t note = 0;
  const int16_t* data = nullptr;
  int base = 0, wrap = 0, len = 0;         // wrap: size of the loop when playing the take, else 0
  uint64_t pos = 0;                        // 32.32 fixed point
  float rate = 1, gain = 0, env = 1, fall = 0;
  uint32_t age = 0;
};
Voice voices[VOICES];
uint32_t noteCount = 0;
float bend = 1;

uint32_t recordFrom = 0;
bool recording = false, storageOk = false, storageFull = false;

int16_t at(int i) {                        // sample i of the take, oldest first
  int p = origin + i;
  return take->data[p >= LEN ? p - LEN : p];
}
int envAt(int b) { return take->env[(origin / BLOCK + b) % BLOCKS]; }

uint8_t storageState() {
  if (storageFull) return 2;
  for (auto& s : slots) if (s.unsaved) return 1;
  return 0;
}

void sendState() {
  auto ms = [](int s) { return (uint16_t)((int64_t)s * 1000 / SR); };
  audiolink::SampleState p = {state, takeId, ms(from), ms(start), ms(start + length), eventId, event, eventKind, eventNote, storageState()};
  sendFn(audiolink::SAMPLE_STATE, (uint8_t*)&p, sizeof p);
}

// A quick look (48 samples a column), so it never holds up the sound.
void findShape(Slot& s) {
  int peak[audiolink::SHAPE], top = 1;
  for (int c = 0; c < (int)audiolink::SHAPE; c++) {
    int from = (int64_t)s.len * c / audiolink::SHAPE, n = s.len / audiolink::SHAPE;
    peak[c] = 0;
    for (int i = 0; i < 48; i++) peak[c] = max(peak[c], abs((int)s.data[from + n * i / 48]));
    top = max(top, peak[c]);
  }
  for (int c = 0; c < (int)audiolink::SHAPE; c++) s.shape[c] = peak[c] * 255 / top;
}

void sendShapes() {
  static uint8_t p[SLOTS * audiolink::SHAPE_BYTES];
  static_assert(SLOTS <= audiolink::MAX_SLOTS);
  int n = 0;
  for (auto& s : slots) {
    if (!s.data) continue;
    p[n++] = s.kind; p[n++] = s.note;
    memcpy(p + n, s.shape, audiolink::SHAPE);
    n += audiolink::SHAPE;
  }
  sendFn(audiolink::SAMPLE_SHAPES, p, n);
}

void sendSlots() {
  uint8_t p[SLOTS * 4]; int n = 0;
  for (auto& s : slots) {
    if (!s.data) continue;
    uint16_t ms = (int64_t)s.len * 1000 / SR;
    p[n++] = s.kind; p[n++] = s.note; p[n++] = ms; p[n++] = ms >> 8;
  }
  sendFn(audiolink::SAMPLE_SLOTS, p, n);
  sendShapes();
}

void report(uint8_t what, uint8_t kind = 0, uint8_t note = 0) {
  event = what; eventKind = kind; eventNote = note; eventId++;
  sendState();
}

void sendWave() {                          // scaled so the loudest part fills the screen
  int top = 200;
  for (int b = 0; b < BLOCKS; b++) top = max(top, envAt(b));
  uint8_t p[COLUMNS];
  for (int c = 0; c < COLUMNS; c++) {
    int m = 0;
    for (int b = c * 3; b < c * 3 + 3; b++) m = max(m, envAt(b));
    p[c] = m * 255 / top;
  }
  sendFn(audiolink::SAMPLE_WAVE, p, sizeof p);
}

void stopVoice(Voice& v, float seconds) { v.releasing = true; v.fall = 1.0f / (seconds * SR); }
void fadeTake() { for (auto& v : voices) if (v.on && v.wrap) stopVoice(v, 0.003f); }
void cutVoices(const int16_t* data) { for (auto& v : voices) if (v.on && v.data == data) v.on = false; }

int loudest(int from, int to) {
  int m = 0;
  for (int b = max(0, from); b < min(BLOCKS, to); b++) m = max(m, envAt(b));
  return m;
}

void setTrim(int s, int len) {
  start = constrain(s, from, LEN - MIN_LEN);
  length = constrain(len, MIN_LEN, LEN - start);
  // Line level varies a lot, so bring quiet samples up (at most 4x).
  int peak = loudest(start / BLOCK, (start + length) / BLOCK + 1);
  takeGain = constrain(23000.0f / max(peak, 1), 1.0f, 4.0f);
}

void finishCopy();

// Swap memories: what we just heard becomes the take, and listening starts afresh in the other.
void swapLoops() {
  finishCopy();
  fadeTake();
  int block = rec->w / BLOCK, part = rec->w % BLOCK;
  if (part) {                              // finish the half-written block with silence
    rec->env[block] = rec->peak;
    memset(rec->data + rec->w, 0, (BLOCK - part) * 2);
    block = (block + 1) % BLOCKS;
  }
  std::swap(rec, take);
  origin = block * BLOCK;
  memset(rec->env, 0, sizeof rec->env);
  rec->w = rec->peak = rec->filled = 0;
}

int heardPeak(uint32_t samples) {          // loudest of the last so many samples of line-in
  int m = rec->peak, b = rec->w / BLOCK, n = min<uint32_t>(samples / BLOCK + 1, BLOCKS - 1);
  for (int i = 1; i <= n; i++) m = max<int>(m, rec->env[(b - i + BLOCKS) % BLOCKS]);
  return m;
}

// Makes the last so many samples the current sample, and suggests a trim without the silent ends.
void capture(uint32_t samples) {
  samples = min<uint32_t>(samples, min(rec->filled, LEN));
  if (heardPeak(samples) < SILENT) {       // keep the sample we had
    state = length ? READY : EMPTY;
    Serial.println("SAMPLER heard nothing");
    return report(tdlink::EVENT_NOTHING);
  }
  swapLoops();
  from = LEN - samples;
  int first = from / BLOCK, last = BLOCKS - 1, level = max(SILENT / 2, loudest(first, BLOCKS) / 32);
  for (int b = 0; b < first; b++) take->env[(origin / BLOCK + b) % BLOCKS] = 0;  // not part of it
  while (first < last && envAt(first) < level) first++;
  while (last > first && envAt(last) < level) last--;
  int s = max(from, first * BLOCK - SR / 200);
  setTrim(s, (last + 1) * BLOCK - s);
  state = READY;
  takeId++;
  sendWave();
  sendState();
  Serial.printf("SAMPLER ready: from %.3f s, start %.3f s, length %.3f s, gain %.1f\n",
                from / (float)SR, start / (float)SR, length / (float)SR, takeGain);
}

Voice& freeVoice() {
  Voice* best = &voices[0];
  for (auto& v : voices) {
    if (!v.on) return v;
    if (v.releasing > best->releasing || (v.releasing == best->releasing && v.age < best->age)) best = &v;
  }
  return *best;
}

float loudness(uint8_t velocity) { float x = velocity / 127.0f; return 0.15f * x + 0.85f * x * x; }

Slot* slotFor(uint8_t kind, uint8_t note) {
  for (auto& s : slots) if (s.data && s.kind == kind && s.note == note) return &s;
  return nullptr;
}

// key: the note being held (stops on release, follows the bender), or -1 to play it right through.
void playSlot(Slot& s, int key, uint8_t vel) {
  if (key < 0)                             // hitting it again restarts it
    for (auto& o : voices) if (o.on && !o.key && o.data == s.data) stopVoice(o, 0.003f);
  Voice& v = freeVoice();
  v = Voice();
  v.key = key >= 0; v.note = max(key, 0); v.age = ++noteCount;
  v.data = s.data; v.len = s.len;
  if (key >= 0) v.rate = powf(2, (key - s.note) / 12.0f);
  v.gain = s.gain * loudness(vel);
  v.on = true;
}

void playTake(int key, uint8_t vel) {      // the new sample, before it's assigned. C4 = original pitch
  if (!length) return;
  Voice& v = freeVoice();
  v = Voice();
  v.key = key >= 0; v.note = max(key, 0); v.age = ++noteCount;
  v.data = take->data; v.base = (origin + start) % LEN; v.wrap = LEN; v.len = length;
  if (key >= 0) v.rate = powf(2, (key - 60) / 12.0f);
  v.gain = takeGain * loudness(vel);
  v.on = true;
}

// ---------- Storage: one file per slot, "/pad36.smp" or "/key60.smp", header then 16-bit samples ----------

struct FileHeader { uint32_t magic; uint32_t len; float gain; };
constexpr uint32_t MAGIC = 0x31504454;     // "TDP1"
struct { File file; Slot* slot = nullptr; int pos = 0; } saving;
const char* TEMP = "/saving.tmp";

void slotPath(uint8_t kind, uint8_t note, char* out) {
  snprintf(out, 16, "/%s%u.smp", kind == tdlink::KIND_KEY ? "key" : "pad", note);
}

void stopSaving() {
  if (!saving.slot) return;
  saving.file.close();
  LittleFS.remove(TEMP);
  saving.slot = nullptr;
}

void loadSlots() {
  storageOk = LittleFS.begin(true);
  if (!storageOk) { Serial.println("SAMPLER pad storage FAILED"); return; }
  LittleFS.remove(TEMP);
  int slot = 0;
  File dir = LittleFS.open("/");
  for (File f = dir.openNextFile(); f && slot < SLOTS; f = dir.openNextFile()) {
    unsigned note; FileHeader h;
    bool key = sscanf(f.name(), "key%u.smp", &note) == 1;
    if ((!key && sscanf(f.name(), "pad%u.smp", &note) != 1) || note > 127) continue;
    if (f.read((uint8_t*)&h, sizeof h) != sizeof h || h.magic != MAGIC || h.len > LEN || f.size() != sizeof h + h.len * 2) continue;
    int16_t* d = (int16_t*)ps_malloc(h.len * 2);
    if (!d) break;
    if (f.read((uint8_t*)d, h.len * 2) != h.len * 2) { free(d); continue; }
    Slot& s = slots[slot];
    s.kind = key ? tdlink::KIND_KEY : tdlink::KIND_PAD; s.note = note; s.data = d; s.len = h.len; s.gain = h.gain;
    findShape(s);
    slot++;
  }
  Serial.printf("SAMPLER loaded %d samples, storage %u of %u KB used\n", slot, LittleFS.usedBytes() / 1024, LittleFS.totalBytes() / 1024);
}

// One sample covers all the keys. The files of any it replaced go once the new one is safely saved.
void removeOldKeys() {
  char old[SLOTS][16];
  int n = 0;
  File dir = LittleFS.open("/");
  for (File f = dir.openNextFile(); f && n < SLOTS; f = dir.openNextFile()) {
    unsigned note;
    if (sscanf(f.name(), "key%u.smp", &note) == 1 && note <= 127 && !slotFor(tdlink::KIND_KEY, note)) slotPath(tdlink::KIND_KEY, note, old[n++]);
  }
  dir.close();
  for (int i = 0; i < n; i++) LittleFS.remove(old[i]);
}

// Makes this the only key sample. The others' files are left for removeOldKeys().
void onlyKey(Slot& keep) {
  for (auto& s : slots) {
    if (&s == &keep || !s.data || s.kind != tdlink::KIND_KEY) continue;
    cutVoices(s.data);
    if (saving.slot == &s) stopSaving();
    free(s.data);
    s = Slot();
  }
}

// Writes one 4 KB piece per call. The new file replaces the old one only when it's complete.
void saveSome() {
  if (!saving.slot) {
    for (auto& s : slots) if (s.unsaved) saving.slot = &s;
    if (!saving.slot) return;
    FileHeader h = {MAGIC, (uint32_t)saving.slot->len, saving.slot->gain};
    saving.pos = 0;
    if (LittleFS.totalBytes() - LittleFS.usedBytes() < sizeof h + h.len * 2 + 32768) removeOldKeys();  // short of room: they go first
    saving.file = LittleFS.open(TEMP, "w");
    if (saving.file && saving.file.write((uint8_t*)&h, sizeof h) == sizeof h) return;
  } else if (saving.pos < saving.slot->len) {
    static int16_t piece[2048];            // flash can't be written straight from PSRAM
    int n = min(2048, saving.slot->len - saving.pos);
    memcpy(piece, saving.slot->data + saving.pos, n * 2);
    saving.pos += n;
    if (saving.file.write((uint8_t*)piece, n * 2) == (size_t)n * 2) return;
  } else {
    char path[16];
    slotPath(saving.slot->kind, saving.slot->note, path);
    size_t want = sizeof(FileHeader) + saving.slot->len * 2;
    saving.file.close();
    File check = LittleFS.open(TEMP);
    bool ok = check && check.size() == want;
    check.close();
    if (ok && LittleFS.rename(TEMP, path)) {
      Serial.printf("SAMPLER %s saved\n", path);
      bool key = saving.slot->kind == tdlink::KIND_KEY;
      saving.slot->unsaved = false;
      saving.slot = nullptr;
      if (key) removeOldKeys();
      sendState();
      return;
    }
  }
  Serial.println("SAMPLER couldn't save the pad: storage full?");
  saving.slot->unsaved = false;             // it still plays until the power goes
  storageFull = true;
  stopSaving();
  sendState();
}

// Copying a long sample takes a while, so it's done a little per audio block.
void assign(uint8_t kind, uint8_t note) {
  finishCopy();
  Slot* s = slotFor(kind, note);
  for (auto& q : slots) if (!s && !q.data) s = &q;
  for (auto& q : slots) if (!s && kind == tdlink::KIND_KEY && q.kind == kind) s = &q;  // full, but this one's being replaced anyway
  int16_t* d = s ? (int16_t*)ps_malloc(length * 2) : nullptr;
  if (!d) { Serial.println("SAMPLER no room"); return report(tdlink::EVENT_NO_ROOM); }
  copy.kind = kind; copy.note = note; copy.slot = s; copy.data = d; copy.pos = 0; copy.len = length; copy.gain = takeGain; copy.on = true;
}
void copySome(int n) {
  if (!copy.on) return;
  int end = min(copy.len, copy.pos + n);
  for (; copy.pos < end; copy.pos++) copy.data[copy.pos] = at(start + copy.pos);
  if (copy.pos < copy.len) return;
  copy.on = false;
  Slot& s = *copy.slot;
  if (s.data) cutVoices(s.data);
  if (saving.slot == &s) stopSaving();
  free(s.data);
  s.kind = copy.kind; s.note = copy.note; s.data = copy.data; s.len = copy.len; s.gain = copy.gain;
  findShape(s);
  if (s.kind == tdlink::KIND_KEY) onlyKey(s);
  s.unsaved = storageOk;
  storageFull = !storageOk;
  sendSlots();
  report(tdlink::EVENT_ASSIGNED, s.kind, s.note);
  Serial.printf("SAMPLER %s %u: %.3f s, PSRAM free %u\n", s.kind ? "key" : "pad", s.note, s.len / (float)SR, ESP.getFreePsram());
}

// Puts a slot's sample on another key or pad, replacing what was there.
void moveSlot(uint8_t kind, uint8_t note) {
  Slot* s = slotFor(moveKind, moveNote);
  if (!s) return;
  if (s->kind != kind || s->note != note) {
    clearSlot(kind, note);
    if (saving.slot == s) stopSaving();
    char was[16], now[16];
    slotPath(s->kind, s->note, was);
    slotPath(kind, note, now);
    if (LittleFS.exists(was) && !LittleFS.rename(was, now)) s->unsaved = storageOk;
    s->kind = kind; s->note = note;
    if (kind == tdlink::KIND_KEY) {
      onlyKey(*s);
      if (!s->unsaved) removeOldKeys();
    }
  }
  sendSlots();
  report(tdlink::EVENT_MOVED, kind, note);
}
void finishCopy() { copySome(LEN); }

void listen(const int16_t* s, size_t frames) {
  for (size_t f = 0; f < frames; f++) {
    int v = (s[2 * f] + s[2 * f + 1]) / 2;
    rec->data[rec->w] = v;
    if (abs(v) > rec->peak) rec->peak = abs(v);
    if (++rec->w % BLOCK == 0) {
      rec->env[rec->w / BLOCK - 1] = rec->peak;
      rec->peak = 0;
      if (rec->w == LEN) rec->w = 0;
    }
  }
  heard += frames;
  rec->filled = min<int>(rec->filled + frames, LEN);
}

void addVoice(Voice& v, int32_t* mix, size_t frames) {
  uint64_t step = (uint64_t)((double)(v.rate * (v.key ? bend : 1.0f)) * 4294967296.0);
  float endFade = 132.0f * v.rate;         // last 3 ms
  auto get = [&](int i) -> float {
    if (i < 0 || i >= v.len) return 0;
    int p = v.base + i;
    return v.data[v.wrap && p >= v.wrap ? p - v.wrap : p];
  };
  for (size_t f = 0; f < frames; f++) {
    int i = v.pos >> 32;
    if (i >= v.len) { v.on = false; return; }
    float t = (uint32_t)v.pos * (1.0f / 4294967296.0f);
    float a = get(i - 1), b = get(i), c = get(i + 1), d = get(i + 2);
    float y = b + 0.5f * t * (c - a + t * (2 * a - 5 * b + 4 * c - d + t * (3 * (b - c) + d - a)));
    if (v.releasing && (v.env -= v.fall) <= 0) { v.on = false; return; }
    float left = v.len - i;
    if (left < endFade) y *= left / endFade;
    mix[f] += (int32_t)(y * v.gain * v.env);
    v.pos += step;
  }
}

}  // namespace

bool begin(void (*send)(uint8_t, const uint8_t*, size_t)) {
  sendFn = send;
  for (auto& l : loops) {
    l.data = (int16_t*)ps_calloc(LEN, 2);
    if (!l.data) return false;
  }
  loadSlots();
  return true;
}

void process(int16_t* in, int16_t* out, size_t frames) {
  if (!loops[1].data) return;
  listen(in, frames);

  uint32_t now = millis();
  if (state == RECORDING && heard - recordFrom >= (uint32_t)LEN) capture(LEN);  // 5 s is all there is
  copySome(4096);

  // Save samples once it's been quiet for 1.5 s, or after a minute if it never is.
  static uint32_t busyAt = 0, waitingSince = 0;
  bool playing = false;
  for (auto& v : voices) playing |= v.on;
  if (playing || state == RECORDING || copy.on || heardPeak(SR / 25) > SILENT) busyAt = now;
  if (storageState() != 1 && !saving.slot) waitingSince = now;
  else if (!recording && !playing && state != RECORDING && (now - busyAt > 1500 || now - waitingSince > 60000)) saveSome();

  // The Pico may have restarted, so repeat what's on screen now and then.
  static uint32_t lastRepeat = 0;
  if (now - lastRepeat > 2000) {
    lastRepeat = now;
    if (length) sendWave();
    sendSlots();
    sendState();
  }

  static int32_t mix[512];
  bool any = false;
  for (auto& v : voices) {
    if (!v.on) continue;
    if (!any) { memset(mix, 0, sizeof mix); any = true; }
    addVoice(v, mix, min<size_t>(frames, 512));
  }
  if (!any) return;
  for (size_t f = 0; f < frames && f < 512; f++)
    for (int c = 0; c < 2; c++) out[2 * f + c] = constrain(out[2 * f + c] + mix[f], -32768, 32767);
}

void setRecording(bool on) { recording = on; }

void command(const uint8_t* p, size_t len) {
  using namespace tdlink;
  auto u16 = [&](int i) { return (int)(p[i] | (p[i + 1] << 8)); };
  switch (len ? p[0] : 0) {
    case OP_GRAB: capture(LEN); break;
    case OP_RECORD: state = RECORDING; recordFrom = heard; sendState(); break;
    case OP_STOP: if (state == RECORDING) capture(heard - recordFrom); break;
    case OP_TRIM:
      if (len < 5 || !length) break;
      finishCopy();
      setTrim((int64_t)u16(1) * SR / 1000, (int64_t)(u16(3) - u16(1)) * SR / 1000);
      break;
    case OP_MODE:
      if (len < 2) break;
      if (p[1] == MODE_MOVE && len >= 4) { moveKind = p[2]; moveNote = p[3]; }
      mode = p[1];
      break;
    case OP_PLAY: if (len >= 3) if (Slot* s = slotFor(p[1], p[2])) playSlot(*s, -1, 110); break;
    case OP_CLEAR: if (len >= 3) clearSlot(p[1], p[2]); break;
  }
}

void midi(uint8_t status, uint8_t d1, uint8_t d2) {
  using namespace tdlink;
  uint8_t type = status & 0xF0, kind = (status & 0x0F) == 9 ? KIND_PAD : KIND_KEY;  // the MPK's pads are on channel 10
  bool pad = kind == KIND_PAD;
  if (type == 0x90 && d2) {
    if (mode == MODE_ASSIGN) {
      if (!length) return;
      mode = MODE_PERFORM;
      assign(kind, d1);
      playTake(-1, 110);                   // so you hear what went there
    } else if (mode == MODE_MOVE) {
      mode = MODE_PERFORM;
      moveSlot(kind, d1);
    } else if (mode == MODE_AUDITION) {
      playTake(pad ? -1 : d1, d2);
    } else if (pad) {
      if (Slot* s = slotFor(kind, d1)) playSlot(*s, -1, d2);
    } else {
      Slot* best = nullptr;                // the nearest key that has a sample; the lower one if it's a tie
      for (auto& s : slots) {
        if (!s.data || s.kind != KIND_KEY) continue;
        int gap = abs(s.note - d1), bestGap = best ? abs(best->note - d1) : 999;
        if (gap < bestGap || (gap == bestGap && s.note < best->note)) best = &s;
      }
      if (best) playSlot(*best, d1, d2);
    }
  } else if ((type == 0x80 || type == 0x90) && !pad) {
    for (auto& v : voices) if (v.on && v.key && v.note == d1 && !v.releasing) stopVoice(v, 0.06f);
  } else if (type == 0xE0) {
    bend = powf(2, ((((int)d2 << 7) | d1) - 8192) / 8192.0f * 2 / 12);
  }
}

bool clearSlot(uint8_t kind, uint8_t note) {
  finishCopy();
  Slot* s = slotFor(kind, note);
  if (!s) return false;
  if (saving.slot == s) stopSaving();
  cutVoices(s->data);
  free(s->data);
  *s = Slot();
  storageFull = false;
  char path[16];
  slotPath(kind, note, path);
  LittleFS.remove(path);
  if (kind == tdlink::KIND_KEY) removeOldKeys();   // or one it replaced could come back after a restart
  sendSlots();
  sendState();
  return true;
}

void printState() {
  int on = 0;
  for (auto& v : voices) on += v.on;
  Serial.printf("SAMPLER state %d, mode %d, from %.3f, start %.3f, length %.3f, %d voices, storage %d, PSRAM free %u\n", state, mode,
                from / (float)SR, start / (float)SR, length / (float)SR, on, storageState(), ESP.getFreePsram());
  for (auto& s : slots) if (s.data) Serial.printf("  %s %u: %.3f s\n", s.kind ? "key" : "pad", s.note, s.len / (float)SR);
}

}  // namespace sampler
