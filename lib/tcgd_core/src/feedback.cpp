#include "feedback.h"

#include "canvas.h"
#include "screens.h"

namespace tcgd {

void HapticLogic::onGesture(const Gesture& g, bool changed) {
  if (!changed || g.type == GestureType::None) return;
  want(isBack(g) ? HapticEffect::Back : HapticEffect::Tap);
}

HapticEffect HapticLogic::update(bool allowed, ScreenPower power, Screen screen, uint64_t nowMs) {
  if (seen_ && last_ == Screen::Game && screen == Screen::Finished) want(HapticEffect::GameOver);
  seen_ = true;
  last_ = screen;
  if (!allowed || power == ScreenPower::Off) {
    pending_ = HapticEffect::None;
    return HapticEffect::None;
  }
  if (pending_ == HapticEffect::None) return HapticEffect::None;
  if (nowMs < busyUntil_ && pending_ <= playing_) {
    // Detents wait for the gap and merge into one click, so a spin keeps
    // ticking; anything else that comes too soon is dropped.
    if (pending_ != HapticEffect::Detent || playing_ != HapticEffect::Detent) pending_ = HapticEffect::None;
    return HapticEffect::None;
  }
  playing_ = pending_;
  pending_ = HapticEffect::None;
  busyUntil_ = nowMs + (playing_ == HapticEffect::GameOver ? cfg_.gameOverGapMs
                        : playing_ == HapticEffect::Detent ? cfg_.detentGapMs
                                                           : cfg_.effectGapMs);
  return playing_;
}

LedColor ledColor(uint16_t c, int levelSum) {
  // LEDs are linear, screen colours aren't: square them (gamma ~2), or every
  // hue washes out towards white.
  int r = ((c >> 11) & 31) * 255 / 31, g = ((c >> 5) & 63) * 255 / 63, b = (c & 31) * 255 / 31;
  r *= r;
  g *= g;
  b *= b;
  long long sum = (long long)r + g + b;
  LedColor o;
  if (sum == 0 || levelSum <= 0) return o;
  o.r = (uint8_t)(r * (long long)levelSum / sum);
  o.g = (uint8_t)(g * (long long)levelSum / sum);
  o.b = (uint8_t)(b * (long long)levelSum / sum);
  return o;
}

RingInput ringInput(const App& app, ScreenPower power, uint64_t nowMs) {
  RingInput in;
  in.allowed = app.everOnline() && app.wifi() != WifiState::Portal;
  in.power = power;
  if (app.offlineOpen()) {
    // Being offline is no trouble here: the seat's colour only.
    if (app.screen() != Screen::OfflineGame) return in;
    const OfflineGame& g = app.offlineGame();
    in.inGame = true;
    in.seatColor = seatColors(g.selected()).selected;
    in.gameId = 0;  // no server game has it
    in.seatId = g.selected() + 1;
    in.life = g.life(g.selected());
    return in;
  }
  in.offline = app.wifi() != WifiState::Up;
  in.retrying = app.backingOff(nowMs);
  const GameSync* s = app.screen() == Screen::Game ? app.openSync() : nullptr;
  int seat = s && s->hasGame() ? app.selectedSeatIndex() : -1;
  if (seat >= 0) {
    in.inGame = true;
    in.seatColor = seatColors(s->game().players[seat].position).selected;
    in.gameId = app.openGameId();
    in.seatId = app.selectedPlayer();
    in.life = s->displayLife(seat);
  }
  return in;
}

void RingLogic::update(const RingInput& in, uint64_t nowMs, LedColor* out, int n) {
  for (int i = 0; i < n; i++) out[i] = LedColor();

  if (in.inGame) {
    bool same = tracking_ && gameId_ == in.gameId && seatId_ == in.seatId;
    if (!same) {
      pulse_ = 0;  // another seat: its colour is the feedback
    } else if (in.life != life_) {
      pulse_ = in.life > life_ ? 1 : -1;
      pulseAt_ = nowMs;
    }
    gameId_ = in.gameId;
    seatId_ = in.seatId;
    life_ = in.life;
  } else {
    pulse_ = 0;
  }
  tracking_ = in.inGame;

  if (!in.allowed || in.power == ScreenPower::Off) return;

  int base = in.power == ScreenPower::Dim ? kLedDim : kLedSteady;
  int seatLevel = base;
  if (pulse_ != 0) {
    uint64_t age = nowMs - pulseAt_;
    if (age >= kPulseMs) {
      pulse_ = 0;
    } else {
      int target = pulse_ < 0 ? 0 : in.power == ScreenPower::Dim ? kLedSteady : kLedPulse;
      seatLevel = target + (base - target) * (int)age / (int)kPulseMs;
    }
  }
  bool status = in.offline || in.retrying;
  LedColor seat = in.inGame ? ledColor(in.seatColor, seatLevel) : LedColor();
  LedColor warn = ledColor(in.offline ? rgb565(255, 0, 0) : rgb565(255, 150, 0), base);
  for (int i = 0; i < n; i++) out[i] = status && i % 2 == 0 ? warn : seat;
}

}  // namespace tcgd
