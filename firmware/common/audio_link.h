// TapeDeck Studio: the packets between the Audio Kit and the Pico, 2,000,000 baud, 8N1.
// Audio Kit IO22 -> Pico GP1: audio, status and sampler screen data (types below).
// Pico GP0 -> Audio Kit: controls and playback (types in link_protocol.h).
//
// Packet: A5 5A type seq lenLo lenHi [payload] crcLo crcHi
// CRC-16/CCITT over type, seq, len and payload. seq goes up by one per packet.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace audiolink {

constexpr uint32_t BAUD = 2000000;
constexpr uint8_t SYNC1 = 0xA5, SYNC2 = 0x5A;
constexpr size_t HEADER = 6;
constexpr size_t SHAPE = 25, SHAPE_BYTES = 2 + SHAPE, MAX_SLOTS = 24;
constexpr size_t MAX_PAYLOAD = 2048;  // 512 stereo 16-bit frames

enum Type : uint8_t {
  AUDIO = 1,   // u32 block number, then 256 frames of 16-bit stereo, 44.1 kHz, little endian
  STATUS = 2,  // tdlink::StatusFlags, 4 unused, peak L, peak R (0..255)
  APP_COMMAND = 3,  // a phone command, exactly as in ble_protocol.h (opcode, then payload)
  SAMPLE_WAVE = 4,   // 300 bytes: loudness of each 1/60 s of the sampler's 5 s, 255 = loudest
  SAMPLE_STATE = 5,  // struct SampleState
  SAMPLE_SHAPES = 7,   // for each filled slot: kind, note, SHAPE bytes: its loudness from start to end, 255 = loudest
  SAMPLE_SLOTS = 6,  // for each filled slot: kind, note, u16 length ms
};

struct __attribute__((packed)) SampleState {
  uint8_t state;              // 0 empty, 1 ready, 2 recording
  uint8_t take;               // goes up by one with every new sample
  uint16_t from, start, end;  // ms within the 5 s. Nothing before `from` belongs to the sample
  uint8_t eventId;            // goes up by one with every event
  uint8_t event, kind, note;  // tdlink::SamplerEvent, and the slot it's about
  uint8_t storage;            // 0 all saved, 1 waiting to save, 2 full: won't survive power-off
};

struct CrcTable {
  uint16_t t[256];
  constexpr CrcTable() : t() {
    for (int i = 0; i < 256; i++) {
      uint16_t c = (uint16_t)(i << 8);
      for (int b = 0; b < 8; b++) c = (uint16_t)((c & 0x8000) ? (c << 1) ^ 0x1021 : c << 1);
      t[i] = c;
    }
  }
};
static const CrcTable crcTable;

inline uint16_t crc16(const uint8_t* p, size_t n, uint16_t c = 0xFFFF) {
  while (n--) c = (uint16_t)((c << 8) ^ crcTable.t[(c >> 8) ^ *p++]);
  return c;
}

// Builds a packet into out (needs len + 8 bytes). Returns its size.
inline size_t encode(uint8_t type, uint8_t seq, const uint8_t* data, size_t len, uint8_t* out) {
  out[0] = SYNC1; out[1] = SYNC2; out[2] = type; out[3] = seq; out[4] = (uint8_t)len; out[5] = (uint8_t)(len >> 8);
  for (size_t i = 0; i < len; i++) out[HEADER + i] = data[i];
  uint16_t crc = crc16(out + 2, len + 4);
  out[HEADER + len] = (uint8_t)crc; out[HEADER + len + 1] = (uint8_t)(crc >> 8);
  return len + HEADER + 2;
}

}  // namespace audiolink
