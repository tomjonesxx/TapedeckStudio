// TapeDeck Studio — ESP32-A1S Audio Kit: the audio side.
//
//   * Line-in (3.5 mm) passes straight through to the headphone/speaker outputs.
//   * Everything it hears is streamed to the Pico, which records it to its own microSD card.
//     This board's card slot stays empty: writing to it made the audio chip hiss.
//   * Bluetooth: passes the iPhone app's commands to the Pico and the replies back.
//
// The ESP32-A1S hides its audio chip inside the metal can, and there are three
// versions of the board. The firmware finds out which one it is on at startup.
#include <Arduino.h>
#include <Wire.h>
#include "AudioTools.h"
#include "AudioTools/AudioLibs/AudioBoardStream.h"
#include "link_protocol.h"
#include "ble_protocol.h"
#include "audio_link.h"
#include "ble_link.h"
#include "sampler.h"
#include "playback.h"
#include "topbit.h"

// Link to the Pico: IO23 = from Pico GP0, IO22 = to Pico GP1. Both 2 Mbaud.
// (Not IO19: it has a capacitor that rounds off anything faster than 38,400 baud.)
// The pins are also a key (don't press it) and LED D4 (it will flicker).
const int LINK_RX = 23, LINK_TX = 22;

uint32_t linkPackets = 0, linkBad = 0, linkMissing = 0;
bool fastLinkOn = false;
void fastLinkBegin() {
  Serial1.setTxBufferSize(8192);  // about 40 ms
  Serial1.begin(audiolink::BAUD, SERIAL_8N1, -1, LINK_TX);
  fastLinkOn = true;
}
SemaphoreHandle_t linkLock = xSemaphoreCreateMutex();  // the audio loop and Bluetooth both send
void sendPacket(uint8_t type, const uint8_t* data, size_t len) {
  static uint8_t seq = 0;
  if (!fastLinkOn) return;
  xSemaphoreTake(linkLock, portMAX_DELAY);
  uint8_t h[audiolink::HEADER] = {audiolink::SYNC1, audiolink::SYNC2, type, seq++, (uint8_t)len, (uint8_t)(len >> 8)};
  uint16_t crc = audiolink::crc16(data, len, audiolink::crc16(h + 2, 4));
  uint8_t tail[2] = {(uint8_t)crc, (uint8_t)(crc >> 8)};
  Serial1.write(h, sizeof h);
  Serial1.write(data, len);
  Serial1.write(tail, sizeof tail);
  xSemaphoreGive(linkLock);
}

// ---------- Audio to the Pico ----------
// Every block has a number, and the last 7 seconds are kept, so the Pico can ask for some again.
// The link is about 10% faster than the audio, so after a hiccup it catches up again.
constexpr uint32_t BLOCK_BYTES = 1024, KEEP = 1200;
uint8_t* kept = nullptr;
uint32_t blocksIn = 0, nextOut = 0, resends = 0;

void pumpAudio() {
  // Leave room for the small packets, so sending those never has to wait.
  while (nextOut != blocksIn && Serial1.availableForWrite() >= (int)BLOCK_BYTES + 1500) {
    static uint8_t p[4 + BLOCK_BYTES];
    if (blocksIn - nextOut > KEEP - 2) nextOut = blocksIn - (KEEP - 2);
    memcpy(p, &nextOut, 4);
    memcpy(p + 4, kept + nextOut % KEEP * BLOCK_BYTES, BLOCK_BYTES);
    nextOut++;
    sendPacket(audiolink::AUDIO, p, sizeof p);
  }
}

void sendAudio(const uint8_t* data) {
  if (!kept) return;
  memcpy(kept + blocksIn % KEEP * BLOCK_BYTES, data, BLOCK_BYTES);
  blocksIn++;
  if (!fastLinkOn) { nextOut = blocksIn; return; }
  pumpAudio();
}

