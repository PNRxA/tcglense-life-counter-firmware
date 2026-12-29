// What the vibration motor and the LED ring do, as pure logic: the board layer
// (src/haptics.*, src/leds.*) only plays the effect / shows the pixels it is
// given. Times are milliseconds, colours are RGB565 like the canvas's.
#pragma once
#include <stdint.h>

#include "app.h"
#include "input.h"

namespace tcgd {

// How far the backlight is up; the ring and the motor follow it.
enum class ScreenPower { Off, Dim, On };

// ---- vibration --------------------------------------------------------------------
// In rising priority: of two effects due at once, the stronger one plays.
enum class HapticEffect { None, Tap, Detent, Back, GameOver };

class HapticLogic {
 public:
  struct Config {
    uint32_t detentGapMs = 45;     // a fast spin clicks at most this often
    uint32_t effectGapMs = 120;    // nothing on top of a tap / back effect
    uint32_t gameOverGapMs = 700;  // ...or of the long game-over one
  };
  HapticLogic() = default;
  explicit HapticLogic(const Config& c) : cfg_(c) {}

  // Report input the App has just handled; `changed`: App::revision() moved,
  // i.e. it did something. Input that only wakes the screen isn't reported.
  void onKnob(bool changed) {
    if (changed) want(HapticEffect::Detent);
  }
  void onGesture(const Gesture& g, bool changed);

  // Call every loop. allowed = false (setup portal, still booting) keeps the
  // motor off and forgets what was due. Returns the effect to play now.
  HapticEffect update(bool allowed, ScreenPower power, Screen screen, uint64_t nowMs);

 private:
  void want(HapticEffect e) {
    if (e > pending_) pending_ = e;
  }
  Config cfg_;
  HapticEffect pending_ = HapticEffect::None;
  HapticEffect playing_ = HapticEffect::None;
  uint64_t busyUntil_ = 0;
  bool seen_ = false;
  Screen last_ = Screen::Pairing;
};

// ---- LED ring ---------------------------------------------------------------------
struct LedColor {
  uint8_t r = 0, g = 0, b = 0;
  bool operator==(const LedColor& o) const { return r == o.r && g == o.g && b == o.b; }
};

// Brightness = r + g + b of one LED (each 0..255). The ring hangs off the
// battery rail, so these are the current limit too; see ringMilliamps().
constexpr int kLedPulse = 64;   // the peak of a life-change pulse: the cap
constexpr int kLedSteady = 24;  // normal
constexpr int kLedDim = 8;      // while the backlight is dimmed
constexpr int kMaxRingLeds = 16;

// Upper bound for the ring's current, taking 20 mA per fully lit channel (the
// high end for WS2812 parts) and 1 mA per LED for its controller.
constexpr int ringMilliamps(int leds, int levelSum) { return (leds * levelSum * 20 + 254) / 255 + leds; }

// The screen colour's hue at r + g + b <= levelSum.
LedColor ledColor(uint16_t rgb565Color, int levelSum);

struct RingInput {
  bool allowed = false;  // false: setup portal, or still booting -> all off
  ScreenPower power = ScreenPower::On;
  bool offline = false;   // Wi-Fi is down
  bool retrying = false;  // the server doesn't answer
  bool inGame = false;    // the game screen, with a seat selected; then:
  uint16_t seatColor = 0;
  long long gameId = 0, seatId = 0;
  int life = 0;  // the total shown for that seat
};

// What the ring has to show for the App's current state. `allowed`: off until
// the device has been online once and while the setup hotspot is open - then
// the radio draws the most, off the same battery. That includes an offline game.
RingInput ringInput(const App& app, ScreenPower power, uint64_t nowMs);

class RingLogic {
 public:
  static constexpr uint32_t kPulseMs = 260;
  // Fill `out[0..n)`. The selected seat's colour all round, brighter for a
  // moment when its total goes up and darker when it goes down. While offline
  // (red) or retrying (amber) every other LED shows that instead.
  void update(const RingInput& in, uint64_t nowMs, LedColor* out, int n);

 private:
  bool tracking_ = false;
  long long gameId_ = 0, seatId_ = 0;
  int life_ = 0;
  int pulse_ = 0;  // +1 up, -1 down, 0 none
  uint64_t pulseAt_ = 0;
};

}  // namespace tcgd
