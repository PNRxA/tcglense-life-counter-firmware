#include "battery_adc.h"

#include <Arduino.h>

#include "board_pins.h"
#include "config.h"

namespace tcgd {

int readBatteryMv() {
#if PIN_BATTERY_ADC >= 0
  uint32_t sum = 0;
  for (int i = 0; i < BATTERY_SAMPLES; i++) sum += analogReadMilliVolts(PIN_BATTERY_ADC);  // factory-calibrated
  return (int)(sum * BATTERY_DIVIDER / BATTERY_SAMPLES);
#else
  return kNoBatterySense;
#endif
}

}  // namespace tcgd
