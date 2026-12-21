#include "wifi_setup.h"

#include <WiFi.h>

#include "config.h"
#include "url.h"

namespace tcgd {

void WifiSetup::begin(const std::string& apSsid, const std::string& apPassword, const std::string& serverUrl) {
  apSsid_ = apSsid;
  apPassword_ = apPassword;
  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.persistent(true);

  server_ = new WiFiManagerParameter("server", "TCGLense server URL (https://..., or http:// on your LAN)",
                                     serverUrl.c_str(), (int)kMaxBaseUrlLen);
  wm_.addParameter(server_);
  wm_.setTitle("TCGLense life counter");
  wm_.setConfigPortalBlocking(false);
  wm_.setConnectTimeout(20);
  wm_.setWiFiAutoReconnect(true);
  // Only Wi-Fi + info + exit. Never the OTA "update" page or "erase": the
  // portal must not be a way to flash firmware or wipe the device.
  std::vector<const char*> menu = {"wifi", "info", "exit"};
  wm_.setMenu(menu);
  wm_.setShowInfoUpdate(false);
  wm_.setShowInfoErase(false);
  wm_.setAPCallback([this](WiFiManager*) {
    portalOpened_ = true;
    portalSince_ = millis();
  });
  wm_.setSaveParamsCallback([this]() { serverSubmitted_ = true; });

  if (!wm_.getWiFiIsSaved()) {
    // First boot: straight to the portal (non-blocking; process() serves it).
    wm_.autoConnect(apSsid_.c_str(), apPassword_.c_str());
  } else {
    // Saved network: just connect, keep retrying; the portal only opens if
    // it keeps failing (a router that boots slower than the counter must
    // not cost a trip to the setup screen).
    WiFi.begin();
    disconnectedSince_ = millis();
  }
}

bool WifiSetup::process() {
  if (wm_.getConfigPortalActive()) {
    wm_.process();
    if (portalForFailingWifi_ && WiFi.status() != WL_CONNECTED &&
        millis() - portalSince_ > (uint32_t)WIFI_PORTAL_TIMEOUT_S * 1000UL) {
      // Nobody came; go back to trying the saved network.
      wm_.stopConfigPortal();
      portalForFailingWifi_ = false;
      WiFi.mode(WIFI_STA);
      WiFi.begin();
      disconnectedSince_ = millis();
    }
  }
  bool up = WiFi.status() == WL_CONNECTED;
  if (up) {
    if (wm_.getConfigPortalActive()) {
      wm_.stopConfigPortal();
      portalForFailingWifi_ = false;
    }
    wasConnected_ = true;
    disconnectedSince_ = millis();
  } else if (!wm_.getConfigPortalActive() && wm_.getWiFiIsSaved() &&
             millis() - disconnectedSince_ > WIFI_RETRY_BEFORE_PORTAL_MS) {
    portalForFailingWifi_ = true;
    wm_.startConfigPortal(apSsid_.c_str(), apPassword_.c_str());
  }
  return up;
}

void WifiSetup::openPortal() {
  if (wm_.getConfigPortalActive()) return;
  portalForFailingWifi_ = false;
  wm_.startConfigPortal(apSsid_.c_str(), apPassword_.c_str());
}

bool WifiSetup::takePortalOpened() {
  bool v = portalOpened_;
  portalOpened_ = false;
  return v;
}

bool WifiSetup::takeSubmittedServer(std::string& out) {
  if (!serverSubmitted_ || server_ == nullptr) return false;
  serverSubmitted_ = false;
  out = server_->getValue();
  return true;
}

void WifiSetup::eraseWifi() { wm_.resetSettings(); }

std::string WifiSetup::ssid() const { return std::string(WiFi.SSID().c_str()); }

}  // namespace tcgd