AudioBoardStream* kit = nullptr;
I2SCodecConfig audioCfg;
// The LINEIN jack is the only input. It is input 2; the board's two onboard mics were
// wired to the same input (and leaked through with a cable plugged in), so they were removed.
// Input 1 is not connected on this board.
input_device_t inputDevice = ADC_INPUT_LINE2;
const char* codecName = "none";

bool i2cDevicePresent(int sda, int scl, uint8_t addr) {
  Wire.begin(sda, scl);
  Wire.beginTransmission(addr);
  bool found = Wire.endTransmission() == 0;
  Wire.end();
  return found;
}

// ES8388 answers at 0x10, AC101 at 0x1A. The ES8388 "V2" board moved the
// codec's I2C to pins 18 (SDA) / 23 (SCL); the others use 33 (SDA) / 32 (SCL).
bool detectCodec() {
  if (i2cDevicePresent(33, 32, 0x10)) {
    kit = new AudioBoardStream(AudioKitEs8388V1);
    codecName = "ES8388 (V1 pinout)";
  } else if (i2cDevicePresent(33, 32, 0x1A)) {
    kit = new AudioBoardStream(AudioKitAC101);
    codecName = "AC101";
  } else if (i2cDevicePresent(18, 23, 0x10)) {
    kit = new AudioBoardStream(AudioKitEs8388V2);
    codecName = "ES8388 (V2 pinout)";
  }
  return kit != nullptr;
}

constexpr int SAMPLE_RATE = 44100, BYTES_PER_SEC = SAMPLE_RATE * 4;

// What the Pico last told us about its recorder.
volatile bool picoRecording = false, picoSdOk = false;
volatile uint32_t picoSeconds = 0, picoHeardAt = 0;
bool picoAlive() { return picoHeardAt && millis() - picoHeardAt < 3000; }
bool sendAppCommand(const uint8_t* data, size_t len) {
  if (!picoAlive()) return false;
  sendPacket(audiolink::APP_COMMAND, data, len);
  return true;
}
void toggleRecording() {
  uint8_t op = picoRecording ? tdble::CMD_STOP : tdble::CMD_START;
  if (!sendAppCommand(&op, 1)) Serial.println("Pico not connected");
}

static int16_t buf[256 * 2];  // 256 stereo frames, 5.8 ms: short, so keys respond quickly
int recordKeyPin = -1;
int testAt = -1;  // bench: how far through the test notes, or -1

// The codec's master clock (IO0) runs next to the card slot's data line (IO2). Card writes used
// to glitch it, which the ADC turned into bursts of white noise. With no card in use here, drive
// the clock at full strength, which also keeps the input clean when idle.
void applyPinDrive() {
  gpio_set_drive_capability(GPIO_NUM_0, GPIO_DRIVE_CAP_3);
}

const char* inputName(input_device_t d) {
  return d == ADC_INPUT_LINE1 ? "input 1" : d == ADC_INPUT_LINE2 ? "input 2" : "input diff";
}

void startAudio() {
  audioCfg.input_device = inputDevice;
  if (!kit->begin(audioCfg)) Serial.println("Codec init FAILED");
  applyPinDrive();
  kit->setVolume(0.91);   // 0 dB: normal line level. 1.0 is +4.5 dB, which could distort loud parts
  Serial.printf("Listening on %s (send 'i' over serial to switch)\n", inputName(inputDevice));
}

TopBit topBit[2];
int spoil = 0;  // bench: make the fault happen, in blocks still to go
void fixTopBits(int16_t* s, int frames) {
  static bool old = false;
  for (int i = 0; i < frames && spoil > 0; i++) {
    bool now = s[2 * i + 1] < 0;
    if (now != old && esp_random() % 8) s[2 * i + 1] ^= 0x8000;
    old = now;
  }
  if (spoil > 0) spoil--;
  bool was = topBit[0].faulty || topBit[1].faulty;
  topBit[0].fix(s, frames);
  topBit[1].fix(s + 1, frames);
  bool is = topBit[0].faulty || topBit[1].faulty;
  if (is != was) Serial.printf("INPUT %s\n", is ? "top bit late: repairing" : "clean again");
}

