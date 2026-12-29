#include "ble_link.h"

#include <Arduino.h>
#include <NimBLEDevice.h>
#include <atomic>
#include <esp_bt.h>

#include "ble_protocol.h"

using namespace tdble;

namespace {

BleHooks hooks;
NimBLECharacteristic* statusChar = nullptr;
NimBLECharacteristic* eventsChar = nullptr;
std::atomic<bool> connected{false};
std::atomic<bool> benchAdvOff{false};
std::atomic<uint8_t> levelL{0}, levelR{0};

// Commands arrive in the Bluetooth task; they are queued and run in our own
// task so slow SD work never holds up Bluetooth or the audio loop.
struct CommandMsg {
  uint16_t len;
  uint8_t data[200];
};
QueueHandle_t commandQueue, eventQueue;

void put32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

void sendEvent(const uint8_t* data, size_t len) {
  if (!connected) return;
  eventsChar->setValue(data, len);
  eventsChar->notify();
  delay(8);  // pace notifications so the phone's queue never overflows
}

void sendResult(uint8_t cmd, bool ok, const char* msg) {
  uint8_t buf[120];
  buf[0] = EV_RESULT;
  buf[1] = cmd;
  buf[2] = ok ? 1 : 0;
  size_t n = strnlen(msg, sizeof(buf) - 3);
  memcpy(buf + 3, msg, n);
  sendEvent(buf, 3 + n);
}

void updateStatus() {
  uint8_t s[16];
  bool recording = hooks.recording();
  s[0] = STATUS_VERSION;
  s[1] = (recording ? ST_RECORDING : 0) | (hooks.sdOk() ? ST_SD_OK : 0);
  put32(s + 2, recording ? hooks.seconds() : 0);
  s[6] = levelL.exchange(0);  // peak since the last status
  s[7] = levelR.exchange(0);
  put32(s + 8, 0);   // free and total space: not measured yet (slow to read on the Pico)
  put32(s + 12, 0);
  statusChar->setValue(s, sizeof(s));
  if (connected) statusChar->notify();
}

void runCommand(const CommandMsg& m) {
  if (m.len == 0) return;
  if (!hooks.sendCommand(m.data, m.len)) sendResult(m.data[0], false, "Recorder not connected");
}

void bleTask(void*) {
  uint32_t lastStatus = 0;
  CommandMsg m;
  for (;;) {
    if (xQueueReceive(commandQueue, &m, pdMS_TO_TICKS(20)) == pdTRUE) runCommand(m);
    while (xQueueReceive(eventQueue, &m, 0) == pdTRUE) sendEvent(m.data, m.len);
    // Each advertisement is a radio burst that the codec hears as a faint tick (-54 dBFS, once a
    // second), so don't advertise while recording. A phone that's already connected stays so.
    NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
    bool want = !connected && !hooks.recording() && !benchAdvOff;
    if (want != adv->isAdvertising()) {
      if (want) adv->start();
      else adv->stop();
    }
    if (millis() - lastStatus >= 500) {  // twice a second is enough for the timer and meters
      updateStatus();
      lastStatus = millis();
    }
  }
}

class ServerCallbacks : public NimBLEServerCallbacks {
  void onConnect(NimBLEServer* s, NimBLEConnInfo& info) override {
    connected = true;
    // Ask for a slow, quiet connection. Every radio event is a current burst that the
    // codec hears as a click (measured: iOS's default ~30 ms connection gave -40 dBFS bursts).
    // 100-150 ms interval, may skip 4 events when idle, 5 s timeout (within Apple's rules).
    s->updateConnParams(info.getConnHandle(), 80, 120, 4, 500);
    Serial.println("BLE: phone connected");
  }
  void onDisconnect(NimBLEServer*, NimBLEConnInfo&, int) override {
    connected = false;
    Serial.println("BLE: phone disconnected");
  }
};

class CommandCallbacks : public NimBLECharacteristicCallbacks {
  void onWrite(NimBLECharacteristic* c, NimBLEConnInfo&) override {
    NimBLEAttValue v = c->getValue();
    CommandMsg m;
    m.len = min<size_t>(v.length(), sizeof(m.data));
    memcpy(m.data, v.data(), m.len);
    xQueueSend(commandQueue, &m, 0);
  }
};

}  // namespace

