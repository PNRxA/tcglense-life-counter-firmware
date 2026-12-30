#include "canvas.h"

#include <algorithm>
#include <cmath>

#include "font5x8.h"
#include "qrcodegen.h"

namespace tcgd {

void Canvas::fill(uint16_t c) {
  for (int i = 0; i < w_ * h_; i++) buf_[i] = c;
}

void Canvas::fillRect(int x, int y, int w, int h, uint16_t c) {
  int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int x1 = x + w > w_ ? w_ : x + w, y1 = y + h > h_ ? h_ : y + h;
  for (int yy = y0; yy < y1; yy++)
    for (int xx = x0; xx < x1; xx++) buf_[yy * w_ + xx] = c;
}

void Canvas::fillRing(float cx, float cy, float rIn, float rOut, uint16_t c) {
  int y0 = (int)std::floor(cy - rOut), y1 = (int)std::ceil(cy + rOut);
  for (int y = y0; y <= y1; y++) {
    float dy = y + 0.5f - cy;
    float o2 = rOut * rOut - dy * dy;
    if (o2 < 0) continue;
    float xo = std::sqrt(o2);
    float i2 = rIn * rIn - dy * dy;
    float xi = i2 > 0 ? std::sqrt(i2) : -1.0f;
    int a0 = (int)std::ceil(cx - xo - 0.5f), a1 = (int)std::floor(cx + xo - 0.5f);
    for (int x = a0; x <= a1; x++) {
      float dx = x + 0.5f - cx;
      if (xi >= 0 && std::fabs(dx) < xi) continue;
      setPixel(x, y, c);
    }
  }
}

void Canvas::fillCircle(float cx, float cy, float r, uint16_t c) { fillRing(cx, cy, 0, r, c); }

void Canvas::fillPill(int cx, int cy, int w, int h, uint16_t c) {
  int r = h / 2;
  if (w < h) w = h;
  fillRect(cx - w / 2 + r, cy - r, w - 2 * r, h, c);
  fillCircle((float)(cx - w / 2 + r), (float)cy, (float)r, c);
  fillCircle((float)(cx + w / 2 - r), (float)cy, (float)r, c);
}

void Canvas::fillRegion(const Layout& l, const SeatRegion& r, float pad, uint16_t c) {
  int y0 = (int)std::floor(l.cy - r.rOut), y1 = (int)std::ceil(l.cy + r.rOut);
  int x0 = (int)std::floor(l.cx - r.rOut), x1 = (int)std::ceil(l.cx + r.rOut);
  if (y0 < 0) y0 = 0;
  if (x0 < 0) x0 = 0;
  if (y1 > h_ - 1) y1 = h_ - 1;
  if (x1 > w_ - 1) x1 = w_ - 1;
  for (int y = y0; y <= y1; y++)
    for (int x = x0; x <= x1; x++)
      if (insideRegion(l, r, x + 0.5f, y + 0.5f, pad)) buf_[y * w_ + x] = c;
}

void Canvas::glyph(int x, int y, char ch, int scale, uint16_t color) {
  if (ch < kFontFirst || ch > kFontLast) ch = '?';
  const uint8_t* rows = kFont5x8[ch - kFontFirst];
  auto bit = [&](int gx, int gy) -> bool {
    if (gx < 0 || gy < 0 || gx >= kFontW || gy >= kFontH) return false;
    return (rows[gy] >> (kFontW - 1 - gx)) & 1;
  };
  if (scale >= 4 && scale % 2 == 0) {
    // EPX / Scale2x: double the glyph with its diagonals smoothed, then
    // scale that by scale/2. Big totals read much better than plain blocks.
    int s = scale / 2;
    for (int gy = 0; gy < kFontH; gy++) {
      for (int gx = 0; gx < kFontW; gx++) {
        bool P = bit(gx, gy), A = bit(gx, gy - 1), B = bit(gx + 1, gy), C = bit(gx - 1, gy), D = bit(gx, gy + 1);
        bool q[4] = {P, P, P, P};
        if (C == A && C != D && A != B) q[0] = A;
        if (A == B && A != C && B != D) q[1] = B;
        if (D == C && D != B && C != A) q[2] = C;
        if (B == D && B != A && D != C) q[3] = D;
        for (int k = 0; k < 4; k++) {
          if (!q[k]) continue;
          fillRect(x + (gx * 2 + (k & 1)) * s, y + (gy * 2 + (k >> 1)) * s, s, s, color);
        }
      }
    }
    return;
  }
  for (int gy = 0; gy < kFontH; gy++)
    for (int gx = 0; gx < kFontW; gx++)
      if (bit(gx, gy)) fillRect(x + gx * scale, y + gy * scale, scale, scale, color);
}

std::string asciiOnly(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) {
      out.push_back(c >= 0x20 && c < 0x7F ? (char)c : '?');
    } else if ((c & 0xC0) != 0x80) {
      out.push_back('?');  // one per code point (lead byte)
    }
  }
  return out;
}