// Before anything is heard: a chip that has started badly is started again.
void startAudioWell() {
  for (int go = 1; go <= 6; go++) {
    startAudio();
    // Listen until each channel has crossed zero 300 times (about 0.05 s once the chip is awake), or for 1 s.
    int crossed[2] = {0, 0};
    bool under[2] = {false, false};
    for (int b = 0; b < 172 && min(crossed[0], crossed[1]) < 300 && !topBit[0].faulty && !topBit[1].faulty; b++) {
      int n = kit->readBytes((uint8_t*)buf, sizeof buf) / 4;
      fixTopBits(buf, n);
      for (int i = 0; i < 2 * n; i++) if (buf[i] && (buf[i] < 0) != under[i & 1]) { under[i & 1] = buf[i] < 0; crossed[i & 1]++; }
    }
    if (!topBit[0].faulty && !topBit[1].faulty) {
      Serial.printf("INPUT good start %d, after %u ms\n", go, (unsigned)millis());
      return;
    }
    Serial.printf("INPUT bad start %d, again\n", go);
    if (go < 6) { kit->end(); spoil = 0; topBit[0] = topBit[1] = TopBit(); delayMicroseconds(esp_random() % 1000); }
  }
}

// Codec register access for bench tuning (the driver keeps its own copy of nothing,
// so live writes stick until the next kit->begin()).
uint8_t codecAddr() { return 0x10; }
void codecWrite(uint8_t reg, uint8_t val) {
  Wire.beginTransmission(codecAddr()); Wire.write(reg); Wire.write(val); Wire.endTransmission();
}
uint8_t codecRead(uint8_t reg) {
  Wire.beginTransmission(codecAddr()); Wire.write(reg); Wire.endTransmission(false);
  Wire.requestFrom((int)codecAddr(), 1);
  return Wire.available() ? Wire.read() : 0xEE;
}

bool pretend505 = false;  // bench: our output comes back in on line-in, as it does through the RC-505

// Bench capture: grab N seconds of what we record (or of what we play), then send it raw over USB.
uint8_t* capBuf = nullptr;
size_t capLen = 0, capPos = 0;
bool captureOut = false;
void startCapture(int secs) {
  free(capBuf);
  capBuf = (uint8_t*)ps_malloc((size_t)secs * BYTES_PER_SEC);
  capLen = capBuf ? (size_t)secs * BYTES_PER_SEC : 0;
  capPos = 0;
  Serial.printf("capture %d s %s (PSRAM free %u)\n", secs, capBuf ? "started" : "FAILED", ESP.getFreePsram());
}
void feedCapture(const uint8_t* data, size_t n) {
  if (!capBuf || capPos >= capLen) return;
  size_t k = min(n, capLen - capPos);
  memcpy(capBuf + capPos, data, k);
  capPos += k;
  if (capPos == capLen) {
    Serial.printf("DUMP %u\n", (unsigned)capLen);
    Serial.write(capBuf, capLen);
    Serial.println("\nEND");
    capLen = 0;
  }
}

