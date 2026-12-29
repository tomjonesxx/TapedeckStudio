#include "recorder.h"
#include <Arduino.h>
#include <SD.h>
#include <SDFS.h>
#include <SPI.h>
#include "hardware/sync.h"
#include "link_protocol.h"
#include "link_tx.h"

namespace recorder {
namespace {

constexpr int PIN_MISO = 4, PIN_CS = 5, PIN_SCK = 6, PIN_MOSI = 7;
constexpr uint32_t BYTES_PER_SEC = 44100 * 4;
constexpr size_t CHUNK = 8192;
constexpr size_t RING = CHUNK * 11;                 // 90 KB, about half a second
constexpr size_t HEADER = 512;                      // one card sector, so audio stays aligned
constexpr uint32_t UNFINISHED = 0xFFFFFFFF;
constexpr uint32_t SPLIT_BYTES = BYTES_PER_SEC * 3600;  // new file every hour
constexpr uint32_t SAVE_EVERY_MS = 3000;

uint8_t ring[RING] __attribute__((aligned(4)));
volatile uint32_t head = 0, tail = 0;               // total bytes in and out since the start
volatile bool taking = false;                       // interrupt may add audio
volatile uint32_t dropped = 0, maxWaiting = 0;
// Audio blocks are numbered. If one is missing, because it was damaged or there was no room for it
// while the card was busy, the Audio Kit is asked to go back to it.
volatile uint32_t wanted = 0, newest = 0, asks = 0, recovered = 0;
volatile bool fresh = false;                        // the next block is the first
uint32_t askedAt = 0;
bool mounted = false, active = false;
File file;
char fileName[24] = "";
const char* error = "";
int nextNumber = 1;
void (*starting)() = nullptr;
bool splitNow = false;
uint32_t fileBytes = 0, totalBytes = 0, lastSave = 0;

// ---------- Free space ----------
// Counting it means reading the card's whole allocation table, megabytes on a big card, so
// that's done a few KB per poll(). Afterwards it's kept up to date by adding and subtracting.
int64_t freeNow = -1, cardSize = 0;
uint32_t fatSector = 0, entry = 0, entries = 0, freeClusters = 0;  // entries 0: not counting
uint8_t fatBuf[4096] __attribute__((aligned(4)));

// The library keeps its card object to itself; these two let us borrow it.
struct PeekFS : fs::FS { using fs::FS::getImpl; };
struct PeekSD : sdfs::SDFSImpl { using sdfs::SDFSImpl::getFs; };
SdFat* sdfat() { return (static_cast<sdfs::SDFSImpl*>((SDFS.*&PeekFS::getImpl)().get())->*&PeekSD::getFs)(); }

void countSpace() {
  freeNow = -1;
  entry = freeClusters = 0;
  entries = 0;
  int type = sdfat()->vol()->fatType();
  if (type != 16 && type != 32) return;
  fatSector = sdfat()->vol()->fatStartSector();
  entries = sdfat()->vol()->clusterCount() + 2;                    // the first two are reserved
}

void countSome() {
  bool wide = sdfat()->vol()->fatType() == 32;
  uint32_t perSector = wide ? 128 : 256, n = min<uint32_t>(entries - entry, perSector * 8);
  if (!sdfat()->card()->readSectors(fatSector, fatBuf, (n + perSector - 1) / perSector)) { entries = 0; return; }
  for (uint32_t i = 0; i < n; i++) {
    uint32_t v = wide ? ((uint32_t*)fatBuf)[i] & 0x0FFFFFFF : ((uint16_t*)fatBuf)[i];
    if (!v && entry + i >= 2) freeClusters++;
  }
  entry += n;
  fatSector += 8;
  if (entry < entries) return;
  entries = 0;
  freeNow = (int64_t)freeClusters * sdfat()->vol()->bytesPerCluster();
  cardSize = (int64_t)sdfat()->vol()->clusterCount() * sdfat()->vol()->bytesPerCluster();
  Serial.printf("REC card has %lu MB free\n", (unsigned long)(freeNow / 1000000));
}

void put32(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }
void put16(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }

// RIFF, fmt, a filler chunk that pads to one sector, then the audio.
bool writeHeader(File& f, uint32_t dataBytes) {
  uint8_t h[HEADER] = {0};
  memcpy(h, "RIFF", 4);
  put32(h + 4, dataBytes == UNFINISHED ? UNFINISHED : dataBytes + HEADER - 8);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);
  put16(h + 20, 1);
  put16(h + 22, 2);
  put32(h + 24, 44100);
  put32(h + 28, BYTES_PER_SEC);
  put16(h + 32, 4);
  put16(h + 34, 16);
  memcpy(h + 36, "JUNK", 4);
  put32(h + 40, HEADER - 8 - 44);
  memcpy(h + HEADER - 8, "data", 4);
  put32(h + HEADER - 4, dataBytes);
  return f.seek(0) && f.write(h, HEADER) == HEADER;
}

void repair(const char* name) {
  char path[32];
  snprintf(path, sizeof path, "/%s", name);
  File f = SDFS.open(path, "r+");
  if (!f || f.size() < HEADER) return;
  uint8_t h[HEADER];
  if (f.read(h, HEADER) != (int)HEADER) return;
  uint32_t size;
  memcpy(&size, h + HEADER - 4, 4);
  if (memcmp(h, "RIFF", 4) || memcmp(h + HEADER - 8, "data", 4) || size != UNFINISHED) return;
  bool ok = writeHeader(f, (f.size() - HEADER) & ~3u);
  f.close();
  Serial.printf("REC repaired %s: %s\n", name, ok ? "ok" : "FAILED");
}

bool openNext() {
  char path[32];
  for (;; nextNumber++) {
    snprintf(fileName, sizeof fileName, "REC_%04d.wav", nextNumber);
    snprintf(path, sizeof path, "/%s", fileName);
    if (!SDFS.exists(path)) break;
  }
  file = SDFS.open(path, "w+");
  if (!file) return false;
  if (!writeHeader(file, UNFINISHED)) { file.close(); return false; }
  file.flush();
  nextNumber++;
  fileBytes = 0;
  lastSave = millis();
  return true;
}

bool finishFile() {
  bool ok = writeHeader(file, fileBytes);
  file.close();
  return ok;
}

bool writeSome(size_t n) {                          // n never crosses the end of the buffer
  size_t got = file.write(ring + tail % RING, n);
  tail = tail + n;
  fileBytes += got;
  totalBytes += got;
  if (freeNow >= 0) freeNow = max<int64_t>(0, freeNow - got);
  if (got == n) return true;
  dropped = dropped + (n - got);
  return false;
}

void fail(const char* why) {
  taking = false;
  active = false;
  error = why;
  finishFile();
  unmount();
  Serial.printf("REC FAILED: %s\n", why);
}

}  // namespace

