#include "portal_policy.h"

namespace tcgd {

PortalPolicy::Action PortalPolicy::open(Reason r, uint64_t nowMs) {
  reason_ = r;
  openedAt_ = nowMs;
  openRequested_ = false;
  Action a;
  a.open = true;
  return a;
}

bool PortalPolicy::shouldClose(const Input& in, uint64_t nowMs) {
  if (in.save == Save::Join && !in.up && in.saved) {
    // The new Wi-Fi is saved but didn't answer. Leave time to correct it, then
    // treat it like any failing one: the timeout retries it at full power.
    reason_ = Reason::FailingWifi;
    openedAt_ = nowMs;
  }
  if (in.save == Save::Rejected) openedAt_ = nowMs;  // time to correct it
  if (in.up) {
    // A portal the user asked for stays open on top of a working Wi-Fi until
    // the form is saved; any other one is only there for lack of Wi-Fi.
    if (reason_ != Reason::Requested || in.save == Save::Join || in.save == Save::ServerOnly) return true;
  }
  if (!in.saved) return false;  // nothing to go back to
  return closeRequested_ || in.save == Save::ServerOnly || nowMs - openedAt_ > cfg_.portalTimeoutMs;
}

PortalPolicy::Action PortalPolicy::update(const Input& in, uint64_t nowMs) {
  Action a;
  if (isOpen()) {
    bool closedItself = !in.active;  // "Exit", or joined
    a.close = !closedItself && shouldClose(in, nowMs);
    closeRequested_ = false;
    if (!closedItself && !a.close) return a;
    reason_ = Reason::Closed;
    disconnectedSince_ = nowMs;  // the saved Wi-Fi gets its full time again
    a.reconnect = !in.up && in.saved;
    if (in.up || in.saved) return a;
  }
  if (in.up || in.offlineGame) disconnectedSince_ = nowMs;
  if (openRequested_) return open(Reason::Requested, nowMs);
  if (in.up) return a;
  if (!in.saved) return open(Reason::NothingSaved, nowMs);  // the portal is the only way to set it up
  if (nowMs - disconnectedSince_ > cfg_.retryBeforePortalMs) return open(Reason::FailingWifi, nowMs);
  return a;
}

}  // namespace tcgd