void bleForwardEvent(const uint8_t* data, size_t len) {
  if (!connected || len > sizeof(CommandMsg::data)) return;
  CommandMsg m;
  m.len = len;
  memcpy(m.data, data, len);
  xQueueSend(eventQueue, &m, 0);
}

void bleBegin(BleHooks h) {
  hooks = h;
  commandQueue = xQueueCreate(8, sizeof(CommandMsg));
  eventQueue = xQueueCreate(24, sizeof(CommandMsg));

  NimBLEDevice::init(DEVICE_NAME);
  // Keep the radio awake between events. Each wake-up pulls a burst of current that the codec
  // hears as a tick (-56 dBFS, several a second with a phone connected); awake, there are none.
  if (esp_bt_sleep_disable() != ESP_OK) Serial.println("BLE: couldn't turn radio sleep off");
  NimBLEDevice::setMTU(185);
  NimBLEServer* server = NimBLEDevice::createServer();
  server->setCallbacks(new ServerCallbacks());
  server->advertiseOnDisconnect(true);

  NimBLEService* svc = server->createService(SERVICE_UUID);
  statusChar = svc->createCharacteristic(STATUS_UUID, NIMBLE_PROPERTY::READ | NIMBLE_PROPERTY::NOTIFY);
  eventsChar = svc->createCharacteristic(EVENTS_UUID, NIMBLE_PROPERTY::NOTIFY);
  NimBLECharacteristic* cmd = svc->createCharacteristic(COMMAND_UUID, NIMBLE_PROPERTY::WRITE);
  cmd->setCallbacks(new CommandCallbacks());
  svc->start();

  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->setName(DEVICE_NAME);
  adv->addServiceUUID(SERVICE_UUID);
  adv->enableScanResponse(true);
  // Advertise about once a second (1022.5 ms, an Apple-recommended value) instead of every
  // ~64 ms: each advertisement is a radio burst the codec hears as a tick.
  adv->setMinInterval(1636);
  adv->setMaxInterval(1636);
  adv->start();

  // Core 0, below the SD writer (priority 5), so recording always wins.
  xTaskCreatePinnedToCore(bleTask, "ble", 6144, nullptr, 2, nullptr, 0);
  Serial.println("BLE: advertising as TapeDeck");
}

void bleSetLevels(uint8_t left, uint8_t right) {
  // Keep the loudest value until the next status goes out.
  if (left > levelL) levelL = left;
  if (right > levelR) levelR = right;
}

bool bleConnected() { return connected; }

bool bleToggleAdvertising() {
  benchAdvOff = !benchAdvOff;
  return !benchAdvOff;
}

bool bleToggleSleep() {
  static bool sleeps = false;  // bleBegin turns it off
  esp_err_t e = sleeps ? esp_bt_sleep_disable() : esp_bt_sleep_enable();
  if (e == ESP_OK) sleeps = !sleeps;
  else Serial.printf("sleep change failed: %d\n", e);
  return sleeps;
}

int bleCyclePower() {
  static const int levels[] = {9, 3, -3, -6, -12};
  static int i = 0;
  i = (i + 1) % 5;
  NimBLEDevice::setPower(levels[i]);
  return NimBLEDevice::getPower();
}

void bleSlowAdvertising() {
  NimBLEAdvertising* adv = NimBLEDevice::getAdvertising();
  adv->stop();
  adv->setMinInterval(1600);  // 1600 x 0.625 ms = 1 s
  adv->setMaxInterval(1600);
  adv->start();
}