void onAudio(uint32_t block, const uint8_t* data, size_t len) {
  if (!taking) return;
  if (fresh) { wanted = newest = block; asks = 0; fresh = false; }
  int32_t ahead = block - wanted;
  if (ahead < -5000) ahead = 0;                     // the Audio Kit restarted: carry on from here
  if (ahead < 0) return;                            // had it already
  if ((int32_t)(block - newest) > 0) newest = block;
  uint32_t waiting = head - tail;
  if (ahead > 0) {
    if (asks < 6) {
      if (waiting > RING / 2 || (asks && millis() - askedAt < 150)) return;  // not until there's room
      uint32_t b = wanted;
      linktx::urgent(tdlink::RESEND, (const uint8_t*)&b, 4);
      askedAt = millis();
      asks = asks + 1;
      return;
    }
  }
  if (len > RING - waiting) return;                 // full: ask for it later
  dropped = dropped + ahead * len;                  // it couldn't be had
  if (asks && !ahead) recovered = recovered + 1;
  asks = 0;
  wanted = block + 1;
  size_t at = head % RING, first = min(len, RING - at);
  memcpy(ring + at, data, first);
  memcpy(ring, data + first, len - first);
  head = head + len;
  if (waiting + len > maxWaiting) maxWaiting = waiting + len;
}

