#include "link_tx.h"
#include <Arduino.h>
#include "audio_link.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/sync.h"
#include "hardware/uart.h"
#include "link_protocol.h"
#include "pico/time.h"
#include "pico/util/queue.h"

namespace linktx {
namespace {

constexpr int PIN = 0, CH = 8;             // the USB host insists on DMA channel 0
constexpr size_t BLOCK = 1024;

struct Frame { uint8_t type, len; uint8_t data[tdlink::MAX_PAYLOAD]; };
struct Short { uint8_t type, len; uint8_t data[8]; };
queue_t normal, fast;
uint8_t out[BLOCK + audiolink::HEADER + 2];
uint8_t block[BLOCK] __attribute__((aligned(4)));  // the player fills it 16 bits at a time: the Pico stops dead on an odd address
uint8_t seq = 0;
volatile int due = 0;
bool (*source)(uint8_t*) = nullptr;
repeating_timer_t timer;

void start(uint8_t type, const uint8_t* data, size_t len) {
  size_t n = audiolink::encode(type, seq++, data, len, out);
  dma_channel_transfer_from_buffer_now(CH, out, n);
}

// Starts the next packet if the last one is done. Runs on core 0, from interrupts and the main loop.
void next() {
  uint32_t irq = save_and_disable_interrupts();
  if (!dma_channel_is_busy(CH)) {
    static Short s;
    static Frame f;
    if (queue_try_remove(&fast, &s)) start(s.type, s.data, s.len);
    else if (due > 0 && source && source(block)) { due = due - 1; start(tdlink::PLAYBACK, block, BLOCK); }
    else {
      due = 0;
      if (queue_try_remove(&normal, &f)) start(f.type, f.data, f.len);
    }
  }
  restore_interrupts(irq);
}

void onDma() {
  if (!dma_channel_get_irq1_status(CH)) return;
  dma_channel_acknowledge_irq1(CH);
  next();
}

}  // namespace

void begin() {
  queue_init(&normal, sizeof(Frame), 8);
  queue_init(&fast, sizeof(Short), 64);
  gpio_set_function(PIN, GPIO_FUNC_UART);
  dma_channel_claim(CH);
  dma_channel_config c = dma_channel_get_default_config(CH);
  channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
  channel_config_set_dreq(&c, uart_get_dreq(uart0, true));
  dma_channel_configure(CH, &c, &uart_get_hw(uart0)->dr, out, 0, false);
  dma_channel_set_irq1_enabled(CH, true);
  irq_add_shared_handler(DMA_IRQ_1, onDma, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
  irq_set_enabled(DMA_IRQ_1, true);
  // Picks up what the other core queued.
  add_repeating_timer_ms(-1, [](repeating_timer_t*) { next(); return true; }, nullptr, &timer);
}

void send(uint8_t type, const uint8_t* data, uint8_t len) {
  if (len > tdlink::MAX_PAYLOAD) return;
  Frame f = {type, len, {}};
  memcpy(f.data, data, len);
  // Never freeze the device over a stuck link: give up after 100 ms.
  for (uint32_t t0 = millis(); !queue_try_add(&normal, &f) && millis() - t0 < 100;) delay(1);
  next();
}

void urgent(uint8_t type, const uint8_t* data, uint8_t len) {
  Short s = {type, len, {}};
  if (len > sizeof s.data) return;
  memcpy(s.data, data, len);
  queue_try_add(&fast, &s);
}

void playbackSource(bool (*fn)(uint8_t*)) { source = fn; }
void playbackTick() { if (due < 3) due = due + 1; next(); }

}  // namespace linktx
