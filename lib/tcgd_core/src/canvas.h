// A 16-bit (RGB565) frame buffer with the few primitives the UI needs: filled
// circles and seat regions, 5x8 text at integer scales (smoothed with EPX at
// scale 4+), and QR codes. The device renders a whole frame here (in PSRAM)
// and pushes it to the panel; the simulator renders the very same pixels to
// a PNG.
#pragma once
#include <stdint.h>

#include <string>
#include <vector>

#include "layout.h"

namespace tcgd {

constexpr uint16_t rgb565(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

enum class Align { Left, Center, Right };

class Canvas {
 public:
  // `buf` must hold w*h pixels and outlive the canvas.
  Canvas(int w, int h, uint16_t* buf) : w_(w), h_(h), buf_(buf) {}
  int width() const { return w_; }
  int height() const { return h_; }
  uint16_t* data() { return buf_; }
  const uint16_t* data() const { return buf_; }
  uint16_t at(int x, int y) const { return buf_[y * w_ + x]; }

  void fill(uint16_t c);
  void setPixel(int x, int y, uint16_t c) {
    if (x >= 0 && y >= 0 && x < w_ && y < h_) buf_[y * w_ + x] = c;
  }
  void fillRect(int x, int y, int w, int h, uint16_t c);
  void fillCircle(float cx, float cy, float r, uint16_t c);
  void fillRing(float cx, float cy, float rIn, float rOut, uint16_t c);
  // A rectangle with semicircular ends (a "pill").
  void fillPill(int cx, int cy, int w, int h, uint16_t c);
  // A seat region of a layout, `pad` px inside its edges.
  void fillRegion(const Layout& l, const SeatRegion& r, float pad, uint16_t c);

  // Text centred vertically on `cy`; `x` is the left edge, centre or right
  // edge per `align`. Characters outside printable ASCII draw as '?'.
  // Returns the drawn width.
  int drawText(int x, int cy, const std::string& s, int scale, uint16_t color, Align align = Align::Center);

  // QR code modules (a qrcodegen buffer) with its top-left at (x, y).
  void drawQr(const std::vector<uint8_t>& qr, int x, int y, int module, uint16_t dark, uint16_t light);

 private:
  void glyph(int x, int y, char ch, int scale, uint16_t color);
  int w_, h_;
  uint16_t* buf_;
};

// Which seat region (if any) every pixel belongs to, for one layout. Built
// once per seat count (one sqrt + atan2 per pixel); filling every region of
// a frame is then one table lookup per pixel - fast enough to redraw on each
// knob detent on the device.
class RegionMap {
 public:
  void build(const Layout& l, int w, int h, float pad);
  bool builtFor(int seats) const { return seats_ == seats && !idx_.empty(); }
  // colors[i] for region i; pixels in no region are left alone. Region
  // `outlined` (if any) gets a kOutline px border of `outline` inside its edges.
  void paint(Canvas& c, const uint16_t* colors, int outlined = -1, uint16_t outline = 0) const;
  int at(int x, int y) const {
    uint8_t v = idx_[(size_t)y * w_ + x];
    return v == kNone ? -1 : v & ~kEdge;
  }
  static constexpr float kOutline = 3.0f;

 private:
  static constexpr uint8_t kNone = 255, kEdge = 0x80;  // region index, plus kEdge on its border
  int seats_ = 0, w_ = 0, h_ = 0;
  std::vector<uint8_t> idx_;
};

// Encode text as a QR code (byte mode, ECC medium, version 1..10).
bool makeQr(const std::string& text, std::vector<uint8_t>& out);
int qrSize(const std::vector<uint8_t>& qr);  // modules per side (0 = invalid)

// Cut `s` so it fits in `maxWidth` px at `scale`, ending in ".." if cut.
std::string fitText(const std::string& s, int maxWidth, int scale);
// The same text for a 5x8 ASCII font: dashes, quotes and accented Latin letters
// become their plain look-alikes ("Lim-Dul", "Token Creature - Human"); what has
// none is left for asciiOnly().
std::string foldText(const std::string& s);
// `s` (folded) broken at spaces into lines of at most `maxChars[i]` characters
// for line i (the last value repeats). Too many lines: the last one ends in "..".
// Words longer than a line are cut. `cut`: whether anything was left out.
std::vector<std::string> wrapText(const std::string& s, const std::vector<int>& maxChars, int maxLines,
                                  bool* cut = nullptr);
// Non-ASCII bytes collapse to '?', one per UTF-8 code point.
std::string asciiOnly(const std::string& s);

}  // namespace tcgd
