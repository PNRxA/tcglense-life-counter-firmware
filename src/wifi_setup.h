// Wi-Fi provisioning without an app: a WiFiManager captive portal on the
// life counter's own hotspot, with an extra field for the TCGLense server URL.
#pragma once
#include <WiFiManager.h>

#include <atomic>
#include <string>

#include "config.h"
#include "portal_policy.h"
#include "power_policy.h"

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
  // On demand; carried out by the next process().
  void openPortal() { policy_.requestOpen(); }
  void closePortal() { policy_.requestClose(); }
  // Not connected and working on it at full effort (an offline game doesn't
  // need the Wi-Fi). As of the last process().
  bool connecting() const { return !wasUp_ && !policy_.isOpen() && !offlineGame_; }
  // An offline game is on screen: see PortalPolicy::Input and StationRest.
  void setOfflineGame(bool open) { offlineGame_ = open; }
  // The portal is open and there is a saved Wi-Fi to go back to.
  bool canClosePortal() const { return canClose_; }
  void eraseWifi();      // forget the saved network (factory reset)
  std::string ssid() const;

 private:
  // Low transmit power while the setup hotspot is up, the driver's own maximum
  // otherwise. The radio must be started (WiFi.mode() has returned).
  void setPortalPower(bool low);
  void startPortal();
  // The station on, at whatever power the driver starts with; not connecting yet.
  void startStation();
  // Stop the station without forgetting its Wi-Fi: no more retries.
  void stopStation();
  bool readSaved();
  bool connected();
  WiFiManager wm_;
  WiFiManagerParameter* server_ = nullptr;
  std::string apSsid_, apPassword_;
  bool portalOpened_ = false;
  bool serverSubmitted_ = false;
  PortalPolicy policy_{{WIFI_RETRY_BEFORE_PORTAL_MS, WIFI_PORTAL_TIMEOUT_S * 1000ULL}};
  StationRest rest_{{WIFI_LOCAL_FIRST_TRY_MS, WIFI_LOCAL_REST_MS, WIFI_LOCAL_TRY_MS}};
  PortalPolicy::Save save_ = PortalPolicy::Save::None;  // what the form was just used for
  bool canClose_ = false;
  bool offlineGame_ = false;
  bool saved_ = false, wasUp_ = false;
  std::atomic<bool> lowPower_{false};
  int8_t fullPower_ = 0;  // 0.25 dBm, read from the driver before first lowering it
};

}  // namespace tcgd
