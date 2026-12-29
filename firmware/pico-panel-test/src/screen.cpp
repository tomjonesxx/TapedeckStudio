#include "screen.h"
#include "cassette_art.h"
#include "hardware/dma.h"
#include "hardware/irq.h"
#include "hardware/spi.h"

namespace screen {

GFXcanvas8 strip(W, STRIP);

namespace {

constexpr uint16_t rgb(int r, int g, int b) { return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3); }
const uint16_t palette[COLOURS] = {
  rgb(0, 0, 0), rgb(18, 22, 30), rgb(48, 54, 66), rgb(150, 158, 172), rgb(255, 255, 255),
  rgb(255, 40, 40), rgb(84, 0, 6), rgb(255, 170, 165), rgb(60, 225, 110), rgb(70, 205, 235),
  rgb(255, 200, 40), rgb(20, 62, 88), rgb(26, 38, 62)};
constexpr int ALL = art::FIRST + art::SHADES;
static_assert(art::FIRST == COLOURS);
uint16_t swapped[ALL];           // the screen wants the high byte first

constexpr int CH = 9;                // the USB host insists on DMA channel 0, audio_rx has 10 and 11
constexpr int ROWS = 8;
Adafruit_ST7789* tft = nullptr;
uint16_t lines[W * ROWS];
volatile int nextRow = 0, rows = 0, partX = 0, partW = W;
volatile bool sending = false;
bool open = false;

void sendRows() {
  int n = min(ROWS, rows - nextRow);
  int w = partW;
  uint16_t* to = lines;
  for (int r = 0; r < n; r++) {
    const uint8_t* from = strip.getBuffer() + (nextRow + r) * W + partX;
    for (int i = 0; i < w; i++) *to++ = swapped[from[i]];
  }
  nextRow = nextRow + n;
  dma_channel_transfer_from_buffer_now(CH, lines, n * w * 2);
}

void onDma() {
  if (!dma_channel_get_irq1_status(CH)) return;
  dma_channel_acknowledge_irq1(CH);
  if (nextRow < rows) sendRows();
  else sending = false;
}

}  // namespace

void begin(Adafruit_ST7789& t) {
  tft = &t;
  static bool done = false;
  if (done) return;
  done = true;
  for (int i = 0; i < ALL; i++) swapped[i] = __builtin_bswap16(i < COLOURS ? palette[i] : art::palette[i - COLOURS]);
  strip.setTextWrap(false);
  dma_channel_claim(CH);
  dma_channel_config c = dma_channel_get_default_config(CH);
  channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
  channel_config_set_dreq(&c, spi_get_dreq(spi1, true));
  dma_channel_configure(CH, &c, &spi_get_hw(spi1)->dr, lines, 0, false);
  dma_channel_set_irq1_enabled(CH, true);
  irq_add_shared_handler(DMA_IRQ_1, onDma, PICO_SHARED_IRQ_HANDLER_DEFAULT_ORDER_PRIORITY);
  irq_set_enabled(DMA_IRQ_1, true);
}

bool ready() {
  if (sending) return false;
  if (open) {
    while (spi_is_busy(spi1)) {}
    while (spi_is_readable(spi1)) (void)spi_get_hw(spi1)->dr;
    spi_get_hw(spi1)->icr = SPI_SSPICR_RORIC_BITS;
    tft->endWrite();
    open = false;
  }
  return true;
}

void wait() { while (!ready()) {} }

void show(int y, int height) { showPart(y, 0, 0, W, height); }

void showPart(int y, int px, int py, int w, int h) {
  wait();
  tft->startWrite();
  tft->setAddrWindow(px, y + py, w, h);
  open = true;
  partX = px;
  partW = w;
  nextRow = py;
  rows = py + h;
  sending = true;
  sendRows();
}

void recolour(const uint16_t* colours, int first, int n) {
  wait();
  for (int i = 0; i < n; i++) swapped[first + i] = __builtin_bswap16(colours[i]);
}

int shades() { return ALL; }
void capturePalette() { for (uint16_t c : swapped) { c = __builtin_bswap16(c); Serial.write((const uint8_t*)&c, 2); } }
void capture(int height) {
  for (int r = 0; r < height; r++) Serial.write(strip.getBuffer() + r * W, W);
}

}  // namespace screen