// Bench noise counter: with a silent input, how many 11.6 ms blocks per second are hissy.
bool noiseCount = false;
uint32_t slowest = 0;  // longest the sampler has taken for one block, in microseconds
void countNoise(const int16_t* s, size_t frames) {
  static uint32_t noisy = 0, total = 0, last = 0;
  if (!noiseCount || frames < 2) return;
  uint64_t e = 0;
  for (size_t i = 1; i < frames; i++) { int32_t d = s[2 * i] - s[2 * i - 2]; e += (int64_t)d * d; }
  if (e / (frames - 1) > 33 * 33) noisy++;  // sample-to-sample change above -60 dBFS rms
  total++;
  if (millis() - last >= 1000) {
    Serial.printf("NOISE %u/%u rec %d\n", (unsigned)noisy, (unsigned)total, (int)picoRecording);
    noisy = total = 0; last = millis();
  }
}
int serialDigit() {  // next serial char as a digit, or -1
  int ch = -1;
  for (uint32_t t0 = millis(); ch < 0 && millis() - t0 < 500;) ch = Serial.read();
  return ch >= '0' && ch <= '9' ? ch - '0' : -1;
}
void setDrive(std::initializer_list<int> pins, const char* what) {
  int d = serialDigit();
  if (d < 0 || d > 3) return;
  for (int pin : pins) gpio_set_drive_capability((gpio_num_t)pin, (gpio_drive_cap_t)d);
  Serial.printf("drive %s = %d\n", what, d);
}

// Bench-only: 'i' cycles the codec input so we can find which one is the line-in jack.
void handleSerial() {
  while (Serial.available()) {
    char c = Serial.read();
    if (c == 'u') {  // bench: detach/attach the panel link, to rule it in or out
      static bool on = true;
      on = !on;
      if (on) { Serial2.begin(audiolink::BAUD, SERIAL_8N1, LINK_RX, -1); fastLinkBegin(); }
      else { fastLinkOn = false; Serial2.end(); Serial1.end(); pinMode(LINK_RX, INPUT); pinMode(LINK_TX, INPUT); }
      Serial.printf("link %s\n", on ? "on" : "off");
      continue;
    }
    if (c == 'r') { toggleRecording(); continue; }  // bench: same as RECORD
    if (c == 'l') { pretend505 = !pretend505; Serial.printf("PRETEND 505 %d\n", pretend505); continue; }
    if (c == 'd' || c == 'o') {  // bench: capture N seconds (next char 1-9) of the recording or the output, and dump it raw over USB
      captureOut = c == 'o';
      int ch = -1;
      for (uint32_t t0 = millis(); ch < 0 && millis() - t0 < 1000;) ch = Serial.read();
      int secs = ch - '0';
      if (secs < 1 || secs > 9) secs = 2;
      startCapture(secs);
      continue;
    }
    if (c == 'X') {  // bench: clear the slots the test scripts use
      Serial.printf("SAMPLER cleared test slots: %d %d %d\n", sampler::clearSlot(0, 126), sampler::clearSlot(0, 127), sampler::clearSlot(1, 1));
      continue;
    }
    if (c == 'v') {  // bench: sampler state
      sampler::printState();
      Serial.printf("slowest block %u us of 5805\n", (unsigned)slowest);
      slowest = 0;
      Serial.printf("link from Pico: %u packets, %u bad, %u missing; playback gaps %u, audio resends %u, behind %u\n", (unsigned)linkPackets, (unsigned)linkBad, (unsigned)linkMissing, (unsigned)playback::gaps, (unsigned)resends, (unsigned)(blocksIn - nextOut));
      Serial.printf("INPUT repaired %u and %u samples\n", (unsigned)topBit[0].repaired, (unsigned)topBit[1].repaired);
      linkPackets = linkBad = linkMissing = playback::gaps = 0;
      continue;
    }
    if (c == 'b') {  // bench: pause/resume Bluetooth advertising
      Serial.printf("BLE advertising %s\n", bleToggleAdvertising() ? "on" : "off");
      continue;
    }
    if (c == 'p') {  // bench: cycle Bluetooth TX power
      Serial.printf("BLE power %d dBm\n", bleCyclePower());
      continue;
    }
    if (c == 'e') {  // bench: let the Bluetooth radio sleep between events, or keep it awake
      Serial.printf("BLE sleep %s\n", bleToggleSleep() ? "on" : "off");
      continue;
    }
    if (c == 'I') {  // bench: slow advertising to once a second
      bleSlowAdvertising();
      Serial.println("BLE advertising every 1 s");
      continue;
    }
    // bench: pin drive strength, 0 (weakest) to 3: M = codec master clock, B = I2S bit/word clock
    if (c == 'M') { setDrive({0}, "MCLK"); continue; }
    if (c == 'B') { setDrive({27, 25}, "BCK/WS"); continue; }
    if (c == 'n') { noiseCount = !noiseCount; continue; }  // bench: noise counter on/off
    if (c == 'A') {  // bench: toggle the I2S audio PLL (clean MCLK) and restart audio
      audioCfg.use_apll = !audioCfg.use_apll;
      kit->end();
      startAudio();
      Serial.printf("APLL %s\n", audioCfg.use_apll ? "on" : "off");
      continue;
    }
    if (c == 'w') {  // bench: write a codec register, "wRRVV" in hex
      char h[5] = {0};
      for (int i = 0; i < 4; i++) { while (!Serial.available()) delay(1); h[i] = Serial.read(); }
      uint32_t v = strtoul(h, nullptr, 16);
      codecWrite(v >> 8, v & 0xFF);
      Serial.printf("reg %02X = %02X\n", (unsigned)(v >> 8), (unsigned)(v & 0xFF));
      continue;
    }
    if (c == 'T') { testAt = 0; continue; }
    if (c == 'z') { spoil = 172 * 8; continue; }    // bench: 8 s of the late-top-bit fault (topbit.h)
    if (c == 'Z') { ESP.restart(); }                // bench: restart, with that fault at first
    if (c == 'q') {  // bench: dump codec registers
      for (int reg = 0; reg <= 0x34; reg++) Serial.printf("%02X:%02X%s", reg, codecRead(reg), reg % 8 == 7 ? "\n" : " ");
      Serial.println();
      continue;
    }
    if (c != 'i') continue;
    inputDevice = inputDevice == ADC_INPUT_LINE2 ? ADC_INPUT_LINE1
                : inputDevice == ADC_INPUT_LINE1 ? ADC_INPUT_DIFFERENCE
                                                 : ADC_INPUT_LINE2;
    kit->end();
    startAudio();
  }
}

