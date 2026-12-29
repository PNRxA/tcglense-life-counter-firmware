// Saving power while nothing happens: the CPU clock and the Wi-Fi modem's
// sleep. What and when is decided by tcgd::PowerPolicy.
#pragma once
#include "config.h"
#include "power_policy.h"

namespace tcgd {

class Power {
 public:
  // Call every loop, from the UI task only.
  void update(const PowerPolicy::Input& in, uint64_t nowMs);

 private:
  PowerPolicy policy_{{CPU_BOOST_MS, CPU_CONNECT_BOOST_MS, WIFI_IDLE_AFTER_MS, POWER_RETRY_MS}};
};

}  // namespace tcgd
