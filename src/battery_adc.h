// The battery rail's voltage, through the board's divider on an ADC pin.
#pragma once

namespace tcgd {

// Millivolts on the rail (the average of a few samples, under 2 ms).
int readBatteryMv();

}  // namespace tcgd
