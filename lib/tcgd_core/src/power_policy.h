// When to save power, as pure logic: the CPU clock, the Wi-Fi modem's sleep,
// and pausing the search for a Wi-Fi that isn't there during a local game.
// src/power.* and src/wifi_setup.* carry the decisions out. Times are
// milliseconds.
#pragma once
#include <stdint.h>

namespace tcgd {

class PowerPolicy {
 public:
  struct Config {
    uint64_t boostMs = 3000;          // full clock this long after input
    uint64_t connectBoostMs = 10000;  // ...and after Wi-Fi came up (TLS handshakes follow)
    uint64_t wifiIdleAfterMs = 30000; // no input this long -> the modem sleeps longer
    uint64_t retryMs = 30000;         // a change that failed is tried again after this
  };
  struct Input {
    uint64_t lastInputMs = 0;  // touch or knob
    bool portal = false;       // the setup hotspot is open
    bool wifiUp = false;
    bool connecting = false;   // joining Wi-Fi is worth full speed (not during a local game)
  };
  // One thing to switch. The caller applies want() when it is due().
  class Setting {
   public:
    explicit Setting(bool initial) : want_(initial), applied_(initial) {}
    bool want() const { return want_; }
    bool due(uint64_t nowMs) const { return want_ != applied_ && nowMs >= retryAt_; }
    void done(bool ok, uint64_t nowMs, uint64_t retryMs) {
      if (ok) applied_ = want_;
      retryAt_ = ok ? 0 : nowMs + retryMs;
    }

   private:
    friend class PowerPolicy;
    bool want_, applied_;
    uint64_t retryAt_ = 0;
  };

  PowerPolicy() = default;
  explicit PowerPolicy(const Config& c) : cfg_(c) {}

  // Call every loop, then apply what is due and report how it went.
  void update(const Input& in, uint64_t nowMs);
  const Setting& fastCpu() const { return cpu_; }      // boots fast
  const Setting& longSleep() const { return modem_; }  // the modem; boots without
  void cpuDone(bool ok, uint64_t nowMs) { cpu_.done(ok, nowMs, cfg_.retryMs); }
  void sleepDone(bool ok, uint64_t nowMs) { modem_.done(ok, nowMs, cfg_.retryMs); }

 private:
  Config cfg_;
  Setting cpu_{true}, modem_{false};
  bool wasUp_ = false;
  uint64_t upSince_ = 0;
};

// During a local game without Wi-Fi the station is off most of the time: a
// first try, then rest, a short try, rest, ... Otherwise the radio would scan
// without pause for as long as the game is open.
class StationRest {
 public:
  struct Config {
    uint64_t firstTryMs = 60000;
    uint64_t restMs = 120000;
    uint64_t tryMs = 20000;
  };
  struct Input {
    bool offlineGame = false;  // a local game is on screen
    bool portal = false;       // the setup hotspot is open, which owns the radio
    bool saved = false;        // there is a Wi-Fi to look for
    bool up = false;
  };
  enum class Action { None, Stop, Start };  // the station

  StationRest() = default;
  explicit StationRest(const Config& c) : cfg_(c) {}

  // Call every loop and carry the action out.
  Action update(const Input& in, uint64_t nowMs);
  bool resting() const { return phase_ == Phase::Resting; }

 private:
  enum class Phase { Normal, FirstTry, Resting, Retry };
  Config cfg_;
  Phase phase_ = Phase::Normal;
  uint64_t since_ = 0;
};

}  // namespace tcgd
