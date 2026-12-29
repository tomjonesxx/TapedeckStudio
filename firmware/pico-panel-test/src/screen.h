// The 320x240 screen. Everything is drawn into one off-screen strip, then sent in the background
// by DMA, so drawing never flickers and sending never holds up recording.
#pragma once
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

namespace screen {

constexpr int W = 320, H = 240, STRIP = 144;    // STRIP: tallest section that can be drawn
// The case hides the first rows and the last ones. Measured with the box in fit.h, 29 Dec 2026.
constexpr int SEEN_TOP = 15, SEEN_END = 227;    // SEEN_END: the first hidden row at the bottom

// The strip holds colour numbers, not colours: half the memory.
enum Colour : uint8_t { BLACK, PANEL, FAINT, DIM, WHITE, RED, DARKRED, PINK, GREEN, TEAL, AMBER, SELECTED, BAR, COLOURS };

extern GFXcanvas8 strip;
void begin(Adafruit_ST7789& tft);
bool ready();                        // false while the last section is still being sent
void wait();
void show(int y, int height);        // sends the strip's first `height` rows to screen row y
void showPart(int y, int px, int py, int w, int h);  // just that part of the strip; the strip's top is screen row y
void capture(int height);            // bench: sends them over USB instead
void capturePalette();
void recolour(const uint16_t* colours, int first, int n);  // different colours for some of the numbers
int shades();                        // how many colours that is

}  // namespace screen
