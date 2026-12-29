// The DRV2605L vibration driver on the touch controller's I2C bus. Call after
// Touch::begin() (which starts Wire) and only from the loop task, like Touch.
#pragma once
#include "feedback.h"

namespace tcgd {

class Haptics {
 public:
  // Looks for the chip once; without it play() does nothing.
  bool begin();
  // Starts an effect and returns; the chip plays it by itself.
  void play(HapticEffect e);

 private:
  bool write(uint8_t reg, uint8_t value);
  bool present_ = false;
  int failures_ = 0;
};

}  // namespace tcgd
