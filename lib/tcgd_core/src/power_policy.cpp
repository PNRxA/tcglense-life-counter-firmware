#include "power_policy.h"

namespace tcgd {

void PowerPolicy::update(const Input& in, uint64_t nowMs) {
  if (in.wifiUp && !wasUp_) upSince_ = nowMs;
  wasUp_ = in.wifiUp;
  uint64_t idle = nowMs - in.lastInputMs;
  cpu_.want_ = idle < cfg_.boostMs || in.portal || (!in.wifiUp && in.connecting) ||
               (in.wifiUp && nowMs - upSince_ < cfg_.connectBoostMs);
  modem_.want_ = in.wifiUp && !in.portal && idle >= cfg_.wifiIdleAfterMs;
}

StationRest::Action StationRest::update(const Input& in, uint64_t nowMs) {
  if (!in.offlineGame || in.portal || !in.saved || in.up) {
    bool wasResting = resting();
    phase_ = Phase::Normal;
    // Opening the portal starts the radio itself, and closing it reconnects.
    return wasResting && !in.portal ? Action::Start : Action::None;
  }
  auto enter = [&](Phase p, Action a) {
    phase_ = p;
    since_ = nowMs;
    return a;
  };
  uint64_t spent = nowMs - since_;
  switch (phase_) {
    case Phase::Normal: return enter(Phase::FirstTry, Action::None);
    case Phase::FirstTry:
      if (spent >= cfg_.firstTryMs) return enter(Phase::Resting, Action::Stop);
      break;
    case Phase::Resting:
      if (spent >= cfg_.restMs) return enter(Phase::Retry, Action::Start);
      break;
    case Phase::Retry:
      if (spent >= cfg_.tryMs) return enter(Phase::Resting, Action::Stop);
      break;
  }
  return Action::None;
}

}  // namespace tcgd
