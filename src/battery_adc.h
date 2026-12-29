// The battery rail's voltage, through the board's divider on an ADC pin.
#pragma once

namespace tcgd {

constexpr int kNoBatterySense = -1;

// Millivolts on the rail (the average of a few samples, under 2 ms), or
// kNoBatterySense on a board without a known sense pin.
int readBatteryMv();

}  // namespace tcgd