void setup() {
  Serial.begin(921600);  // fast, for the bench audio dumps
  delay(500);
  if (!detectCodec()) {
    Serial.println("\nNo audio chip found on either I2C bus. Send Claude this message.");
    for (;;) delay(1000);
  }
  Serial.printf("\nTapeDeck bench: codec %s, PSRAM %u bytes\n", codecName, ESP.getPsramSize());

  audioCfg = kit->defaultConfig(RXTX_MODE);
  audioCfg.sample_rate = SAMPLE_RATE;
  audioCfg.channels = 2;
  audioCfg.bits_per_sample = 16;
  audioCfg.sd_active = false;  // the card is on the Pico
  if (esp_reset_reason() == ESP_RST_SW) spoil = 400;  // bench: after 'Z'
  startAudioWell();

  recordKeyPin = kit->getKey(1);
  if (recordKeyPin >= 0) pinMode(recordKeyPin, INPUT);

  Serial2.setRxBufferSize(8192);  // about 40 ms
  Serial2.begin(audiolink::BAUD, SERIAL_8N1, LINK_RX, -1);
  Serial2.setRxFIFOFull(32);      // empty the 128-byte hardware buffer early: waiting for 120 loses bytes at this speed
  fastLinkBegin();
  kept = (uint8_t*)ps_malloc(KEEP * BLOCK_BYTES);
  if (!kept) Serial.println("Audio to the Pico: not enough memory");
  if (!sampler::begin(sendPacket)) Serial.println("Sampler: not enough memory");
  bleBegin({sendAppCommand, [] { return picoAlive() && picoRecording; }, [] { return picoAlive() && picoSdOk; },
            []() -> uint32_t { return picoSeconds; }});
  Serial.println("Press KEY1 (or RECORD on the panel) to start/stop recording.");
}


