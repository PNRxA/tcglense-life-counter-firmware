// When the Wi-Fi setup hotspot (the "portal") opens and closes, as pure logic.
// src/wifi_setup.* carries the decisions out with WiFiManager. Times are
// milliseconds.
#pragma once
#include <stdint.h>

namespace tcgd {

class PortalPolicy {
 public:
  struct Config {
    uint64_t retryBeforePortalMs = 180000;  // saved Wi-Fi failing this long -> open the portal
    uint64_t portalTimeoutMs = 300000;      // a portal closes after this, if there is Wi-Fi to go back to
  };
  // What the portal's form was used for since the last update.
  // Rejected: only a server URL, and an unusable one.
  enum class Save { None, Join, ServerOnly, Rejected };
  struct Input {
    bool active = false;  // the hotspot is up (WiFiManager closes it itself on "Exit" and after a join)
    bool up = false;      // Wi-Fi (station) is connected
    bool saved = false;   // there is a saved Wi-Fi to go back to
    Save save = Save::None;
    // An offline game is on screen: a failing Wi-Fi doesn't open the portal
    // over it, and gets its full time again afterwards.
    bool offlineGame = false;
  };
  struct Action {
    bool open = false;
    bool close = false;
    bool reconnect = false;  // the portal is gone: start connecting to the saved Wi-Fi
  };

  PortalPolicy() = default;
  explicit PortalPolicy(const Config& c) : cfg_(c) {}

  // At boot. Without a saved Wi-Fi the caller opens the portal right away.
  void begin(bool saved, uint64_t nowMs) {
    reason_ = saved ? Reason::Closed : Reason::NothingSaved;
    openedAt_ = disconnectedSince_ = nowMs;
  }
  // The user asked for the portal (Settings), or to leave it (on the device).
  void requestOpen() { openRequested_ = !isOpen(); }
  void requestClose() { closeRequested_ = isOpen(); }

  // Call every loop, after WiFiManager has run, and carry the action out.
  Action update(const Input& in, uint64_t nowMs);
  // The portal is (or, after an action, should be) open.
  bool isOpen() const { return reason_ != Reason::Closed; }

 private:
  enum class Reason { Closed, NothingSaved, FailingWifi, Requested };
  Action open(Reason r, uint64_t nowMs);
  bool shouldClose(const Input& in, uint64_t nowMs);
  Config cfg_;
  Reason reason_ = Reason::Closed;
  uint64_t openedAt_ = 0, disconnectedSince_ = 0;
  bool openRequested_ = false, closeRequested_ = false;
};

}  // namespace tcgd
