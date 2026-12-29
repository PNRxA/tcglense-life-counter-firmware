#include "leds.h"

#include <Arduino.h>

#include "board_pins.h"

#ifndef TCGD_LED_RING
#define TCGD_LED_RING 1  // -DTCGD_LED_RING=0: ring stays off
#endif
#ifndef PIN_LED_RING
#define PIN_LED_RING -1  // the board has none
#define LED_RING_COUNT 0
#endif

namespace tcgd {

namespace {
constexpr int kLeds = PIN_LED_RING >= 0 ? LED_RING_COUNT : 0;
static_assert(kLeds <= kMaxRingLeds, "raise kMaxRingLeds");
rmt_data_t g_symbols[kMaxRingLeds * 24];
}  // namespace

int LedRing::count() const { return kLeds; }
bool LedRing::enabled() const { return TCGD_LED_RING && ready_; }

bool LedRing::begin() {
  if (kLeds == 0) return false;
  // 100 ns ticks. All four transmit memory blocks: the fewer refills, the less
  // a late interrupt can disturb the timing.
  ready_ = rmtInit(PIN_LED_RING, RMT_TX_MODE, RMT_MEM_NUM_BLOCKS_4, 10000000);
  if (!ready_) {
    log_e("LED ring init failed");
    return false;
  }
  return send(last_);
}

void LedRing::show(const LedColor* px, uint64_t nowMs) {
  if (!enabled()) return;
  bool changed = false;
  for (int i = 0; i < kLeds; i++) changed |= !(px[i] == last_[i]);
  if (!changed && nowMs - sentMs_ < 2000) return;
  if (!send(px)) return;  // tried again on the next call
  for (int i = 0; i < kLeds; i++) last_[i] = px[i];
  sentMs_ = nowMs;
}

bool LedRing::send(const LedColor* px) {
  rmt_data_t* s = g_symbols;
  for (int i = 0; i < kLeds; i++) {
    uint32_t grb = ((uint32_t)px[i].g << 16) | ((uint32_t)px[i].r << 8) | px[i].b;
    for (int bit = 23; bit >= 0; bit--, s++) {
      bool one = (grb >> bit) & 1;
      s->level0 = 1;
      s->duration0 = one ? 8 : 4;  // 0.8 / 0.4 us, as the core's rgbLedWrite()
      s->level1 = 0;
      s->duration1 = one ? 4 : 8;
    }
  }
  return rmtWrite(PIN_LED_RING, g_symbols, kLeds * 24, 5);
}

}  // namespace tcgd
