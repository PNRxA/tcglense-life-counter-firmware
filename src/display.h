// The ST77916 QSPI panel and its backlight. The UI is rendered into a
// full-frame RGB565 buffer in PSRAM (tcgd::Canvas) and pushed here whole.
#pragma once
#include <stdint.h>

namespace tcgd {

class Display {
 public:
  bool begin();
  // LCD_WIDTH x LCD_HEIGHT RGB565. While the panel sleeps the frame is only
  // remembered, so the buffer must stay valid; waking shows what it holds then.
  void push(uint16_t* frame);
  // 0..1023. 0 also puts the panel to sleep; raising it again wakes the panel
  // first, which blocks for 120-240 ms plus a push.
  void backlight(uint16_t level);
};

}  // namespace tcgd
