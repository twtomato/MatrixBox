// MatrixBox — MAX7219 display driver (MD_Parola) and custom glyphs
// SPDX-License-Identifier: MIT
#include "app.h"
#include <MD_Parola.h>
#include <MD_MAX72xx.h>
#include <SPI.h>

MD_Parola *P = nullptr;
static std::vector<uint8_t> font;     // default font + MatrixBox glyphs (format v1)
static char statusBuf[40];
static bool flipped = false;

// Glyph code points (see README "Format tokens"). Columns: bit0 = top row.
// 0x80-0x89 small digits, 0x8A '-', 0x8B '.', 0x8C ',', 0x8D ':', 0x8E thin space, 0x8F '%'
// 0x90 heart, 0x91 btc, 0x92 degree, 0x93 narrow colon, 0x94 1-col gap, 0x95 bell,
// 0x96 up, 0x97 down, 0x98 drop (small-digit height), 0x99 small degree (one dot, used by the small font),
// 0x9A small C (for "°C" in the small font)
// 0xA0-0xA9 clock digits: 4x7 monospace (rows 0..6) so HH:MM:ss fits 32 columns with gaps
struct Glyph { uint8_t code, w; uint8_t c[8]; };
#define S(x) ((uint8_t)((x) << 2))      // small glyphs sit on rows 2..6 (bottom-aligned)
static const Glyph GLYPHS[] = {
  {0x80, 3, {S(0x1F), S(0x11), S(0x1F)}},
  {0x81, 3, {S(0x12), S(0x1F), S(0x10)}},
  {0x82, 3, {S(0x1D), S(0x15), S(0x17)}},
  {0x83, 3, {S(0x15), S(0x15), S(0x1F)}},
  {0x84, 3, {S(0x07), S(0x04), S(0x1F)}},
  {0x85, 3, {S(0x17), S(0x15), S(0x1D)}},
  {0x86, 3, {S(0x1F), S(0x15), S(0x1D)}},
  {0x87, 3, {S(0x01), S(0x01), S(0x1F)}},
  {0x88, 3, {S(0x1F), S(0x15), S(0x1F)}},
  {0x89, 3, {S(0x17), S(0x15), S(0x1F)}},
  {0x8A, 2, {S(0x04), S(0x04)}},
  {0x8B, 1, {S(0x10)}},
  {0x8C, 1, {(uint8_t)(S(0x10) | 0x80)}},
  {0x8D, 1, {S(0x0A)}},
  {0x8E, 1, {0x00}},
  {0x8F, 3, {S(0x19), S(0x04), S(0x13)}},
  {0x90, 7, {0x0C, 0x1E, 0x3C, 0x78, 0x3C, 0x1E, 0x0C}},
  {0x91, 5, {0x42, 0xFF, 0x4A, 0xCB, 0x34}},   // B with strokes above and below
  {0x92, 3, {0x02, 0x05, 0x02}},
  {0x93, 1, {0x36}},
  {0x94, 1, {0x00}},
  {0x95, 7, {0x20, 0x3C, 0x3E, 0x7F, 0x3E, 0x3C, 0x20}},
  {0x96, 5, {0x04, 0x02, 0x7F, 0x02, 0x04}},
  {0x97, 5, {0x10, 0x20, 0x7F, 0x20, 0x10}},
  {0x98, 5, {S(0x0C), S(0x1E), S(0x1F), S(0x1E), S(0x0C)}},
  {0x99, 1, {S(0x01)}},
  {0x9A, 3, {S(0x1F), S(0x11), S(0x11)}},
  {0xA0, 4, {0x3E, 0x41, 0x41, 0x3E}},
  {0xA1, 4, {0x00, 0x42, 0x7F, 0x40}},
  {0xA2, 4, {0x62, 0x51, 0x49, 0x46}},
  {0xA3, 4, {0x22, 0x41, 0x49, 0x36}},
  {0xA4, 4, {0x1C, 0x12, 0x7F, 0x10}},
  {0xA5, 4, {0x27, 0x45, 0x45, 0x39}},
  {0xA6, 4, {0x3E, 0x49, 0x49, 0x30}},
  {0xA7, 4, {0x01, 0x71, 0x09, 0x07}},
  {0xA8, 4, {0x36, 0x49, 0x49, 0x36}},
  {0xA9, 4, {0x06, 0x49, 0x49, 0x3E}},
};

