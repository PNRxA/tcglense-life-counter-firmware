// Knob and touch input, as pure state machines fed with timestamps.
//
// The knob on the Guition JC3636K718C is NOT a quadrature encoder and has no
// push switch: it has two independent direction switches, each pulling its
// own GPIO low for one pulse per detent (community reports; see the
// README's hardware notes). The board layer samples both lines from a fast
// periodic timer and feeds the levels here.
#pragma once
#include <stdint.h>

namespace tcgd {

// ---- knob -----------------------------------------------------------------------
// One direction line: a level is accepted only once it has been stable for
// `qualifyUs` - on press AND on release - so the microsecond glitches seen on
// the opposite line when a detent releases (reported by an independent
// firmware for this knob) never count. Exactly one event per qualified press.
class PulseQualifier {
 public:
  explicit PulseQualifier(uint32_t qualifyUs = 1000) : qualify_(qualifyUs) {}
  bool sample(bool active, uint64_t tUs) {
    if (active != candidate_) {
      candidate_ = active;
      changedUs_ = tUs;
    }
    if (candidate_ == stable_ || tUs - changedUs_ < qualify_) return false;
    stable_ = candidate_;
    return stable_;
  }
  bool active() const { return stable_; }

 private:
  uint32_t qualify_;
  bool candidate_ = false, stable_ = false;
  uint64_t changedUs_ = 0;
};

// The two direction lines -> +1 / -1 per detent. Sample both lines often
// (every 250-500 us); a detent's pulse is tens of ms, a few ms when spun fast.
class KnobDecoder {
 public:
  struct Config {
    uint32_t qualifyUs = 1000;  // a level must hold this long to count
    bool invert = false;        // swap which line means "up"
  };
  KnobDecoder() : KnobDecoder(Config()) {}
  explicit KnobDecoder(const Config& c) : cfg_(c), inc_(c.qualifyUs), dec_(c.qualifyUs) {}
  // incActive / decActive: the "increase" / "decrease" line is pulled low.
  int sample(bool incActive, bool decActive, uint64_t tUs) {
    int step = 0;
    if (inc_.sample(incActive, tUs)) step += 1;
    if (dec_.sample(decActive, tUs)) step -= 1;
    return cfg_.invert ? -step : step;
  }

 private:
  Config cfg_;
  PulseQualifier inc_, dec_;
};

// Turns a sampled level (true = active/low) into one event per activation, for
// boards or tests that poll instead of using interrupts.
class EdgeDetector {
 public:
  bool update(bool active) {
    bool fire = active && !prev_;
    prev_ = active;
    return fire;
  }

 private:
  bool prev_ = false;
};

// ---- touch ------------------------------------------------------------------------
struct TouchTransform {
  bool swapXY = false;
  bool invertX = false;
  bool invertY = false;
  int width = 360;
  int height = 360;
};
// Raw controller coordinates -> screen coordinates (clamped to the screen).
void mapTouch(const TouchTransform& t, int rawX, int rawY, int& x, int& y);

enum class GestureType { None, Tap, LongPress, SwipeLeft, SwipeRight, SwipeUp, SwipeDown };
struct Gesture {
  GestureType type = GestureType::None;
  int x = 0, y = 0;  // where the touch started
};
const char* gestureName(GestureType t);

// Classifies one finger's touch into tap / long press / swipe.
//  * Tap: released within longPressMs, moved <= tapSlopPx.
//  * LongPress: held >= longPressMs without moving more than tapSlopPx; fires
//    while still held (once) - the release is then swallowed.
//  * Swipe: moved >= swipeMinPx within swipeMaxMs; the dominant axis wins.
// A release shorter than releaseDebounceMs is ignored (touch controllers
// drop single samples).
class GestureClassifier {
 public:
  struct Config {
    uint32_t longPressMs = 800;
    int tapSlopPx = 18;
    int swipeMinPx = 70;
    uint32_t swipeMaxMs = 900;
    uint32_t releaseDebounceMs = 50;
  };
  GestureClassifier() = default;
  explicit GestureClassifier(const Config& c) : cfg_(c) {}
  Gesture update(bool touching, int x, int y, uint64_t nowMs);
  bool down() const { return down_; }

 private:
  Config cfg_;
  bool down_ = false;
  bool releasing_ = false;
  bool longFired_ = false;
  int x0_ = 0, y0_ = 0, xl_ = 0, yl_ = 0;
  int maxDist2_ = 0;
  uint64_t t0_ = 0, tRelease_ = 0;
};

// "Back" everywhere but the game list: a long press or a left-to-right swipe.
inline bool isBack(const Gesture& g) {
  return g.type == GestureType::LongPress || g.type == GestureType::SwipeRight;
}

}  // namespace tcgd
