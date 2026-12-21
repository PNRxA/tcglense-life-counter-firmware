#include "input.h"

namespace tcgd {

void mapTouch(const TouchTransform& t, int rawX, int rawY, int& x, int& y) {
  int a = rawX, b = rawY;
  if (t.swapXY) {
    a = rawY;
    b = rawX;
  }
  if (t.invertX) a = t.width - 1 - a;
  if (t.invertY) b = t.height - 1 - b;
  if (a < 0) a = 0;
  if (b < 0) b = 0;
  if (a > t.width - 1) a = t.width - 1;
  if (b > t.height - 1) b = t.height - 1;
  x = a;
  y = b;
}

const char* gestureName(GestureType t) {
  switch (t) {
    case GestureType::None: return "none";
    case GestureType::Tap: return "tap";
    case GestureType::LongPress: return "long-press";
    case GestureType::SwipeLeft: return "swipe-left";
    case GestureType::SwipeRight: return "swipe-right";
    case GestureType::SwipeUp: return "swipe-up";
    case GestureType::SwipeDown: return "swipe-down";
  }
  return "?";
}

Gesture GestureClassifier::update(bool touching, int x, int y, uint64_t nowMs) {
  Gesture g;
  if (touching) {
    if (!down_) {
      down_ = true;
      longFired_ = false;
      x0_ = xl_ = x;
      y0_ = yl_ = y;
      maxDist2_ = 0;
      t0_ = nowMs;
    }
    releasing_ = false;
    xl_ = x;
    yl_ = y;
    int dx = x - x0_, dy = y - y0_;
    int d2 = dx * dx + dy * dy;
    if (d2 > maxDist2_) maxDist2_ = d2;
    if (!longFired_ && nowMs - t0_ >= cfg_.longPressMs && maxDist2_ <= cfg_.tapSlopPx * cfg_.tapSlopPx) {
      longFired_ = true;
      g.type = GestureType::LongPress;
      g.x = x0_;
      g.y = y0_;
    }
    return g;
  }
  if (!down_) return g;
  if (!releasing_) {
    releasing_ = true;
    tRelease_ = nowMs;
  }
  if (nowMs - tRelease_ < cfg_.releaseDebounceMs) return g;
  // Released for good.
  down_ = false;
  releasing_ = false;
  if (longFired_) return g;
  int dx = xl_ - x0_, dy = yl_ - y0_;
  int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
  uint64_t dur = tRelease_ - t0_;
  g.x = x0_;
  g.y = y0_;
  if ((adx >= cfg_.swipeMinPx || ady >= cfg_.swipeMinPx) && dur <= cfg_.swipeMaxMs) {
    if (adx >= ady) g.type = dx > 0 ? GestureType::SwipeRight : GestureType::SwipeLeft;
    else g.type = dy > 0 ? GestureType::SwipeDown : GestureType::SwipeUp;
  } else if (maxDist2_ <= cfg_.tapSlopPx * cfg_.tapSlopPx && dur < cfg_.longPressMs) {
    g.type = GestureType::Tap;
  }
  return g;
}

}  // namespace tcgd
