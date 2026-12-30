#include "feedback.h"

#include "canvas.h"
#include "screens.h"

namespace tcgd {

int backlightLevel(ScreenPower power, int percent, int full, int dim) {
  if (power == ScreenPower::Off) return 0;
  int on = full * percent / 100;
  return power == ScreenPower::On ? on : std::min(dim, on / 2);
}

ScreenPower screenPower(uint64_t idleMs, int dimAfterSec, int offSec, bool keepAwake) {
  if (keepAwake) return ScreenPower::On;
  auto past = [&](int sec) { return sec > 0 && idleMs >= (uint64_t)sec * 1000; };
  return past(offSec) ? ScreenPower::Off : past(dimAfterSec) ? ScreenPower::Dim : ScreenPower::On;
}

void HapticLogic::onGesture(const Gesture& g, bool changed) {
  if (!changed || g.type == GestureType::None) return;
  want(isBack(g) ? HapticEffect::Back : HapticEffect::Tap);
}

HapticEffect HapticLogic::update(bool allowed, ScreenPower power, Screen screen, uint64_t nowMs) {
  bool playing = last_ == Screen::Game || (last_ >= Screen::VoiceListening && last_ <= Screen::VoiceMessage);
  if (seen_ && playing && screen == Screen::Finished) want(HapticEffect::GameOver);
  // Recording starts or stops, by a tap or by itself. (The first 150 ms are
  // left out of the recording: it doesn't hear the motor.)
  if (seen_ && (last_ == Screen::VoiceListening) != (screen == Screen::VoiceListening)) want(HapticEffect::Tap);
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
  bool online = app.everOnline() && app.wifi() != WifiState::Portal;  // or was, and is looking for it
  in.allowed = online || app.offlineOpen() || app.screen() == Screen::Settings;
  in.power = power;
  in.brightness = app.ledBrightness();
  if (app.offlineOpen()) {
    // No Wi-Fi is no trouble here: only the seat's colour and its flashes.
    if (app.screen() != Screen::OfflineGame) return in;
    const OfflineGame& g = app.offlineGame();
    in.inGame = true;
    in.seatColor = seatColors(g.selected()).selected;
    in.gameId = 0;  // no server game has it
    in.seatId = g.selected() + 1;
    in.life = g.life(g.selected());
    return in;
  }
  in.preview = app.editing(SettingsRow::LedBrightness);
  in.previewColor = seatColors(0).selected;  // no seat is selected in the settings
  // Being set up, no Wi-Fi is no trouble either.
  in.offline = online && app.wifi() != WifiState::Up;
  in.retrying = online && app.backingOff(nowMs);
  switch (app.voice().state()) {
    case VoiceState::Closed: break;
    case VoiceState::Listening: in.voice = RingInput::Voice::Listening; break;
    case VoiceState::Sent: in.voice = RingInput::Voice::Sent; break;
    default: in.voice = RingInput::Voice::Open; break;
  }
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

int RingLogic::lightUps(uint64_t nowMs) const {
  int n = 0;
  for (int i = 0; i < litCount_; i++) n += nowMs - lit_[i] <= 1000;
  return n;
}

void RingLogic::lightUp(uint64_t nowMs) {
  if (litCount_ == kMaxLightUps) {
    for (int i = 1; i < kMaxLightUps; i++) lit_[i - 1] = lit_[i];
    litCount_--;
  }
  lit_[litCount_++] = nowMs;
}

void RingLogic::step(uint64_t nowMs) {
  switch (phase_) {
    case Phase::Idle:
      break;
    case Phase::GapIn:
      if (nowMs - phaseAt_ < kGapMs || lightUps(nowMs) >= kMaxLightUps) break;
      phase_ = Phase::Color;
      phaseAt_ = nowMs;
      shown_ = want_;
      lightUp(nowMs);
      break;
    case Phase::Color:
      if (shown_ != want_) {  // the other direction: at once, if that isn't too many
        if (lightUps(nowMs) >= kMaxLightUps) break;
        shown_ = want_;
        phaseAt_ = nowMs;
        lightUp(nowMs);
      }
      // Going back to the seat lights up too. Do it only when that leaves room
      // for the next change to show at once.
      if (nowMs - changeAt_ >= kHoldMs && nowMs - phaseAt_ >= kHoldMs &&
          lightUps(nowMs + kGapMs) <= kMaxLightUps - 2) {
        phase_ = Phase::GapOut;
        phaseAt_ = nowMs;
      }
      break;
    case Phase::GapOut:
      if (nowMs - phaseAt_ < kGapMs) break;
      phase_ = Phase::Idle;
      lightUp(nowMs);
      break;
  }
}

void RingLogic::update(const RingInput& in, uint64_t nowMs, LedColor* out, int n) {
  for (int i = 0; i < n; i++) out[i] = LedColor();

  bool visible = in.allowed && in.power != ScreenPower::Off;
  bool same = in.inGame && tracking_ && gameId_ == in.gameId && seatId_ == in.seatId;
  if (!same || !visible) {
    // Another seat: its colour is the feedback. In the dark: nothing to catch
    // up on later.
    if (phase_ != Phase::Idle && visible) lightUp(nowMs);
    phase_ = Phase::Idle;
  } else if (in.life != life_) {
    want_ = in.life > life_ ? 1 : -1;
    changeAt_ = nowMs;
    if (phase_ == Phase::Idle) {
      phase_ = Phase::GapIn;
      phaseAt_ = nowMs;
    } else if (phase_ == Phase::GapOut) {
      phase_ = Phase::GapIn;  // already dark: the colour comes back after this gap
    }
  }
  tracking_ = in.inGame;
  gameId_ = in.gameId;
  seatId_ = in.seatId;
  life_ = in.life;
  if (!visible) return;

  step(nowMs);
  int level = ringLevel(in.brightness, in.power);
  if (phase_ != Phase::Idle) {
    LedColor c;
    if (phase_ == Phase::Color) c = ledColor(shown_ > 0 ? rgb565(0, 255, 0) : rgb565(255, 0, 0), level);
    for (int i = 0; i < n; i++) out[i] = c;
    return;
  }
  if (in.preview) {
    for (int i = 0; i < n; i++) out[i] = ledColor(in.previewColor, level);
    return;
  }
  if (in.voice != RingInput::Voice::None) {
    LedColor c = ledColor(in.voice == RingInput::Voice::Sent ? color::kOk : color::kAccent, level);
    for (int i = 0; i < n; i++)
      if (in.voice != RingInput::Voice::Open || i % 4 == 0) out[i] = c;
    return;
  }
  bool status = in.offline || in.retrying;
  LedColor seat = in.inGame ? ledColor(in.seatColor, level) : LedColor();
  LedColor warn = ledColor(in.offline ? rgb565(255, 0, 0) : rgb565(255, 150, 0), level);
  for (int i = 0; i < n; i++) out[i] = status && i % 2 == 0 ? warn : seat;
}

}  // namespace tcgd
