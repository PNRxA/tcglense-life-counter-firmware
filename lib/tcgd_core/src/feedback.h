// What the vibration motor, the LED ring and the backlight do, as pure logic: the
// board layer (src/haptics.*, src/leds.*, src/display.*) only plays the effect /
// shows the pixels / sets the level it is given. Times are milliseconds, colours
// are RGB565 like the canvas's.
#pragma once
#include <stdint.h>

#include <algorithm>

#include "app.h"
#include "input.h"

namespace tcgd {

// How far the backlight is up; the ring and the motor follow it.
enum class ScreenPower { Off, Dim, On };

// The backlight's PWM level: `percent` (the setting) of `full` while in use.
// Dimmed it is `dim`, but always well below that.
int backlightLevel(ScreenPower power, int percent, int full, int dim);

// The backlight after `idleMs` without input: dimmed after `dimAfterSec`, off
// after `offSec` (the settings, 0 = never); off wins, so it may never be dimmed.
// Up while `keepAwake` (App::keepAwake()): a setting is being edited, where
// dimming would spoil the preview, or a voice print is open. Both end by themselves.
ScreenPower screenPower(uint64_t idleMs, int dimAfterSec, int offSec, bool keepAwake);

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

  // Call every loop. allowed = false (see ringInput()) keeps the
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

// Brightness = r + g + b of one LED. The full scale is one channel's worth: a
// pure colour at full duty, a mixed one split over its channels, and never
// white. That is a deliberate power limit (~273 mA for 13 LEDs, a third of all
// channels on): the ring hangs off the battery rail, whose capacity isn't
// known. See ringMilliamps().
constexpr int kLedFull = 255;
constexpr int kMaxRingLeds = 16;
// A brightness setting (0..100 %) as r + g + b.
constexpr int ledLevel(int percent) {
  return percent <= 0 ? 0 : percent >= 100 ? kLedFull : kLedFull * percent / 100;
}
// What the ring runs at: a quarter of the setting while the screen is dimmed,
// though not below the 5 % setting, to stay visible (nor above its own).
constexpr int ringLevel(int percent, ScreenPower power) {
  int on = ledLevel(percent);
  return power == ScreenPower::Off ? 0 : power == ScreenPower::On ? on : std::min(on, std::max(on / 4, ledLevel(5)));
}

// Upper bound for the ring's current, taking 20 mA per fully lit channel (the
// high end for WS2812 parts) and 1 mA per LED for its controller.
constexpr int ringMilliamps(int leds, int levelSum) { return (leds * levelSum * 20 + 254) / 255 + leds; }

// The screen colour's hue at r + g + b <= levelSum.
LedColor ledColor(uint16_t rgb565Color, int levelSum);

struct RingInput {
  bool allowed = false;  // false: setting up (see ringInput()) -> all off
  ScreenPower power = ScreenPower::On;  // the ring dims and goes dark with the screen
  int brightness = 100;                 // the setting, 0..100 %
  bool preview = false;                 // the setting is being changed: show previewColor
  uint16_t previewColor = 0;
  // A voice print is open: all LEDs while it listens, one in four until it is
  // done, all of them green once everything is sent. Steady, never blinking.
  enum class Voice { None, Listening, Open, Sent } voice = Voice::None;
  bool offline = false;   // Wi-Fi is down
  bool retrying = false;  // the server doesn't answer
  bool inGame = false;    // the game screen, with a seat selected; then:
  uint16_t seatColor = 0;
  long long gameId = 0, seatId = 0;
  int life = 0;  // the total shown for that seat
};

// What the ring has to show for the App's current state. `allowed`: silent
// and dark until the device has been online once and while the setup hotspot is
// open, except in an offline game (the ring of any game, minus the warnings) and
// in the settings. Those should be no harder on the battery than usual: the
// hotspot transmits at reduced power, and once online the motor and the ring run
// next to full-power Wi-Fi anyway.
RingInput ringInput(const App& app, ScreenPower power, uint64_t nowMs);

// What the ring shows. Steadily the selected seat's colour; without Wi-Fi (red)
// or while retrying (amber) every other LED shows that instead. When the seat's
// total changes the whole ring blinks, warnings included: dark, then red
// (down) or green (up), dark, then back. The dark gaps make it show on seats
// that are red or green themselves.
//
// Never more than kMaxLightUps new colours in any second (the photosensitive
// epilepsy limit is 3 flashes): while the total keeps changing the colour is
// held, not blinked, and it is held longer when there were blinks just before.
// The screen dimming or waking only changes the level, at once, blink or not.
class RingLogic {
 public:
  static constexpr uint32_t kGapMs = 100;   // dark before and after the colour
  static constexpr uint32_t kHoldMs = 400;  // the colour, counted from the last change
  static constexpr int kMaxLightUps = 3;
  void update(const RingInput& in, uint64_t nowMs, LedColor* out, int n);

 private:
  enum class Phase { Idle, GapIn, Color, GapOut };
  int lightUps(uint64_t nowMs) const;  // new colours in the last second
  void lightUp(uint64_t nowMs);
  void step(uint64_t nowMs);

  bool tracking_ = false;
  long long gameId_ = 0, seatId_ = 0;
  int life_ = 0;
  Phase phase_ = Phase::Idle;
  int want_ = 0;   // +1 up, -1 down: the latest change
  int shown_ = 0;  // the colour that is lit
  uint64_t phaseAt_ = 0, changeAt_ = 0;
  uint64_t lit_[kMaxLightUps] = {};  // when the last ones were, oldest first
  int litCount_ = 0;
};

}  // namespace tcgd
