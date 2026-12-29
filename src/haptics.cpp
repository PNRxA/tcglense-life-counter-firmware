#include "haptics.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_pins.h"

#ifndef TCGD_HAPTICS
#define TCGD_HAPTICS 1  // -DTCGD_HAPTICS=0: no vibration
#endif
#ifndef HAPTIC_I2C_ADDR
#define HAPTIC_I2C_ADDR 0  // the board has none
#endif

namespace tcgd {

namespace {

// DRV2605L registers (TI SLOS854D, section 8.6).
constexpr uint8_t kStatus = 0x00, kMode = 0x01, kLibrary = 0x03, kWaveSeq1 = 0x04, kWaveSeq2 = 0x05, kGo = 0x0C,
                  kFeedback = 0x1A;

// ROM library effects (datasheet table 12.1.2).
uint8_t romEffect(HapticEffect e) {
  switch (e) {
    case HapticEffect::Detent: return 24;    // Sharp Tick 1 - 100%
    case HapticEffect::Tap: return 26;       // Sharp Tick 3 - 60%
    case HapticEffect::Back: return 10;      // Double Click - 100%
    case HapticEffect::GameOver: return 14;  // Strong Buzz - 100%
    default: return 0;
  }
}

}  // namespace

bool Haptics::write(uint8_t reg, uint8_t value) {
  Wire.beginTransmission((uint8_t)HAPTIC_I2C_ADDR);
  Wire.write(reg);
  Wire.write(value);
  return Wire.endTransmission() == 0;
}

bool Haptics::begin() {
  if (!TCGD_HAPTICS || HAPTIC_I2C_ADDR == 0) return false;
  Wire.beginTransmission((uint8_t)HAPTIC_I2C_ADDR);
  Wire.write(kStatus);
  if (Wire.endTransmission(false) != 0 || Wire.requestFrom((uint8_t)HAPTIC_I2C_ADDR, (uint8_t)1) != 1) {
    log_w("no vibration driver at 0x%02x", HAPTIC_I2C_ADDR);
    return false;
  }
  uint8_t id = (uint8_t)Wire.read() >> 5;
  if (id != 3 && id != 7) {  // DRV2605 / DRV2605L: the ones with the effect library
    log_w("0x%02x is not a DRV2605 (device id %u)", HAPTIC_I2C_ADDR, id);
    return false;
  }
  // The motor is an LRA. Library 6 is the LRA one, made for closed-loop drive,
  // where the chip finds the motor's resonance itself (its frequency isn't
  // documented). 0xB6 = LRA + the reset values of the brake and loop gains.
  present_ = write(kMode, 0x00) &&  // out of standby, effects started by GO
             write(kGo, 0) && write(kFeedback, 0xB6) && write(kLibrary, 6) && write(kWaveSeq2, 0);
  log_i("vibration driver %s (device id %u)", present_ ? "ok" : "setup FAILED", id);
  return present_;
}

void Haptics::play(HapticEffect e) {
  uint8_t effect = romEffect(e);
  if (!present_ || effect == 0) return;
  // Three short writes, ~0.25 ms in all. GO = 0 stops what is still playing.
  if (write(kGo, 0) && write(kWaveSeq1, effect) && write(kGo, 1)) {
    failures_ = 0;
  } else if (++failures_ >= 3) {
    present_ = false;  // never let a dead chip hold up the touch bus
    log_w("vibration driver stopped answering - switched off");
  }
}

}  // namespace tcgd