static void buildFont() {
  MD_MAX72XX *mx = P->getGraphicObject();
  mx->setFont(nullptr);
  font.clear();
  font.reserve(1400);
  font.insert(font.end(), {'F', 1, 0, 255, 8});
  uint8_t buf[16];
  for (int ch = 0; ch < 256; ch++) {
    const Glyph *g = nullptr;
    for (auto &x : GLYPHS) if (x.code == ch) { g = &x; break; }
    if (g) {
      font.push_back(g->w);
      font.insert(font.end(), g->c, g->c + g->w);
    } else {
      uint8_t w = mx->getChar(ch, sizeof buf, buf);
      font.push_back(w);
      font.insert(font.end(), buf, buf + w);
    }
  }
  P->setFont(font.data());
}

void displayReinit(uint8_t orient) {
  if (P) { P->displayClear(); delete P; P = nullptr; }
  auto type = (MD_MAX72XX::moduleType_t)(MD_MAX72XX::DR0CR0RR0_HW + (orient & 7));
#if defined(ESP8266)
  if (cfg.hw.clk == 14 && cfg.hw.din == 13)
    P = new MD_Parola(type, cfg.hw.cs, cfg.hw.devices);                 // hardware SPI
  else
    P = new MD_Parola(type, cfg.hw.din, cfg.hw.clk, cfg.hw.cs, cfg.hw.devices);
#else
  SPI.end();
  SPI.begin(cfg.hw.clk, -1, cfg.hw.din, cfg.hw.cs);                       // any pins on ESP32
  P = new MD_Parola(type, SPI, cfg.hw.cs, cfg.hw.devices);
#endif
  P->begin();
  buildFont();
  P->setZoneEffect(0, flipped, PA_FLIP_UD);
  P->setZoneEffect(0, flipped, PA_FLIP_LR);
  P->setIntensity(cfg.brightness);
  P->displayClear();
}

void displayBegin() { displayReinit(cfg.hw.orient); }

// 180-degree rotation for when the box is turned over (mercury tilt switch). Parola applies it while
// drawing, so scrolling still reads left-to-right for the viewer.
void displaySetFlip(bool f) {
  if (f == flipped) return;
  flipped = f;
  if (!P) return;
  P->setZoneEffect(0, f, PA_FLIP_UD);
  P->setZoneEffect(0, f, PA_FLIP_LR);
  P->displayReset();                    // redraw the current text with the new rotation
}

bool displayFlipped() { return flipped; }

void displaySetBrightness(uint8_t b) { if (P) P->setIntensity(min<uint8_t>(b, 15)); }

uint8_t displayWidth() { return cfg.hw.devices * 8; }

void showStatus(const char *txt) {
  if (!P) return;
  strlcpy(statusBuf, txt, sizeof statusBuf);
  P->setCharSpacing(1);
  P->displayClear();
  P->displayText(statusBuf, PA_CENTER, 0, 0, PA_PRINT, PA_NO_EFFECT);
  P->displayAnimate();
}

// Current frame, left-to-right, two hex chars per column (bit0 = top row).
String displayFrameHex() {
  String s;
  if (!P) return s;
  MD_MAX72XX *mx = P->getGraphicObject();
  uint16_t w = displayWidth();
  s.reserve(w * 2);
  char b[3];
  for (int k = 0; k < w; k++) {
    // MD_MAX72XX column 0 is the right-most. When flipped, the buffer is rotated 180 degrees, so
    // undo it here: the web preview shows what the viewer sees.
    uint8_t c = mx->getColumn(flipped ? k : w - 1 - k);
    if (flipped) { uint8_t r = 0; for (int i = 0; i < 8; i++) if (c & (1 << i)) r |= 0x80 >> i; c = r; }
    snprintf(b, sizeof b, "%02x", c);
    s += b;
  }
  return s;
}

void displayLoop() {}
