// What the battery indicator shows, from the voltage on the battery rail. Pure
// logic: src/battery_adc.* only measures, screens.cpp only draws.
//
// The board can't tell us whether USB is plugged in or the cell is charging, so
// external power is inferred: with USB in, the rail carries the charger's output
// (~4.44 V measured by others), which a single Li-ion cell never reaches. A low
// cell can hold the rail below that while it charges; that looks like running
// on battery.
#pragma once
#include <stdint.h>

namespace tcgd {

enum class PowerSource { Unknown, Battery, External };

struct BatteryStatus {
  PowerSource source = PowerSource::Unknown;
  int percent = 0;  // on battery only; otherwise the reading isn't the cell
  bool operator==(const BatteryStatus& o) const {
    return source == o.source && (source != PowerSource::Battery || percent == o.percent);
  }
  bool operator!=(const BatteryStatus& o) const { return !(*this == o); }
};

constexpr int kBatteryLow = 20;       // percent and below: amber
constexpr int kBatteryCritical = 10;  // ...and red

// Charge left in a lithium cell at `mv`, 0..100: a typical discharge curve, so
// an estimate - flat in the middle, and a cell under load reads low.
float batteryPercent(float mv);

class BatteryMonitor {
 public:
  struct Config {
    int minMv = 2800, maxMv = 5300;  // outside: no cell, or a pin that isn't connected
    int externalOnMv = 4300;         // at or above: external power (a full cell is 4.2 V)
    int externalOffMv = 4250;        // ...until it drops below this
    int confirm = 3;                 // readings in a row before the source changes
    uint32_t intervalMs = 10000;     // time between readings
    uint32_t confirmIntervalMs = 1000;  // ...while a change of source is being confirmed
    uint32_t smoothMs = 60000;       // time constant of the average (load sag)
  };
  BatteryMonitor() = default;
  explicit BatteryMonitor(const Config& c) : cfg_(c) {}

  // One reading of the rail. The first usable one counts at once.
  const BatteryStatus& update(int mv, uint64_t nowMs);
  const BatteryStatus& status() const { return status_; }
  // How long to wait before the next reading.
  uint32_t nextInMs() const { return strikes_ > 0 ? cfg_.confirmIntervalMs : cfg_.intervalMs; }

 private:
  PowerSource classify(int mv) const;
  Config cfg_;
  BatteryStatus status_;
  bool started_ = false;  // a usable reading has been seen
  int strikes_ = 0;       // readings in a row that disagree with status_.source
  float smoothMv_ = 0;
  uint64_t lastMs_ = 0;
};

}  // namespace tcgd
