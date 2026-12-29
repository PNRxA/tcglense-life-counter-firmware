// Wi-Fi provisioning without an app: a WiFiManager captive portal on the
// life counter's own hotspot, with an extra field for the TCGLense server URL.
#pragma once
#include <WiFiManager.h>

#include <atomic>
#include <string>

namespace tcgd {

class WifiSetup {
 public:
  // apSsid/apPassword: the setup hotspot. serverUrl: prefill for the field.
  void begin(const std::string& apSsid, const std::string& apPassword, const std::string& serverUrl);
  // Call every loop. Returns true while Wi-Fi (STA) is connected.
  bool process();
  bool portalActive() { return wm_.getConfigPortalActive(); }
  // Opened since the last call (once per opening).
  bool takePortalOpened();
  // A server URL was submitted in the portal since the last call.
  bool takeSubmittedServer(std::string& out);
  bool hasSavedWifi() { return wm_.getWiFiIsSaved(); }
  void openPortal();     // e.g. after a reset, or on demand
  void eraseWifi();      // forget the saved network (factory reset)
  std::string ssid() const;

 private:
  // Low transmit power while the setup hotspot is up, the driver's own maximum
  // otherwise. The radio must be started (WiFi.mode() has returned).
  void setPortalPower(bool low);
  void startPortal();
  WiFiManager wm_;
  WiFiManagerParameter* server_ = nullptr;
  std::string apSsid_, apPassword_;
  bool portalOpened_ = false;
  bool serverSubmitted_ = false;
  bool portalForFailingWifi_ = false;
  bool joinTried_ = false;  // a Wi-Fi was submitted in the portal and is being joined
  uint32_t portalSince_ = 0;
  uint32_t disconnectedSince_ = 0;
  bool wasConnected_ = false;
  std::atomic<bool> lowPower_{false};
  int8_t fullPower_ = 0;  // 0.25 dBm, read from the driver before first lowering it
};

}  // namespace tcgd