bool mount() {
  if (mounted) return true;
  SPI.setRX(PIN_MISO); SPI.setSCK(PIN_SCK); SPI.setTX(PIN_MOSI);
  if (!SD.begin(PIN_CS, 20000000)) { error = "No SD card"; return false; }
  mounted = true;
  error = "";
  // Until the phone sets the clock, stamp files 1 Jan 1980, which the app shows as unknown.
  SDFS.setTimeCallback([]() -> time_t { time_t t = time(nullptr); return t > 1600000000 ? t : 315532800; });
  int highest = 0;
  Dir d = SDFS.openDir("/");
  while (d.next()) {
    int n = 0;
    if (sscanf(d.fileName().c_str(), "REC_%d.wav", &n) == 1 && n < 100000) highest = max(highest, n);
  }
  if (highest) {
    char last[24];
    snprintf(last, sizeof last, "REC_%04d.wav", highest);
    repair(last);
    strcpy(fileName, last);
  }
  nextNumber = highest + 1;
  countSpace();
  return true;
}

void unmount() { SDFS.end(); mounted = false; entries = 0; freeNow = -1; }
int64_t freeBytes() { return freeNow; }
int64_t cardBytes() { return cardSize; }
void deleted(uint32_t bytes) { if (entries) countSpace(); else if (freeNow >= 0) freeNow += bytes; }
bool cardOk() { return mounted; }

bool start() {
  if (active) return false;
  if (starting) starting();
  head = tail = 0;
  dropped = maxWaiting = recovered = 0;
  fresh = true;
  totalBytes = 0;
  if (!mounted && !mount()) return false;
  taking = true;                                    // keep the audio while the file opens
  if (!openNext()) {                                // card swapped? look again once
    taking = false;
    unmount();
    if (!mount()) return false;
    head = tail = 0;
    fresh = true;
    taking = true;
    if (!openNext()) { taking = false; error = "Can't write to card"; return false; }
  }
  error = "";
  active = true;
  Serial.printf("REC %s\n", fileName);
  return true;
}

void poll() {
  if (mounted && entries && (!active || head - tail < CHUNK / 2)) countSome();
  if (!active) return;
  for (int i = 0; i < 2 && head - tail >= CHUNK; i++)
    if (!writeSome(CHUNK)) { fail("Card write failed"); return; }
  if (millis() - lastSave > SAVE_EVERY_MS) { file.flush(); lastSave = millis(); }
  if (fileBytes >= SPLIT_BYTES || splitNow) {
    splitNow = false;
    uint32_t t0 = millis(), lost = dropped;
    finishFile();
    uint32_t t1 = millis();
    bool ok = openNext();
    Serial.printf("SPLIT finish %lu ms, open %lu ms, lost %lu\n", (unsigned long)(t1 - t0), (unsigned long)(millis() - t1), (unsigned long)(dropped - lost));
    if (!ok) { active = taking = false; error = "Can't write to card"; }
  }
}

bool stop() {
  if (!active) return false;
  // If some of what was played is still on its way, wait for it.
  uint32_t last = newest;
  for (uint32_t t0 = millis(); !fresh && (int32_t)(last - wanted) >= 0 && millis() - t0 < 4000;)
    if (head - tail >= CHUNK && !writeSome(CHUNK)) { fail("Card write failed"); return false; }
  taking = false;
  while (head != tail) {
    size_t n = min((size_t)(head - tail), RING - tail % RING);
    if (!writeSome(min(n, CHUNK))) { fail("Card write failed"); return false; }
  }
  active = false;
  if (!finishFile()) { error = "Card write failed"; unmount(); return false; }
  Serial.printf("STOP %s: %lu bytes, %lu lost, most waiting %lu, recovered %lu\n", fileName,
                (unsigned long)totalBytes, (unsigned long)dropped, (unsigned long)maxWaiting, (unsigned long)recovered);
  return true;
}

uint8_t* buffer(size_t& size) { size = RING; return ring; }
void beforeStart(void (*fn)()) { starting = fn; }
void splitSoon() { splitNow = active; }
bool isRecording() { return active; }
uint32_t seconds() { return totalBytes / BYTES_PER_SEC; }
uint32_t recoveries() { return recovered; }
uint32_t lostBytes() { return dropped; }
uint32_t maxBuffered() { return maxWaiting; }
const char* name() { return fileName; }
const char* lastError() { return error; }

}  // namespace recorder
