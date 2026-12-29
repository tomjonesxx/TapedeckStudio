#include "app_commands.h"
#include <Arduino.h>
#include <SDFS.h>
#include <sys/time.h>
#include "audio_rx.h"
#include "ble_protocol.h"
#include "recorder.h"

using namespace tdble;

namespace app {
namespace {

void (*send)(const uint8_t*, uint8_t);
Dir dir;
bool listing = false;
uint16_t listed = 0;

void result(uint8_t cmd, bool ok, const char* msg) {
  uint8_t b[64] = {EV_RESULT, cmd, (uint8_t)ok};
  size_t n = strnlen(msg, sizeof b - 3);
  memcpy(b + 3, msg, n);
  send(b, 3 + n);
}

// A plain file name: no folders, ends in .wav.
bool validName(const char* name) {
  size_t n = strlen(name);
  if (n < 5 || n > 60 || strchr(name, '/') || name[0] == '.') return false;
  return strcasecmp(name + n - 4, ".wav") == 0;
}
bool inUse(const char* name) { return recorder::isRecording() && !strcasecmp(recorder::name(), name); }

void setClock(const uint8_t* p) {
  int64_t unix; int16_t offsetMin;
  memcpy(&unix, p, 8);
  memcpy(&offsetMin, p + 8, 2);
  char tz[24];  // POSIX counts the other way: UTC+1 is "LOC-01:00"
  int a = abs(offsetMin);
  snprintf(tz, sizeof tz, "LOC%c%02d:%02d", offsetMin >= 0 ? '-' : '+', a / 60, a % 60);
  setenv("TZ", tz, 1);
  tzset();
  timeval tv = {(time_t)unix, 0};
  settimeofday(&tv, nullptr);
  Serial.printf("APP clock set, %s\n", tz);
}

void listStep() {  // one file at a time, so recording and the screen keep going
  uint8_t b[72];
  while (dir.next()) {
    String name = dir.fileName();
    if (!dir.isFile() || !validName(name.c_str())) continue;
    uint32_t size = dir.fileSize();
    time_t t = dir.fileTime();
    uint32_t when = t > 1600000000 ? (uint32_t)t : 0;
    b[0] = EV_FILE;
    memcpy(b + 1, &size, 4);
    memcpy(b + 5, &when, 4);
    memcpy(b + 9, name.c_str(), name.length());
    send(b, 9 + name.length());
    listed++;
    return;
  }
  listing = false;
  uint8_t end[3] = {EV_LIST_END, (uint8_t)listed, (uint8_t)(listed >> 8)};
  send(end, 3);
  Serial.printf("APP listed %u\n", listed);
}

void run(const uint8_t* d, size_t len) {
  uint8_t op = d[0];
  char text[130] = {0};
  memcpy(text, d + 1, min(len - 1, sizeof text - 2));
  switch (op) {
    case CMD_START: {
      bool ok = recorder::start();
      result(op, ok, ok ? "Recording" : recorder::isRecording() ? "Already recording" : recorder::lastError());
      break;
    }
    case CMD_STOP: {
      bool was = recorder::isRecording(), ok = recorder::stop();
      result(op, ok, ok ? "Stopped" : was ? recorder::lastError() : "Wasn't recording");
      break;
    }
    case CMD_SET_TIME:
      if (len >= 11) setClock(d + 1);
      break;
    case CMD_LIST:
      if (!recorder::cardOk()) { result(op, false, "No SD card"); break; }
      dir = SDFS.openDir("/");
      listed = 0;
      listing = true;
      break;
    case CMD_DELETE: {
      bool ok = recorder::cardOk() && validName(text) && !inUse(text);
      uint32_t size = 0;
      if (ok) {
        String path = String("/") + text;
        File f = SDFS.open(path.c_str(), "r");
        if (f) { size = f.size(); f.close(); }
        ok = SDFS.remove(path.c_str());
      }
      if (ok) recorder::deleted(size);
      result(op, ok, ok ? "Deleted" : "Couldn't delete that recording");
      break;
    }
    case CMD_RENAME: {
      const char* to = text + strlen(text) + 1;
      bool ok = recorder::cardOk() && validName(text) && to < text + sizeof text && validName(to) && !inUse(text);
      if (ok) {
        String a = String("/") + text, b = String("/") + to;
        ok = !SDFS.exists(b.c_str()) && SDFS.rename(a.c_str(), b.c_str());
      }
      result(op, ok, ok ? "Renamed" : "Couldn't rename (name taken or invalid)");
      break;
    }
  }
}

}  // namespace

void begin(void (*sendEvent)(const uint8_t*, uint8_t)) { send = sendEvent; }

void poll() {
  audiorx::Command c;
  if (!listing && audiorx::takeCommand(c)) run(c.data, c.len);
  if (listing) listStep();
}

}  // namespace app
