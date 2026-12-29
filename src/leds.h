// The WS2812 ring around the knob, driven by the core's RMT driver.
#pragma once
#include <stdint.h>

#include "feedback.h"

namespace tcgd {

class LedRing {
 public:
  // Switches every LED off: they keep their colour through a reset.
  bool begin();
  int count() const;     // 0 = no ring on this board
  bool enabled() const;  // there is one, it started and -DTCGD_LED_RING=0 isn't set
  // Sends the colours when they changed, and every 2 s so that a disturbed
  // transfer can't leave a wrong colour standing. Takes ~0.4 ms when it sends.
  void show(const LedColor* px, uint64_t nowMs);

 private:
  bool send(const LedColor* px);
  bool ready_ = false;
  LedColor last_[kMaxRingLeds];
  uint64_t sentMs_ = 0;
};

}  // namespace tcgd
