// Runs the phone's commands (common/ble_protocol.h). The Audio Kit has the Bluetooth radio and
// passes them over; replies go back the same way.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace app {
// sendEvent sends one reply; recordingChanged refreshes the screen after a start or stop.
void begin(void (*sendEvent)(const uint8_t* data, uint8_t len));
void poll();
}