void handlePacket(uint8_t type, const uint8_t* p, size_t len) {
  switch (type) {
    case tdlink::REC_STATE:
      if (len < 5) break;
      picoRecording = p[0] & tdlink::ST_RECORDING;
      picoSdOk = p[0] & tdlink::ST_SD_OK;
      picoSeconds = p[1] | (p[2] << 8) | (p[3] << 16) | ((uint32_t)p[4] << 24);
      picoHeardAt = millis();
      break;
    case tdlink::APP_EVENT: bleForwardEvent(p, len); break;
    case tdlink::MIDI: if (len == 3) sampler::midi(p[0], p[1], p[2]); break;
    case tdlink::SAMPLER: sampler::command(p, len); break;
    case tdlink::PLAYBACK: playback::add(p, len); break;
    case tdlink::BEEP: if (len == 3) playback::beep(p[0] | (p[1] << 8), p[2]); break;
    case tdlink::RESEND: {
      uint32_t from;
      if (len != 4) break;
      memcpy(&from, p, 4);
      if (blocksIn - from <= KEEP * 4) { nextOut = from; resends++; }  // too old: pumpAudio() starts at the oldest
      break;
    }
  }
}

void handleLink() {
  static uint8_t in[1024], pkt[audiolink::HEADER + 1024 + 2];
  static size_t have = 0;
  static int nextSeq = -1;
  for (int n; (n = min<int>(Serial2.available(), sizeof in)) > 0;) {
    n = Serial2.read(in, n);
    for (int i = 0; i < n; i++) {
      uint8_t b = in[i];
      if (have == 0 && b != audiolink::SYNC1) continue;
      if (have == 1 && b != audiolink::SYNC2) { have = b == audiolink::SYNC1 ? 1 : 0; continue; }
      pkt[have++] = b;
      if (have < audiolink::HEADER) continue;
      size_t len = pkt[4] | (pkt[5] << 8);
      if (len > 1024) { have = 0; linkBad++; continue; }
      if (have < audiolink::HEADER + len + 2) continue;
      have = 0;
      uint16_t crc = pkt[audiolink::HEADER + len] | (pkt[audiolink::HEADER + len + 1] << 8);
      if (audiolink::crc16(pkt + 2, len + 4) != crc) { linkBad++; continue; }
      if (nextSeq >= 0) linkMissing += (uint8_t)(pkt[3] - nextSeq);
      nextSeq = (uint8_t)(pkt[3] + 1);
      linkPackets++;
      handlePacket(pkt[2], pkt + audiolink::HEADER, len);
    }
  }
}

// Peak as 0..255 on a dB scale: 0 = -45 dBFS or quieter, 255 = full scale.
// (With nothing playing, LINEIN's own noise peaks at about -51.)
uint8_t meterValue(int peak) {
  if (peak <= 0) return 0;
  float db = 20.0f * log10f(peak / 32768.0f);
  if (db <= -45) return 0;
  return (uint8_t)min(255.0f, (db + 45) * 255 / 45);
}

void sendStatus(int peakL, int peakR) {
  uint8_t flags = 0;
  if (bleConnected()) flags |= tdlink::ST_BLE_CONNECTED;
  // The app's scale is -60..0 dBFS. Same quiet end as the screen's, so its meters rest too.
  auto phone = [](int peak) { int v = meterValue(peak); return (uint8_t)(v ? 64 + v * 191 / 255 : 0); };
  bleSetLevels(phone(peakL), phone(peakR));
  uint8_t payload[7] = {flags, 0, 0, 0, 0, meterValue(peakL), meterValue(peakR)};
  sendPacket(audiolink::STATUS, payload, sizeof payload);
}

