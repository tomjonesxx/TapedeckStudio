// Crash-safe WAV recorder.
//
// The audio loop pushes PCM into a ring buffer in PSRAM; a separate task on
// core 0 drains it to the SD card in large chunks, so slow SD writes never
// stall the audio. The WAV header is rewritten every few seconds, so a pulled
// plug loses at most that much of the take.
#pragma once
#include <Arduino.h>
#include <FS.h>
#include <atomic>

class Recorder {
 public:
  static constexpr uint32_t SAMPLE_RATE = 44100;
  static constexpr uint16_t CHANNELS = 2;
  static constexpr uint16_t BITS = 16;
  static constexpr uint32_t BYTES_PER_SEC = SAMPLE_RATE * CHANNELS * BITS / 8;

  bool begin(fs::FS& fs);
  bool start();  // opens the next REC_####.wav
  void stop();   // drains the buffer, fixes the header, closes the file
  bool isRecording() const { return recording_.load(); }

  // Called from the audio loop. Never blocks; counts bytes dropped if the buffer is full.
  void push(const uint8_t* data, size_t len);

  // Bench: do everything a recording does except the card writes. Set before start();
  // the empty file is deleted on stop.
  std::atomic<bool> dryRun{false};

  uint32_t secondsRecorded() const { return dataBytes_.load() / BYTES_PER_SEC; }
  uint32_t droppedBytes() const { return dropped_.load(); }
  const char* currentName() const { return name_; }

 private:
  static void taskEntry(void* self);
  void taskLoop();
  size_t available() const;
  void writeHeader(uint32_t dataBytes);
  bool nextFileName();

  static constexpr size_t RING_SIZE = 256 * 1024;  // ~1.5 s of stereo audio
  static constexpr size_t CHUNK = 16 * 1024;        // SD write size
  static constexpr uint32_t HEADER_EVERY_MS = 3000;
  static constexpr uint32_t SPLIT_BYTES = BYTES_PER_SEC * 3600;  // new file every hour

  fs::FS* fs_ = nullptr;
  File file_;
  char name_[24] = {0};
  uint8_t* ring_ = nullptr;
  uint8_t* chunk_ = nullptr;
  std::atomic<size_t> head_{0}, tail_{0};
  std::atomic<bool> recording_{false};
  std::atomic<bool> stopRequested_{false};
  std::atomic<uint32_t> dataBytes_{0};
  std::atomic<uint32_t> dropped_{0};
  uint32_t fileBytes_ = 0;
  TaskHandle_t task_ = nullptr;
  SemaphoreHandle_t stopped_ = nullptr;
};
