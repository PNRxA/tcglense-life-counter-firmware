#include "layout.h"

#include <cmath>

namespace tcgd {

namespace {

constexpr float kPi = 3.14159265358979f;
constexpr float kLabelPad = 4.0f;

float deg2rad(float d) { return d * kPi / 180.0f; }

// Angle of (dx, dy) clockwise from 12 o'clock, in [0, 360).
float angleOf(float dx, float dy) {
  float a = std::atan2(dx, -dy) * 180.0f / kPi;
  if (a < 0) a += 360.0f;
  if (a >= 360.0f) a -= 360.0f;
  return a;
}

// Angular offset of `a` from `a0`, in [0, 360).
float offsetFrom(float a, float a0) {
  float d = std::fmod(a - a0, 360.0f);
  if (d < 0) d += 360.0f;
  return d;
}

// Perpendicular distance from (dx, dy) to the line through the centre at angle a.
float distToRay(float dx, float dy, float a) {
  float r = deg2rad(a);
  return std::fabs(std::sin(r) * dy + std::cos(r) * dx);
}

}  // namespace

bool insideRegion(const Layout& l, const SeatRegion& r, float x, float y, float pad) {
  float dx = x - l.cx, dy = y - l.cy;
  float d = std::sqrt(dx * dx + dy * dy);
  if (d > r.rOut - pad) return false;
  if (r.rIn > 0 && d < r.rIn + pad) return false;
  if (r.span >= 360.0f) return true;
  float off = offsetFrom(angleOf(dx, dy), r.a0);
  if (off > r.span) return false;
  if (pad > 0) {
    if (distToRay(dx, dy, r.a0) < pad) return false;
    if (distToRay(dx, dy, r.a0 + r.span) < pad) return false;
  }
  return true;
}

int hitTest(const Layout& l, float x, float y) {
  float dx = x - l.cx, dy = y - l.cy;
  float d = std::sqrt(dx * dx + dy * dy);
  if (d > l.radius + 2.0f) return -1;  // a little slack at the rim
  if (l.centerR > 0 && d < l.centerR) return -1;
  if (l.seats <= 1) return 0;
  float a = angleOf(dx, dy);
  for (size_t i = 0; i < l.regions.size(); i++) {
    if (offsetFrom(a, l.regions[i].a0) < l.regions[i].span) return (int)i;
  }
  return -1;
}

bool boxFits(const Layout& l, const SeatRegion& r, float x, float y, int width, int height, float pad) {
  float hw = width / 2.0f, hh = height / 2.0f;
  // Corners, edge midpoints and a few points along each edge: a box whose
  // sampled outline is inside a convex-ish region is inside it (the annular
  // sector isn't convex on its inner arc, so we sample the edges densely).
  const int steps = 8;
  for (int i = 0; i <= steps; i++) {
    float t = (float)i / steps;
    float px = x - hw + t * width;
    float py = y - hh + t * height;
    if (!insideRegion(l, r, px, y - hh, pad) || !insideRegion(l, r, px, y + hh, pad)) return false;
    if (!insideRegion(l, r, x - hw, py, pad) || !insideRegion(l, r, x + hw, py, pad)) return false;
  }
  return true;
}

int fitScale(const Layout& l, const SeatRegion& r, size_t chars, int maxScale) {
  for (int s = maxScale; s >= 1; s--) {
    if (boxFits(l, r, r.labelX, r.labelY, textWidth(chars, s), digitHeight(s), kLabelPad)) return s;
  }
  return 0;
}

MicSpot micSpot(const Layout& l) {
  if (l.centerR > 0) return {(int)l.cx, (int)(l.cy + (l.centerR > 70 ? 60 : l.centerR > 64 ? 58 : 54)), 0};
  if (l.seats == 2) return {(int)l.cx, 178, 16};
  return {(int)l.cx, 320, 16};
}

bool micAt(const Layout& l, float x, float y) {
  MicSpot m = micSpot(l);
  float r = m.button ? m.button + 12.0f : l.centerR;
  float dx = x - (m.button ? m.x : l.cx), dy = y - (m.button ? m.y : l.cy);
  return dx * dx + dy * dy < r * r;
}

Layout layoutFor(int seats, int width, int height) {
  if (seats < 1) seats = 1;
  if (seats > 12) seats = 12;
  Layout l;
  l.seats = seats;
  l.cx = width / 2.0f;
  l.cy = height / 2.0f;
  l.radius = (width < height ? width : height) / 2.0f - 2.0f;
  const float R = l.radius;

  if (seats == 1) {
    SeatRegion r;
    r.rIn = 0;
    r.rOut = R;
    r.a0 = 0;
    r.span = 360;
    r.labelX = l.cx;
    r.labelY = l.cy;
    l.regions.push_back(r);
  } else if (seats == 2) {
    for (int i = 0; i < 2; i++) {
      SeatRegion r;
      r.rIn = 0;
      r.rOut = R;
      r.a0 = i == 0 ? 90.0f : 270.0f;  // seat 1 = bottom half, seat 2 = top half
      r.span = 180.0f;
      r.labelX = l.cx;
      r.labelY = l.cy + (i == 0 ? 1 : -1) * R * 0.42f;
      l.regions.push_back(r);
    }
  } else {
    // Wedges around a central disc. Fewer seats leave room for a bigger disc.
    l.centerR = seats <= 4 ? 74.0f : (seats <= 8 ? 70.0f : 64.0f);
    float span = 360.0f / seats;
    for (int i = 0; i < seats; i++) {
      SeatRegion r;
      r.rIn = l.centerR;
      r.rOut = R;
      float mid = 180.0f + i * span;
      r.a0 = mid - span / 2.0f;
      while (r.a0 < 0) r.a0 += 360.0f;
      while (r.a0 >= 360.0f) r.a0 -= 360.0f;
      r.span = span;
      float rm = (l.centerR + R) / 2.0f;
      float a = deg2rad(mid);
      r.labelX = l.cx + rm * std::sin(a);
      r.labelY = l.cy - rm * std::cos(a);
      l.regions.push_back(r);
    }
  }

  // Font scales: the biggest that fits a 3-character total ("-12", "120").
  const int maxScale = seats == 1 ? 16 : (seats == 2 ? 10 : 8);
  for (auto& r : l.regions) {
    r.lifeScale = fitScale(l, r, 3, maxScale);
    // A name line (up to 8 characters, the font's full height) under the total.
    r.nameScale = 0;
    for (int s = 2; s >= 1; s--) {
      float y = r.labelY + digitHeight(r.lifeScale) / 2.0f + 4.0f + 4.0f * s;
      if (boxFits(l, r, r.labelX, y, textWidth(8, s), 8 * s, kLabelPad)) {
        r.nameScale = s;
        r.nameY = y;
        break;
      }
    }
  }
  if (l.centerR > 0) {
    // The central disc holds a 3-character total plus a name line above it.
    SeatRegion c;
    c.rOut = l.centerR;
    c.span = 360;
    c.labelX = l.cx;
    c.labelY = l.cy + 8;
    l.centerScale = fitScale(l, c, 3, 8);
  }
  return l;
}

}  // namespace tcgd
