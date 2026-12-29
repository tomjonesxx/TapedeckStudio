#include "recorder.h"

namespace {
void put32(uint8_t* p, uint32_t v) {
  p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24;
}
void put16(uint8_t* p, uint16_t v) {
  p[0] = v; p[1] = v >> 8;
}
}  // namespace

bool Recorder::begin(fs::FS& fs) {
  fs_ = &fs;
  ring_ = (uint8_t*)ps_malloc(RING_SIZE);
  chunk_ = (uint8_t*)malloc(CHUNK);  // internal RAM: faster for SD DMA
  stopped_ = xSemaphoreCreateBinary();
  if (!ring_ || !chunk_ || !stopped_) return false;
  xTaskCreatePinnedToCore(taskEntry, "sdwriter", 4096, this, 5, &task_, 0);
  return true;
}

bool Recorder::nextFileName() {
  for (int i = 1; i < 10000; i++) {
    snprintf(name_, sizeof(name_), "/REC_%04d.wav", i);
    if (!fs_->exists(name_)) return true;
  }
  return false;
}

void Recorder::writeHeader(uint32_t dataBytes) {
  uint8_t h[44];
  memcpy(h, "RIFF", 4);
  put32(h + 4, 36 + dataBytes);
  memcpy(h + 8, "WAVEfmt ", 8);
  put32(h + 16, 16);
  put16(h + 20, 1);  // PCM
  put16(h + 22, CHANNELS);
  put32(h + 24, SAMPLE_RATE);
  put32(h + 28, BYTES_PER_SEC);
  put16(h + 32, CHANNELS * BITS / 8);
  put16(h + 34, BITS);
  memcpy(h + 36, "data", 4);
  put32(h + 40, dataBytes);

  size_t end = file_.position();
  file_.seek(0);
  file_.write(h, sizeof(h));
  if (end > sizeof(h)) file_.seek(end);
  file_.flush();
}

bool Recorder::start() {
  if (recording_ || !fs_) return false;
  if (!nextFileName()) return false;
  file_ = fs_->open(name_, FILE_WRITE);
  if (!file_) return false;
  writeHeader(0);
  fileBytes_ = 0;
  dataBytes_ = 0;
  dropped_ = 0;
  head_ = 0;
  tail_ = 0;
  stopRequested_ = false;
  recording_ = true;
  return true;
}

void Recorder::stop() {
  if (!recording_) return;
  stopRequested_ = true;
  xSemaphoreTake(stopped_, pdMS_TO_TICKS(5000));  // writer drains and closes
}

size_t Recorder::available() const {
  return (head_.load() + RING_SIZE - tail_.load()) % RING_SIZE;
}

void Recorder::push(const uint8_t* data, size_t len) {
  if (!recording_ || stopRequested_) return;
  size_t free = RING_SIZE - 1 - available();
  if (len > free) {
    dropped_ += len;
    return;
  }
  size_t h = head_.load();
  size_t first = min(len, RING_SIZE - h);
  memcpy(ring_ + h, data, first);
  memcpy(ring_, data + first, len - first);
  head_ = (h + len) % RING_SIZE;
}

void Recorder::taskEntry(void* self) { static_cast<Recorder*>(self)->taskLoop(); }

void Recorder::taskLoop() {
  uint32_t lastHeader = millis();
  for (;;) {
    if (!recording_) {
      vTaskDelay(pdMS_TO_TICKS(20));
      continue;
    }
    bool stopping = stopRequested_;
    size_t avail = available();

    if (avail >= CHUNK || (stopping && avail > 0)) {
      size_t n = min(avail, CHUNK);
      size_t t = tail_.load();
      size_t first = min(n, RING_SIZE - t);
      memcpy(chunk_, ring_ + t, first);
      memcpy(chunk_ + first, ring_, n - first);
      tail_ = (t + n) % RING_SIZE;
      if (!dryRun && file_.write(chunk_, n) != n) dropped_ += n;  // card refused it
      fileBytes_ += n;
      dataBytes_ += n;
    } else if (!stopping) {
      vTaskDelay(pdMS_TO_TICKS(10));
    }

    if (millis() - lastHeader > HEADER_EVERY_MS) {
      if (!dryRun) writeHeader(fileBytes_);
      lastHeader = millis();
    }

    // Hourly split: close this file and carry on in the next one.
    if (fileBytes_ >= SPLIT_BYTES && !stopping) {
      writeHeader(fileBytes_);
      file_.close();
      if (nextFileName() && (file_ = fs_->open(name_, FILE_WRITE))) {
        writeHeader(0);
        fileBytes_ = 0;
      } else {
        recording_ = false;  // card full or failed: stop cleanly
      }
    }

    if (stopping && available() == 0) {
      if (!dryRun) writeHeader(fileBytes_);
      file_.close();
      if (dryRun) fs_->remove(name_);
      recording_ = false;
      xSemaphoreGive(stopped_);
    }
  }
}
