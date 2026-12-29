// TapeDeck Studio — Bluetooth LE protocol between the Audio Kit and the iPhone app.
// The app (TapeDeckApp/TapeDeck/BLEProtocol.swift) mirrors these numbers; change both together.
// All integers little-endian.
#pragma once
#include <stdint.h>

namespace tdble {

constexpr const char* DEVICE_NAME = "TapeDeck";
constexpr const char* SERVICE_UUID = "4DAAFC9F-1818-4F61-AECE-C7A3829C4975";

// STATUS (read + notify, ~5x a second while connected), 16 bytes:
//   u8 version (1), u8 flags, u32 recording seconds, u8 level L, u8 level R
//   (0..255 = -60..0 dBFS), u32 SD free MB, u32 SD total MB
constexpr const char* STATUS_UUID = "4827D53A-1B85-4F3A-AE32-5ECE2F578403";
constexpr uint8_t STATUS_VERSION = 1;
enum StatusFlags : uint8_t { ST_RECORDING = 1 << 0, ST_SD_OK = 1 << 1 };

// COMMAND (write): u8 opcode, then the payload.
constexpr const char* COMMAND_UUID = "918401AA-4DF6-4A81-B527-6C387E182EA0";
enum Command : uint8_t {
  CMD_START = 0x01,     // start recording
  CMD_STOP = 0x02,      // stop recording
  CMD_SET_TIME = 0x03,  // i64 unix seconds, i16 UTC offset in minutes
  CMD_LIST = 0x10,      // list recordings: FILE events then LIST_END
  CMD_DELETE = 0x11,    // file name (UTF-8, no slash)
  CMD_RENAME = 0x12,    // old name, 0x00, new name
};

// EVENTS (notify): u8 event, then the payload.
constexpr const char* EVENTS_UUID = "46B3485D-533D-4431-8D1A-F50EDDACC5D3";
enum Event : uint8_t {
  EV_FILE = 0x10,      // u32 size bytes, u32 modified (unix seconds, 0 = unknown), name
  EV_LIST_END = 0x11,  // u16 file count
  EV_RESULT = 0x20,    // u8 command, u8 ok (1/0), message (UTF-8)
};

}  // namespace tdble
