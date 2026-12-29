// TapeDeck Studio — Bluetooth LE link to the iPhone app (see common/ble_protocol.h).
#pragma once
#include <stddef.h>
#include <stdint.h>

// Recording and files live on the Pico: this side passes the phone's commands over and
// the Pico's replies back.
struct BleHooks {
  bool (*sendCommand)(const uint8_t* data, size_t len);  // to the Pico; false if it isn't there
  bool (*recording)();
  bool (*sdOk)();
  uint32_t (*seconds)();
};

void bleBegin(BleHooks hooks);
// A reply from the Pico, to pass to the phone. Never blocks.
void bleForwardEvent(const uint8_t* data, size_t len);
// Called from the audio loop with the latest meter values (0..255).
void bleSetLevels(uint8_t left, uint8_t right);
bool bleConnected();
// Bench: pause/resume advertising. Returns true if now advertising.
bool bleToggleAdvertising();
int bleCyclePower();
bool bleToggleSleep();  // bench: returns true if the radio may sleep between events
void bleSlowAdvertising();
