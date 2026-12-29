#include "player.h"
#include <Arduino.h>
#include <SDFS.h>
#include <math.h>
#include "hardware/sync.h"
#include "link_tx.h"
#include "recorder.h"

namespace player {
namespace {

constexpr size_t BLOCK = 1024, CHUNK = 8192;
constexpr uint32_t RATE = 44100 * 4;
constexpr int COLUMNS = 300;

File file, scan;
char fileName[64] = "";
const char* err = "";
uint32_t dataAt = 0, dataLen = 0;           // bytes
uint8_t* ring = nullptr;
size_t ringSize = 0;
volatile uint32_t head = 0, tail = 0;       // bytes of audio read from the card, and sent
volatile bool active = false, fading = false, rising = false, doubled = false;
int32_t seekTo = -1;                        // where to go once the sound has faded out
uint8_t waveform[COLUMNS];
int column = 0;

bool take(uint8_t* out) {                   // from interrupts, for link_tx
  if (!active) return false;
  // At 2x, two blocks of the file go into one.
  uint32_t have = head - tail, want = doubled ? BLOCK * 2 : BLOCK, n = min<uint32_t>(have, want);
  bool last = head >= dataLen;
  if (!last && have < want) return false;   // the card is behind; try again next time
  int16_t* s = (int16_t*)out;
  if (doubled) {
    for (uint32_t i = 0; i < BLOCK / 4; i++) {
      const int16_t* a = i * 8 + 8 <= n ? (const int16_t*)(ring + (tail + i * 8) % ringSize) : nullptr;
      const int16_t* b = a ? (const int16_t*)(ring + (tail + i * 8 + 4) % ringSize) : nullptr;
      for (int c = 0; c < 2; c++) s[2 * i + c] = a ? (a[c] + b[c]) / 2 : 0;
    }
  } else {
    memcpy(out, ring + tail % ringSize, n); // blocks never cross the end of the buffer
    memset(out + n, 0, BLOCK - n);
  }
  if (rising) {                             // so starting partway through doesn't click
    for (int i = 0; i < 256; i++) for (int c = 0; c < 2; c++) s[2 * i + c] = s[2 * i + c] * i / 256;
    rising = false;
  }
  if (fading) {                             // so pausing doesn't click
    for (int i = 0; i < 256; i++) for (int c = 0; c < 2; c++) s[2 * i + c] = s[2 * i + c] * (255 - i) / 256;
  }
  tail = tail + n;
  if (fading || tail >= dataLen) active = fading = false;
  return true;
}

// Finds the audio in a WAV file. Ours start at 512; older ones at 44.
bool readHeader() {
  uint8_t h[512] __attribute__((aligned(4)));
  int n = file.read(h, sizeof h);
  if (n < 44 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4)) return false;
  bool ok = false;
  for (int i = 12; i + 8 <= n;) {
    uint32_t len;
    memcpy(&len, h + i + 4, 4);
    if (!memcmp(h + i, "fmt ", 4) && i + 24 <= n) {
      uint16_t kind, channels, bits; uint32_t rate;
      memcpy(&kind, h + i + 8, 2); memcpy(&channels, h + i + 10, 2);
      memcpy(&rate, h + i + 12, 4); memcpy(&bits, h + i + 22, 2);
      ok = kind == 1 && channels == 2 && rate == 44100 && bits == 16;
    }
    if (!memcmp(h + i, "data", 4)) {
      dataAt = i + 8;
      dataLen = min<uint32_t>(len, file.size() - dataAt) & ~3u;
      return ok && dataLen > 0;
    }
    if (len > sizeof h) return false;
    i += 8 + len + (len & 1);
  }
  return false;
}

// One column: a short look at that part of the file. Reading it all would take minutes for a long one.
void scanColumn() {
  static int16_t part[512];
  uint32_t at = (uint32_t)((uint64_t)dataLen * column / COLUMNS) & ~3u;
  int peak = 0;
  if (scan.seek(dataAt + at)) {
    int n = scan.read((uint8_t*)part, min<uint32_t>(sizeof part, dataLen - at));
    for (int i = 0; i < n / 2; i++) peak = max(peak, abs((int)part[i]));
  }
  waveform[column++] = (uint8_t)(255 * powf(min(peak, 32767) / 32767.0f, 0.6f));
}

}  // namespace

void begin() { linktx::playbackSource(take); recorder::beforeStart(halt); }

bool open(const char* n) {
  close();
  snprintf(fileName, sizeof fileName, "%s", n);
  String path = String("/") + n;
  err = "";
  file = SDFS.open(path.c_str(), "r");
  if (!file || !readHeader()) { err = "Can't play this file"; file.close(); return false; }
  scan = SDFS.open(path.c_str(), "r");
  column = 0;
  head = tail = 0;
  seekTo = -1;
  doubled = false;
  return true;
}

void close() {
  halt();
  if (file) file.close();
  if (scan) scan.close();
  dataLen = 0;
}

void play() {
  if (!file || active) return;
  if (recorder::isRecording()) { err = "Stop recording to play this"; return; }
  err = "";
  if (tail >= dataLen) tail = 0;
  ring = recorder::buffer(ringSize);
  uint32_t from = tail & ~(uint32_t)(BLOCK - 1);
  file.seek(dataAt + from);
  head = tail = from;
  // The buffer is a whole number of chunks and is indexed by position, so start on a chunk.
  uint32_t skip = from % CHUNK;
  if (skip) { file.seek(dataAt + from - skip); head = tail = from - skip; }
  fading = false;
  rising = head > 0;
  active = true;
}

void pause() { seekTo = -1; if (active) fading = true; }

void seek(uint32_t ms) {
  if (!file) return;
  uint32_t at = min<uint64_t>((uint64_t)ms * RATE / 1000, dataLen) & ~(uint32_t)(BLOCK - 1);
  if (active) { seekTo = at; fading = true; }  // poll() carries on from there
  else if (seekTo >= 0) seekTo = at;
  else head = tail = at;
}

void setFast(bool on) { doubled = on; }
bool fast() { return doubled; }

void halt() {
  uint32_t irq = save_and_disable_interrupts();
  active = fading = false;
  seekTo = -1;
  restore_interrupts(irq);
}

void poll() {
  if (seekTo >= 0 && !active) {
    head = tail = seekTo;
    seekTo = -1;
    if (tail < dataLen) play();
  }
  for (int i = 0; i < 3 && active && head < dataLen && ringSize - (head - tail) >= CHUNK; i++) {
    uint32_t n = min<uint32_t>(CHUNK, dataLen - head);
    int got = file.read(ring + head % ringSize, n);
    if (got <= 0) { err = "Card read failed"; halt(); return; }
    head = head + got;
    if ((uint32_t)got < n) { dataLen = head; return; }
  }
  if (scan && column < COLUMNS && !recorder::isRecording() && (!active || head - tail > ringSize / 2 || head >= dataLen))
    for (int i = 0; i < 2 && column < COLUMNS; i++) scanColumn();
}

bool playing() { return active || seekTo >= 0; }
const char* name() { return fileName; }
const char* error() { return err; }
uint32_t position() { return (uint64_t)(seekTo >= 0 ? (uint32_t)seekTo : (uint32_t)tail) * 1000 / RATE; }
uint32_t length() { return (uint64_t)dataLen * 1000 / RATE; }
const uint8_t* wave() { return waveform; }
int waveReady() { return column; }

}  // namespace player
