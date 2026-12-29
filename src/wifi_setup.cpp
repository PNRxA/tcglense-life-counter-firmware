#include "wifi_setup.h"

#include <WiFi.h>
#include <esp_timer.h>
#include <esp_wifi.h>

#include "config.h"
#include "url.h"

namespace tcgd {

namespace {
uint64_t nowMs() { return (uint64_t)(esp_timer_get_time() / 1000); }
}  // namespace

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
  });
  // The form was saved. With a Wi-Fi (or a new password for the saved one):
  // join it at full power - WiFiManager connects ~2 s after this callback,
  // still inside wm_.process(). Otherwise only the server URL was changed.
  wm_.setPreSaveConfigCallback([this]() {
    bool join = wm_.server->arg("s") != "" || (wm_.server->arg("p") != "" && wm_.getWiFiIsSaved());
    save_ = join ? PortalPolicy::Save::Join : PortalPolicy::Save::ServerOnly;
    if (join) setPortalPower(false);
  });
  wm_.setSaveParamsCallback([this]() { serverSubmitted_ = true; });

  bool saved = wm_.getWiFiIsSaved();
  policy_.begin(saved, nowMs());
  if (!saved) {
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
  }
}

bool WifiSetup::process() {
  if (wm_.getConfigPortalActive()) wm_.process();
  // The call that handles the form also joins the chosen Wi-Fi (and waits up
  // to setConnectTimeout()), so the outcome is known here.
  PortalPolicy::Input in;
  in.active = wm_.getConfigPortalActive();
  in.up = WiFi.status() == WL_CONNECTED;
  in.saved = in.up || wm_.getWiFiIsSaved();
  in.save = save_;
  save_ = PortalPolicy::Save::None;
  PortalPolicy::Action a = policy_.update(in, nowMs());
  if (a.close) wm_.stopConfigPortal();
  if (a.open) startPortal();
  setPortalPower(policy_.isOpen());  // full again once closed; low again after a failed join
  if (a.reconnect) {
    WiFi.mode(WIFI_STA);
    WiFi.begin();
  }
  canClose_ = policy_.isOpen() && in.saved;
  return WiFi.status() == WL_CONNECTED;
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
