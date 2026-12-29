// TapeDeck Studio: messages between the Pico and the Audio Kit. Shared by both firmwares.
// Both directions run at 2,000,000 baud and use the packets in audio_link.h.
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace tdlink {

constexpr uint8_t MAX_PAYLOAD = 80;  // of the small messages, Pico -> Audio Kit

// Pico -> Audio Kit
enum Type : uint8_t {
  MIDI = 0x01,       // status, data1, data2 (raw MIDI message)
  REC_STATE = 0x05,  // flags (ST_RECORDING, ST_SD_OK), rec seconds (u32 LE); about once a second
  APP_EVENT = 0x06,  // a reply for the phone, exactly as in ble_protocol.h
  SAMPLER = 0x07,    // SamplerOp, then its parameters
  RESEND = 0x08,     // u32 block number: carry on sending audio from there. For when the card was too
                     // slow or a packet was damaged. The Audio Kit remembers the last 7 seconds.
  BEEP = 0x09,       // u16 Hz, u8 ms: a plain blip
  PLAYBACK = 0x20,   // 256 stereo 16-bit frames of a recording. One per AUDIO packet received,
                     // so playback runs on the Audio Kit's clock.
};

enum SamplerOp : uint8_t {
  OP_GRAB = 1,    // take the last 5 s
  OP_RECORD = 2,  // start recording the next 5 s
  OP_STOP = 3,    // ... and stop early
  OP_TRIM = 4,    // u16 start ms, u16 end ms
  OP_MODE = 5,    // SamplerMode; MODE_MOVE is followed by kind, note of the slot to move
  OP_PLAY = 6,    // kind, note: play that slot
  OP_CLEAR = 7,   // kind, note: empty that slot
};

// What keys and pads do.
enum SamplerMode : uint8_t {
  MODE_PERFORM = 0,   // play what's assigned to them
  MODE_AUDITION = 1,  // play the new sample
  MODE_ASSIGN = 2,    // the next one hit gets the new sample
  MODE_MOVE = 3,      // the next one hit gets the slot being moved
};

enum SlotKind : uint8_t { KIND_PAD = 0, KIND_KEY = 1 };
enum SamplerEvent : uint8_t { EVENT_NONE = 0, EVENT_ASSIGNED = 1, EVENT_MOVED = 2, EVENT_NO_ROOM = 3, EVENT_NOTHING = 4 };

enum StatusFlags : uint8_t {
  ST_RECORDING = 1 << 0,
  ST_SD_OK = 1 << 1,
  ST_BLE_CONNECTED = 1 << 2,
};

}  // namespace tdlink