int Canvas::drawText(int x, int cy, const std::string& s0, int scale, uint16_t color, Align align) {
  if (scale < 1) return 0;
  std::string s = asciiOnly(s0);
  int w = textWidth(s.size(), scale);
  int left = align == Align::Left ? x : (align == Align::Center ? x - w / 2 : x - w);
  // Centre on the cap height (rows 0-6); the descender row hangs below.
  int top = cy - (7 * scale) / 2;
  for (size_t i = 0; i < s.size(); i++) glyph(left + (int)i * 6 * scale, top, s[i], scale, color);
  return w;
}

void Canvas::drawQr(const std::vector<uint8_t>& qr, int x, int y, int module, uint16_t dark, uint16_t light) {
  int n = qrSize(qr);
  if (n <= 0) return;
  const int quiet = 2;
  fillRect(x, y, (n + 2 * quiet) * module, (n + 2 * quiet) * module, light);
  for (int qy = 0; qy < n; qy++)
    for (int qx = 0; qx < n; qx++)
      if (qrcodegen_getModule(qr.data(), qx, qy))
        fillRect(x + (qx + quiet) * module, y + (qy + quiet) * module, module, module, dark);
}

void RegionMap::build(const Layout& l, int w, int h, float pad) {
  seats_ = l.seats;
  w_ = w;
  h_ = h;
  idx_.assign((size_t)w * h, kNone);
  for (int y = 0; y < h; y++) {
    for (int x = 0; x < w; x++) {
      float px = x + 0.5f, py = y + 0.5f;
      int i = hitTest(l, px, py);  // O(1): radius + angle
      if (i < 0 || !insideRegion(l, l.regions[i], px, py, pad)) continue;
      bool edge = !insideRegion(l, l.regions[i], px, py, pad + kOutline);
      idx_[(size_t)y * w + x] = (uint8_t)(i | (edge ? kEdge : 0));
    }
  }
}

void RegionMap::paint(Canvas& c, const uint16_t* colors, int outlined, uint16_t outline) const {
  uint16_t* p = c.data();
  size_t n = idx_.size();
  if ((size_t)c.width() * c.height() != n) return;
  for (size_t i = 0; i < n; i++) {
    uint8_t v = idx_[i];
    if (v == kNone) continue;
    int region = v & ~kEdge;
    p[i] = (v & kEdge) && region == outlined ? outline : colors[region];
  }
}

bool makeQr(const std::string& text, std::vector<uint8_t>& out) {
  std::vector<uint8_t> tmp(qrcodegen_BUFFER_LEN_FOR_VERSION(10));
  out.assign(qrcodegen_BUFFER_LEN_FOR_VERSION(10), 0);
  bool ok = qrcodegen_encodeText(text.c_str(), tmp.data(), out.data(), qrcodegen_Ecc_MEDIUM, 1, 10,
                                 qrcodegen_Mask_AUTO, true);
  if (!ok) out.clear();
  return ok;
}

int qrSize(const std::vector<uint8_t>& qr) { return qr.empty() ? 0 : qrcodegen_getSize(qr.data()); }

std::string fitText(const std::string& s0, int maxWidth, int scale) {
  std::string s = asciiOnly(s0);
  if (textWidth(s.size(), scale) <= maxWidth) return s;
  while (!s.empty() && textWidth(s.size() + 2, scale) > maxWidth) s.pop_back();
  while (!s.empty() && s.back() == ' ') s.pop_back();
  return s + "..";
}

