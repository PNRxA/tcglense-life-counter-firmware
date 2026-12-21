// The knob: two direction lines sampled every KNOB_SAMPLE_US by an esp_timer
// and decoded by tcgd::KnobDecoder (lib/tcgd_core/src/input.h).
#pragma once
#include <stdint.h>

namespace tcgd {

class Knob {
 public:
  bool begin();
  // Detents since the last call (+ = clockwise, after KNOB_INVERT).
  int take();
};

}  // namespace tcgd
