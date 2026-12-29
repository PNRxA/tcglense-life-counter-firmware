#include "power.h"

#include <Arduino.h>
#include <WiFi.h>

namespace tcgd {

namespace {
// Both run from the PLL with the peripheral bus at 80 MHz, so the display, LEDs,
// touch, backlight and Wi-Fi don't notice. Below 80 that is no longer true.
constexpr uint32_t kFastMhz = 240, kSlowMhz = 80;
}  // namespace

void Power::update(const PowerPolicy::Input& in, uint64_t nowMs) {
  policy_.update(in, nowMs);
  if (policy_.fastCpu().due(nowMs)) {
    uint32_t mhz = policy_.fastCpu().want() ? kFastMhz : kSlowMhz;
    bool ok = setCpuFrequencyMhz(mhz);
    policy_.cpuDone(ok, nowMs);
    if (ok) log_i("CPU %u MHz", (unsigned)mhz);
  }
  if (policy_.longSleep().due(nowMs)) {
    // MAX_MODEM skips beacons: at the default listen interval the modem wakes
    // for every third one, about 0.3 s apart.
    bool longer = policy_.longSleep().want();
    bool ok = WiFi.setSleep(longer ? WIFI_PS_MAX_MODEM : WIFI_PS_MIN_MODEM);
    policy_.sleepDone(ok, nowMs);
    if (ok) log_i("Wi-Fi modem sleep: %s", longer ? "long" : "short");
  }
}

}  // namespace tcgd
