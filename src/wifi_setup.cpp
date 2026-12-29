#include "wifi_setup.h"

#include <WiFi.h>
#include <esp_wifi.h>

#include "config.h"
#include "url.h"

namespace tcgd {

void WifiSetup::setPortalPower(bool low) {
  if (low == lowPower_) return;
  if (low && fullPower_ == 0 && esp_wifi_get_max_tx_power(&fullPower_) != ESP_OK) {
    fullPower_ = 0;
    log_w("can't read the transmit power; leaving it alone");
    return;
  }
  lowPower_ = low;
  int8_t want = low ? (int8_t)WIFI_PORTAL_TX_POWER : fullPower_;
  esp_err_t err = esp_wifi_set_max_tx_power(want);
  if (err != ESP_OK) log_w("set transmit power %d: %s", want, esp_err_to_name(err));
  else log_i("transmit power %.2f dBm", want / 4.0f);
}

void WifiSetup::startPortal() {
  setPortalPower(true);  // before the hotspot's first beacon
  wm_.startConfigPortal(apSsid_.c_str(), apPassword_.c_str());
}

void WifiSetup::begin(const std::string& apSsid, const std::string& apPassword, const std::string& serverUrl) {
  apSsid_ = apSsid;
  apPassword_ = apPassword;
  // Starting the hotspot must not bring full power back (the driver doesn't
  // document whether it can), so set it again as soon as the hotspot is up.
  WiFi.onEvent([this](arduino_event_id_t, arduino_event_info_t) {
    if (lowPower_) esp_wifi_set_max_tx_power((int8_t)WIFI_PORTAL_TX_POWER);
  }, ARDUINO_EVENT_WIFI_AP_START);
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
  // Wi-Fi chosen in the portal: join it at full power (WiFiManager connects
  // ~2 s after this callback, still inside wm_.process()).
  wm_.setPreSaveConfigCallback([this]() {
    joinTried_ = true;
    setPortalPower(false);
  });
  wm_.setSaveParamsCallback([this]() { serverSubmitted_ = true; });

  if (!wm_.getWiFiIsSaved()) {
    // First boot: straight to the portal (non-blocking; process() serves it).
    // The hotspot transmits and listens without pause, which a battery may not
    // hold up at full power.
    setPortalPower(true);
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
    // The call that handles the form also joins the chosen Wi-Fi (and waits up
    // to setConnectTimeout()). Not connected: the hotspot stays up, quiet again.
    if (WiFi.status() != WL_CONNECTED && wm_.getConfigPortalActive()) {
      setPortalPower(true);
      if (joinTried_ && wm_.getWiFiIsSaved()) {
        // Treat it as a failing saved network from here: background retries
        // are at low power now, so after WIFI_PORTAL_TIMEOUT_S close the
        // portal and try again at full power.
        portalForFailingWifi_ = true;
        portalSince_ = millis();
      }
    }
    joinTried_ = false;
    if (portalForFailingWifi_ && WiFi.status() != WL_CONNECTED &&
        millis() - portalSince_ > (uint32_t)WIFI_PORTAL_TIMEOUT_S * 1000UL) {
      // Nobody came; go back to trying the saved network.
      wm_.stopConfigPortal();
      portalForFailingWifi_ = false;
      setPortalPower(false);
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
    startPortal();
  }
  if (!wm_.getConfigPortalActive()) setPortalPower(false);  // closed: connected, timed out or "exit"
  return up;
}

void WifiSetup::openPortal() {
  if (wm_.getConfigPortalActive()) return;
  portalForFailingWifi_ = false;
  startPortal();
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
