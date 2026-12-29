#include "audio_rx.h"
#include <Arduino.h>
#include <initializer_list>
#include "audio_link.h"
#include "hardware/dma.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "pico/time.h"
#include "pico/util/queue.h"

namespace audiorx {
namespace {

constexpr int PIN_RX = 1;
constexpr int RING_BITS = 14;
constexpr size_t RING = 1u << RING_BITS;  // 16 KB, about 80 ms
// High channel numbers: the USB host library insists on having channel 0.
constexpr int CH_A = 10, CH_B = 11;

uint8_t ring[RING] __attribute__((aligned(RING)));
size_t rd = 0;
repeating_timer_t timer;
void (*audioFn)(uint32_t, const uint8_t*, size_t) = nullptr;
volatile int spoiled = 0;
volatile Stats st = {};

uint8_t hdr[audiolink::HEADER];
// Payload + CRC. Must start on an even address: it's read as 16-bit audio, and the chip crashes
// on an odd one.
uint8_t body[audiolink::MAX_PAYLOAD + 2] __attribute__((aligned(4)));
size_t have = 0, need = 0;
bool inBody = false, seqKnown = false;
uint8_t nextSeq = 0;
uint8_t lastStatus[7];
volatile bool statusNew = false;
queue_t commands;
audiolink::SampleState sampleState = {};
uint8_t sampleWave[300], sampleSlots[128], sampleShapes[audiolink::MAX_SLOTS * audiolink::SHAPE_BYTES];
int shapeBytes = 0;
volatile bool shapesNew = false;
int slotBytes = 0;
volatile bool slotsNew = false;
volatile bool sampleStateNew = false, sampleWaveNew = false;

// Two DMA channels take turns, each starting the other when it finishes, so it never
// stops. Each moves a whole number of buffers, so the handover is always at the start.
size_t writePos() {
  int ch = dma_channel_is_busy(CH_A) ? CH_A : CH_B;
  return (dma_channel_hw_addr(ch)->write_addr - (uintptr_t)ring) & (RING - 1);
}

void packetDone() {
  size_t len = need - 2;
  uint16_t crc = audiolink::crc16(body, len, audiolink::crc16(hdr + 2, 4));
  if ((body[len] | (body[len + 1] << 8)) != crc) { st.badCrc = st.badCrc + 1; return; }
  if (spoiled > 0 && hdr[2] == audiolink::AUDIO) { spoiled = spoiled - 1; return; }
  if (seqKnown && hdr[3] != nextSeq) st.gaps = st.gaps + (uint8_t)(hdr[3] - nextSeq);
  nextSeq = hdr[3] + 1;
  seqKnown = true;
  if (hdr[2] == audiolink::AUDIO) {
    st.audio = st.audio + 1;
    if (audioFn && len > 4) audioFn(*(uint32_t*)body, body + 4, len - 4);
  } else if (hdr[2] == audiolink::STATUS && len == sizeof lastStatus) {
    st.status = st.status + 1;
    memcpy(lastStatus, body, len);
    statusNew = true;
  } else if (hdr[2] == audiolink::APP_COMMAND && len > 0 && len <= sizeof(Command::data)) {
    static Command c;
    c.len = len;
    memcpy(c.data, body, len);
    queue_try_add(&commands, &c);
  } else if (hdr[2] == audiolink::SAMPLE_STATE && len == sizeof sampleState) {
    static bool first = true;  // report the first one even if it's all zeros
    if (first || memcmp(&sampleState, body, len)) {
      first = false;
      memcpy(&sampleState, body, len); sampleStateNew = true; }
  } else if (hdr[2] == audiolink::SAMPLE_WAVE && len == sizeof sampleWave) {
    if (memcmp(sampleWave, body, len)) { memcpy(sampleWave, body, len); sampleWaveNew = true; }
  } else if (hdr[2] == audiolink::SAMPLE_SHAPES && len <= sizeof sampleShapes) {
    if ((int)len != shapeBytes || memcmp(sampleShapes, body, len)) { memcpy(sampleShapes, body, len); shapeBytes = len; shapesNew = true; }
  } else if (hdr[2] == audiolink::SAMPLE_SLOTS && len <= sizeof sampleSlots) {
    if ((int)len != slotBytes || memcmp(sampleSlots, body, len)) { memcpy(sampleSlots, body, len); slotBytes = len; slotsNew = true; }
  }
}

bool poll(repeating_timer_t*) {
  size_t wr = writePos();
  size_t backlog = (wr - rd) & (RING - 1);
  st.bytes = st.bytes + backlog;
  if (backlog > st.maxBacklog) st.maxBacklog = backlog;
  uint32_t err = uart_get_hw(uart0)->rsr & 0xF;
  if (err) { st.uartErrors = st.uartErrors + 1; uart_get_hw(uart0)->rsr = 0xF; }

  while (rd != wr) {
    if (inBody) {
      size_t run = min((wr > rd ? wr : RING) - rd, need - have);
      memcpy(body + have, ring + rd, run);
      have += run;
      rd = (rd + run) & (RING - 1);
      if (have == need) { packetDone(); inBody = false; have = 0; }
      continue;
    }
    uint8_t b = ring[rd];
    rd = (rd + 1) & (RING - 1);
    if (have == 0 && b != audiolink::SYNC1) continue;
    if (have == 1 && b != audiolink::SYNC2) { have = b == audiolink::SYNC1 ? 1 : 0; continue; }
    hdr[have++] = b;
    if (have == audiolink::HEADER) {
      size_t len = hdr[4] | (hdr[5] << 8);
      have = 0;
      if (len <= audiolink::MAX_PAYLOAD) { need = len + 2; inBody = true; }
    }
  }
  return true;
}

}  // namespace

void begin() {
  queue_init(&commands, sizeof(Command), 4);
  uart_init(uart0, audiolink::BAUD);
  uart_set_format(uart0, 8, 1, UART_PARITY_NONE);
  uart_set_fifo_enabled(uart0, true);
  gpio_set_function(PIN_RX, GPIO_FUNC_UART);
  gpio_pull_up(PIN_RX);  // idle, not noise, when the Audio Kit is off

  dma_channel_claim(CH_A);
  dma_channel_claim(CH_B);
  for (int ch : {CH_B, CH_A}) {
    dma_channel_config c = dma_channel_get_default_config(ch);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, true);
    channel_config_set_ring(&c, true, RING_BITS);
    channel_config_set_dreq(&c, uart_get_dreq(uart0, false));
    channel_config_set_chain_to(&c, ch == CH_A ? CH_B : CH_A);
    channel_config_set_high_priority(&c, true);
    dma_channel_configure(ch, &c, ring, &uart_get_hw(uart0)->dr, RING * 256, ch == CH_A);
  }
  add_repeating_timer_ms(-4, poll, nullptr, &timer);
}

