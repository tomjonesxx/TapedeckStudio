// TapeDeck Studio — Pico front-panel bench test.
//
// What it does:
//   * Core 1 runs a USB host on GP2/GP3 (the USB-A socket) for the MPK Mini Play mk3.
//   * Every note, pad hit and knob move is printed to the USB serial monitor
//     and forwarded to the ESP32 over UART (GP0 TX, GP1 RX) using link_protocol.h.
//   * RECORD button (GP14) toggles the arcade button LED (GP16 -> AO3400 gate).
//   * SAMPLE button (GP15) is reported as down/up.
//
// Wiring:
//   USB-A breakout: D+ -> GP2, D- -> GP3, VBUS -> 5 V rail, GND -> GND
//   Buttons: between the GPIO and GND (internal pull-ups are used)
//   LED: GP16 -> 100 R -> AO3400 gate, 100 k gate to GND; LED between +V and drain
//   ESP32 link: GP0 -> ESP32 RX, GP1 <- ESP32 TX, common GND
#include <Arduino.h>
#include "pio_usb.h"
#include "Adafruit_TinyUSB.h"
#include "pico/util/queue.h"
#include "link_protocol.h"

constexpr uint8_t PIN_USB_DP = 2;  // D- must be the next pin (GP3)
constexpr uint8_t PIN_UART_TX = 0;
constexpr uint8_t PIN_UART_RX = 1;
constexpr uint8_t PIN_BTN_RECORD = 14;
constexpr uint8_t PIN_BTN_SAMPLE = 15;
constexpr uint8_t PIN_REC_LED = 16;

Adafruit_USBH_Host USBHost;
queue_t midiQueue;  // core 1 (USB host) -> core 0 (serial, UART)

struct MidiMsg {
  uint8_t bytes[3];
};

// ---------- Core 1: USB host ----------

void setup1() {
  rp2040.fifo.pop();  // blocks until core 0 has set up the queue

  pio_usb_configuration_t pio_cfg = PIO_USB_DEFAULT_CONFIG;
  pio_cfg.pin_dp = PIN_USB_DP;
  USBHost.configure_pio_usb(1, &pio_cfg);
  USBHost.begin(1);
}

void loop1() { USBHost.task(); }

extern "C" {
void tuh_midi_mount_cb(uint8_t idx, const tuh_midi_mount_cb_t* info) {
  (void)info;
  MidiMsg m = {{0xFF, 1, idx}};  // internal marker: device mounted
  queue_try_add(&midiQueue, &m);
}

void tuh_midi_umount_cb(uint8_t idx) {
  MidiMsg m = {{0xFF, 0, idx}};  // internal marker: device removed
  queue_try_add(&midiQueue, &m);
}

void tuh_midi_rx_cb(uint8_t idx, uint32_t xferred_bytes) {
  (void)xferred_bytes;
  uint8_t packet[4];
  while (tuh_midi_packet_read(idx, packet)) {
    uint8_t cin = packet[0] & 0x0F;
    // Channel voice messages only (note on/off, CC, pitch bend, etc.).
    if (cin >= 0x8 && cin <= 0xE) {
      MidiMsg m = {{packet[1], packet[2], packet[3]}};
      queue_try_add(&midiQueue, &m);
    }
  }
}
}

// ---------- Core 0: front panel, serial, UART ----------

void sendFrame(uint8_t type, const uint8_t* payload, uint8_t len) {
  uint8_t frame[tdlink::MAX_PAYLOAD + 4];
  size_t n = tdlink::encode(type, payload, len, frame);
  Serial1.write(frame, n);
}

const char* noteName(uint8_t note) {
  static const char* names[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
  static char buf[8];
  snprintf(buf, sizeof(buf), "%s%d", names[note % 12], note / 12 - 1);
  return buf;
}

void printMidi(const MidiMsg& m) {
  uint8_t type = m.bytes[0] & 0xF0;
  uint8_t ch = (m.bytes[0] & 0x0F) + 1;
  switch (type) {
    case 0x90:
      if (m.bytes[2] > 0) {
        Serial.printf("NOTE ON  %-4s vel %3u  ch %u%s\n", noteName(m.bytes[1]), m.bytes[2], ch,
                      ch == 10 ? "  (pad)" : "");
        break;
      }
      [[fallthrough]];
    case 0x80:
      Serial.printf("NOTE OFF %-4s         ch %u\n", noteName(m.bytes[1]), ch);
      break;
    case 0xB0:
      Serial.printf("CC %3u = %3u  ch %u\n", m.bytes[1], m.bytes[2], ch);
      break;
    case 0xE0:
      Serial.printf("PITCH BEND %d  ch %u\n", ((m.bytes[2] << 7) | m.bytes[1]) - 8192, ch);
      break;
    default:
      Serial.printf("MIDI %02X %02X %02X\n", m.bytes[0], m.bytes[1], m.bytes[2]);
  }
}

struct Button {
  uint8_t pin;
  uint8_t id;
  bool down = false;
  uint32_t lastChange = 0;

  // Returns +1 on press, -1 on release, 0 otherwise.
  int poll() {
    bool now = digitalRead(pin) == LOW;
    if (now != down && millis() - lastChange > 20) {
      down = now;
      lastChange = millis();
      uint8_t p[2] = {id, (uint8_t)down};
      sendFrame(tdlink::BUTTON, p, 2);
      return down ? 1 : -1;
    }
    return 0;
  }
};

Button recordBtn{PIN_BTN_RECORD, tdlink::BTN_RECORD};
Button sampleBtn{PIN_BTN_SAMPLE, tdlink::BTN_SAMPLE};
bool recLed = false;

void setup() {
  queue_init(&midiQueue, sizeof(MidiMsg), 64);

  Serial.begin(115200);
  Serial1.setTX(PIN_UART_TX);
  Serial1.setRX(PIN_UART_RX);
  Serial1.begin(tdlink::BAUD);

  pinMode(PIN_BTN_RECORD, INPUT_PULLUP);
  pinMode(PIN_BTN_SAMPLE, INPUT_PULLUP);
  pinMode(PIN_REC_LED, OUTPUT);
  digitalWrite(PIN_REC_LED, LOW);

  rp2040.fifo.push(1);  // let core 1 start the USB host
  delay(1500);          // give the serial monitor time to attach
  Serial.println("TapeDeck Pico bench: plug the MPK into the USB-A socket.");
}

void loop() {
  MidiMsg m;
  while (queue_try_remove(&midiQueue, &m)) {
    if (m.bytes[0] == 0xFF) {
      Serial.println(m.bytes[1] ? "MIDI keyboard connected" : "MIDI keyboard removed");
      continue;
    }
    printMidi(m);
    sendFrame(tdlink::MIDI, m.bytes, 3);
  }

  if (recordBtn.poll() == 1) {
    recLed = !recLed;
    digitalWrite(PIN_REC_LED, recLed);
    Serial.println(recLed ? "RECORD button: LED on" : "RECORD button: LED off");
  }
  int s = sampleBtn.poll();
  if (s) Serial.println(s > 0 ? "SAMPLE down" : "SAMPLE up");
}