std::string foldText(const std::string& s) {
  // U+00C0..U+00FF, one or two letters each.
  static const char* const kLatin[64] = {
      "A", "A", "A", "A", "A", "A", "AE", "C", "E", "E", "E", "E", "I", "I", "I", "I",
      "D", "N", "O", "O", "O", "O", "O",  "x", "O", "U", "U", "U", "U", "Y", "Th", "ss",
      "a", "a", "a", "a", "a", "a", "ae", "c", "e", "e", "e", "e", "i", "i", "i", "i",
      "d", "n", "o", "o", "o", "o", "o",  "/", "o", "u", "u", "u", "u", "y", "th", "y"};
  // U+0100..U+017F, Latin Extended-A.
  static const char* const kExtended[128] = {
      "A", "a", "A", "a", "A", "a", "C", "c", "C", "c", "C", "c", "C", "c", "D", "d",
      "D", "d", "E", "e", "E", "e", "E", "e", "E", "e", "E", "e", "G", "g", "G", "g",
      "G", "g", "G", "g", "H", "h", "H", "h", "I", "i", "I", "i", "I", "i", "I", "i",
      "I", "i", "IJ", "ij", "J", "j", "K", "k", "k", "L", "l", "L", "l", "L", "l", "L",
      "l", "L", "l", "N", "n", "N", "n", "N", "n", "'n", "N", "n", "O", "o", "O", "o",
      "O", "o", "OE", "oe", "R", "r", "R", "r", "R", "r", "S", "s", "S", "s", "S", "s",
      "S", "s", "T", "t", "T", "t", "T", "t", "U", "u", "U", "u", "U", "u", "U", "u",
      "U", "u", "U", "u", "W", "w", "Y", "y", "Y", "Z", "z", "Z", "z", "Z", "z", "s"};
  std::string out;
  for (size_t i = 0; i < s.size(); i++) {
    unsigned char c = (unsigned char)s[i], d = i + 1 < s.size() ? (unsigned char)s[i + 1] : 0;
    unsigned char e = i + 2 < s.size() ? (unsigned char)s[i + 2] : 0;
    if (c == 0xC3 && d >= 0x80 && d <= 0xBF) {
      out += kLatin[d - 0x80];
      i++;
    } else if ((c == 0xC4 || c == 0xC5) && d >= 0x80 && d <= 0xBF) {
      out += kExtended[(c - 0xC4) * 64 + d - 0x80];
      i++;
    } else if (c == 0xC8 && d >= 0x98 && d <= 0x9B) {  // U+0218..U+021B, Romanian
      out += "SsTt"[d - 0x98];
      i++;
    } else if ((c == 0xCC && d >= 0x80 && d <= 0xBF) || (c == 0xCD && d >= 0x80 && d <= 0xAF)) {
      i++;  // U+0300..U+036F: an accent on the letter before it
    } else if (c == 0xC2 && (d == 0xA0 || d == 0xAD)) {  // no-break space, soft hyphen
      if (d == 0xA0) out += ' ';
      i++;
    } else if (c == 0xE2 && d == 0x80 && ((e >= 0x90 && e <= 0x9E) || e == 0xA2 || e == 0xA6)) {
      out += e <= 0x95 ? "-" : e <= 0x9B ? "'" : e <= 0x9E ? "\"" : e == 0xA2 ? "*" : "...";
      i += 2;
    } else if (c == 0xE2 && d == 0x88 && e == 0x92) {  // minus
      out += '-';
      i += 2;
    } else {
      out += (char)c;
    }
  }
  return out;
}

std::vector<std::string> wrapText(const std::string& s0, const std::vector<int>& maxChars, int maxLines, bool* cut) {
  std::string s = asciiOnly(foldText(s0));
  std::vector<std::string> lines;
  size_t p = s.find_first_not_of(' ');
  if (cut) *cut = false;
  while (p != std::string::npos && (int)lines.size() < maxLines) {
    size_t width = (size_t)std::max(3, maxChars[std::min(lines.size(), maxChars.size() - 1)]);
    size_t end = s.size();
    if (end - p > width) {
      end = s.rfind(' ', p + width);  // a space just past the line still ends it
      if (end == std::string::npos || end <= p) end = p + width;
    }
    size_t next = s.find_first_not_of(' ', end);
    if (next != std::string::npos && (int)lines.size() + 1 == maxLines) {
      std::string last = s.substr(p, width - 2);
      while (!last.empty() && last.back() == ' ') last.pop_back();
      lines.push_back(last + "..");
      if (cut) *cut = true;
      return lines;
    }
    while (end > p && s[end - 1] == ' ') end--;
    lines.push_back(s.substr(p, end - p));
    p = next;
  }
  return lines;
}

}  // namespace tcgd