void onAudio(void (*fn)(uint32_t, const uint8_t*, size_t)) { audioFn = fn; }
void spoil(int n) { spoiled = n; }

bool takeCommand(Command& out) { return queue_try_remove(&commands, &out); }

bool takeSampleState(audiolink::SampleState& out) {
  uint32_t irq = save_and_disable_interrupts();
  bool fresh = sampleStateNew;
  sampleStateNew = false;
  if (fresh) out = sampleState;
  restore_interrupts(irq);
  return fresh;
}

int takeSampleSlots(uint8_t out[128]) {
  uint32_t irq = save_and_disable_interrupts();
  int n = slotsNew ? slotBytes : -1;
  slotsNew = false;
  if (n > 0) memcpy(out, sampleSlots, n);
  restore_interrupts(irq);
  return n;
}

int takeSampleShapes(uint8_t* out) {
  uint32_t irq = save_and_disable_interrupts();
  int n = shapesNew ? shapeBytes : -1;
  shapesNew = false;
  if (n > 0) memcpy(out, sampleShapes, n);
  restore_interrupts(irq);
  return n;
}

bool takeSampleWave(uint8_t out[300]) {
  uint32_t irq = save_and_disable_interrupts();
  bool fresh = sampleWaveNew;
  sampleWaveNew = false;
  if (fresh) memcpy(out, sampleWave, sizeof sampleWave);
  restore_interrupts(irq);
  return fresh;
}

bool takeStatus(uint8_t out[7]) {
  uint32_t irq = save_and_disable_interrupts();
  bool fresh = statusNew;
  if (fresh) memcpy(out, lastStatus, sizeof lastStatus);
  statusNew = false;
  restore_interrupts(irq);
  return fresh;
}

Stats stats() {
  uint32_t irq = save_and_disable_interrupts();
  Stats s = {st.bytes, st.audio, st.status, st.badCrc, st.gaps, st.uartErrors, st.maxBacklog};
  restore_interrupts(irq);
  return s;
}

void clearStats() {
  uint32_t irq = save_and_disable_interrupts();
  st.bytes = st.audio = st.status = st.badCrc = st.gaps = st.uartErrors = st.maxBacklog = 0;
  restore_interrupts(irq);
}

}  // namespace audiorx
