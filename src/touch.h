// CST816 capacitive touch over I2C, polled (no interrupt): one finger, raw
// controller coordinates (board_pins.h's TP_* flags map them to the screen).
#pragma once
#include <stdint.h>

namespace tcgd {

class Touch {
 public:
  bool begin();
  // True while a finger is down; x/y in controller coordinates. A NAK (the
  // chip dozes when idle) reads as "not touching".
  bool read(int& x, int& y);
  uint32_t errors() const { return errors_; }

 private:
  uint32_t errors_ = 0;
};

}  // namespace tcgd