void handleRecordKey() {
  static bool last = true;  // keys are active-low
  static uint32_t lastChange = 0;
  bool now = recordKeyPin >= 0 ? digitalRead(recordKeyPin) : true;
  if (now != last && millis() - lastChange > 40) {
    lastChange = millis();
    last = now;
    if (!now) toggleRecording();  // pressed
  }
}

void printStatus(int peakL, int peakR) {
  static uint32_t last = 0;
  if (millis() - last < 250) return;
  last = millis();
  auto db = [](int peak) { return peak > 0 ? 20.0f * log10f(peak / 32768.0f) : -96.0f; };
  Serial.printf("L %6.1f dB  R %6.1f dB", db(peakL), db(peakR));
  if (picoRecording) Serial.printf("  REC %u s", (unsigned)picoSeconds);
  Serial.println();
}

// Bench: three notes in place of line-in (330, 440 and 550 Hz, 0.9 s apart), to test sampling without a cable.
void testNotes(int16_t* s, size_t frames) {
  for (size_t f = 0; f < frames && testAt >= 0; f++, testAt++) {
    int note = testAt / 39690;
    if (note > 2) { testAt = -1; return; }
    float t = (testAt % 39690) / 44100.0f;
    s[2 * f] = s[2 * f + 1] = t < 0.7f ? 15000 * min(1.0f, (0.7f - t) * 50) * expf(-3 * t) * sinf(6.2831853f * (330 + 110 * note) * t) : 0;
  }
}

void loop() {
  size_t n = kit->readBytes((uint8_t*)buf, sizeof(buf));
  if (n == 0) return;
  fixTopBits(buf, n / 4);
  testNotes(buf, n / 4);
  // The AI-Thinker board wires the line-in jack's left and right the other way
  // round (measured with test tones), so swap them back.
  for (size_t i = 0; i + 1 < n / 2; i += 2) {
    int16_t t = buf[i];
    buf[i] = buf[i + 1];
    buf[i + 1] = t;
  }
  static int peakL = 0, peakR = 0;
  for (size_t i = 0; i + 1 < n / 2; i += 2) {
    peakL = max(peakL, abs((int)buf[i]));
    peakR = max(peakR, abs((int)buf[i + 1]));
  }
  static uint32_t lastPrint = 0;
  if (millis() - lastPrint >= 250) {
    printStatus(peakL, peakR);
    peakL = peakR = 0;
    lastPrint = millis();
  }

  // Status to the panel 20 times a second.
  static int linkPeakL = 0, linkPeakR = 0;
  for (size_t i = 0; i + 1 < n / 2; i += 2) {
    linkPeakL = max(linkPeakL, abs((int)buf[i]));
    linkPeakR = max(linkPeakR, abs((int)buf[i + 1]));
  }
  // The outputs carry only our own sounds, never line-in: they go into the RC-505, whose mix comes back in on
  // line-in, so passing it on would howl. The recording is line-in alone, which has our sounds in it already.
  static int16_t out[sizeof buf / 2];
  if (pretend505) for (size_t i = 0; i < n / 2; i++) buf[i] = constrain(buf[i] + out[i], -32768, 32767);
  memset(out, 0, sizeof out);
  sampler::setRecording(picoAlive() && picoRecording);
  uint32_t t0 = micros();
  sampler::process(buf, out, n / 4);
  uint32_t took = micros() - t0;
  playback::mix(out, n / 4);
  if (took > slowest) slowest = took;
  kit->write((uint8_t*)out, n);
  feedCapture((uint8_t*)(captureOut ? out : buf), n);
  countNoise(buf, n / 4);
  if (n == BLOCK_BYTES) sendAudio((uint8_t*)buf);


  static uint32_t lastStatus = 0;
  if (millis() - lastStatus >= 50) {
    sendStatus(linkPeakL, linkPeakR);
    linkPeakL = linkPeakR = 0;
    lastStatus = millis();
  }

  handleRecordKey();
  handleLink();
  handleSerial();
}
