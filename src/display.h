// The ST77916 QSPI panel and its backlight. The UI is rendered into a
// full-frame RGB565 buffer in PSRAM (tcgd::Canvas) and pushed here whole.
#pragma once
#include <stdint.h>

namespace tcgd {

class Display {
 public:
  bool begin();
  void push(uint16_t* frame);       // LCD_WIDTH x LCD_HEIGHT RGB565
  void backlight(uint16_t level);   // 0..1023
};

}  // namespace tcgd
