#include "battery.h"

#include <cmath>

namespace tcgd {

namespace {

struct Point {
  int mv, percent;
};
constexpr Point kCurve[] = {{3300, 0},  {3610, 5},  {3690, 10}, {3730, 20}, {3770, 30}, {3800, 40},
                            {3840, 50}, {3870, 60}, {3950, 70}, {4020, 80}, {4110, 90}, {4200, 100}};
constexpr int kPoints = sizeof(kCurve) / sizeof(kCurve[0]);

// Shown in steps of 5: finer would claim more than a voltage can tell. It moves
// only once the estimate is 4 away, i.e. 1.5 past the midpoint between two steps.
constexpr int kStep = 5;
constexpr float kMoveAt = 4.0f;

int toStep(float percent) { return (int)std::lround(percent / kStep) * kStep; }

}  // namespace

float batteryPercent(float mv) {
  if (mv <= kCurve[0].mv) return 0;
  for (int i = 1; i < kPoints; i++) {
    const Point &a = kCurve[i - 1], &b = kCurve[i];
    if (mv < b.mv) return a.percent + (b.percent - a.percent) * (mv - a.mv) / (b.mv - a.mv);
  }
  return 100;
}

PowerSource BatteryMonitor::classify(int mv) const {
  if (mv < cfg_.minMv || mv > cfg_.maxMv) return PowerSource::Unknown;
  int limit = status_.source == PowerSource::External ? cfg_.externalOffMv : cfg_.externalOnMv;
  return mv >= limit ? PowerSource::External : PowerSource::Battery;
}

const BatteryStatus& BatteryMonitor::update(int mv, uint64_t nowMs) {
  PowerSource seen = classify(mv);
  if (seen != status_.source) {
    // Not averaged in: it belongs to the other source, or to none.
    if (started_ && ++strikes_ < cfg_.confirm) return status_;
    started_ = true;
    strikes_ = 0;
    status_.source = seen;
    smoothMv_ = (float)mv;  // start afresh: the old average was another voltage
    status_.percent = seen == PowerSource::Battery ? toStep(batteryPercent(smoothMv_)) : 0;
    lastMs_ = nowMs;
    return status_;
  }
  strikes_ = 0;
  if (seen == PowerSource::Battery) {
    float dt = (float)(nowMs - lastMs_);
    smoothMv_ += (mv - smoothMv_) * dt / (dt + cfg_.smoothMs);
    float p = batteryPercent(smoothMv_);
    if (std::fabs(p - status_.percent) >= kMoveAt) status_.percent = toStep(p);
  }
  lastMs_ = nowMs;
  return status_;
}

}  // namespace tcgd
