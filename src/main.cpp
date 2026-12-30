// TCGLense life counter firmware - the Arduino glue.
//
// Everything that decides anything (pairing, the game list, buffering and
// sending life changes, the long poll, the screens, the seat layout, knob and
// touch decoding) lives in lib/tcgd_core as pure, host-tested C++. This file
// wires it to Wi-Fi, two or three HTTPS connections, NVS, the panel, the touch
// controller and the knob.
//
// Tasks:
//   loop()     (core 1)  Wi-Fi portal, touch + knob -> App, App::tick, render + push
//   net-main   (core 0)  App's Main channel: pairing, list, start, reads, life writes
//   net-poll   (core 0)  App's Poll channel: the 25 s long poll, its own connection
//   voice      (core 0)  only while a voice print is open: records from the microphone,
//                        then App's Voice channel on a connection of its own (the
//                        assistant takes up to 45 s). Its 12 KB stack, ~45 KB of TLS
//                        and the 320 KB recording (PSRAM) are gone afterwards.
// Every App call happens under g_mu.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <esp_random.h>
#include <esp_system.h>
#include <esp_task_wdt.h>
#include <esp_timer.h>
#include <mbedtls/aes.h>

#include <atomic>
#include <mutex>

#include "app.h"
#include "battery.h"
#include "battery_adc.h"
#include "board_pins.h"
#include "canvas.h"
#include "config.h"
#include "display.h"
#include "feedback.h"
#include "haptics.h"
#include "https_transport.h"
#include "input.h"
#include "knob.h"
#include "leds.h"
#include "mic.h"
#include "power.h"
#include "screens.h"
#include "storage.h"
#include "touch.h"
#include "url.h"
#include "voice_audio.h"
#include "wifi_setup.h"

using namespace tcgd;

namespace {

struct EspRng : Rng {
  uint32_t next32() override { return esp_random(); }
};

uint64_t nowMs() { return (uint64_t)(esp_timer_get_time() / 1000); }

NvsStorage g_storage;
EspRng g_rng;
App* g_app = nullptr;
std::mutex g_mu;

WifiSetup g_wifi;
Display g_display;
Touch g_touch;
Knob g_knob;
Haptics g_haptics;
Power g_power;
HapticLogic g_hapticLogic;
LedRing g_leds;
RingLogic g_ringLogic;
GestureClassifier g_gestures;
BatteryMonitor g_battery;
TouchTransform g_touchMap;

uint16_t* g_frame = nullptr;
Canvas* g_canvas = nullptr;

std::string g_apSsid, g_apPassword;

void appLog(const std::string& s) { log_i("%s", s.c_str()); }

std::string randomPassword() {
  const char* alphabet = "abcdefghjkmnpqrstuvwxyz23456789";  // no l/1/o/0/i
  std::string pw;
  for (int i = 0; i < 10; i++) pw.push_back(alphabet[esp_random() % 31]);
  return pw;
}

std::string deviceSuffix() {
  uint8_t mac[6];
  WiFi.macAddress(mac);
  char buf[5];
  snprintf(buf, sizeof(buf), "%02X%02X", mac[4], mac[5]);
  return buf;
}

// ---- network tasks ---------------------------------------------------------------

struct NetTaskArgs {
  Channel channel;
  const char* name;
};

// The rule: a request only ever goes to the server it was made for. It
// carries that server, so a switch from the setup portal at any point
// can't pair a request or token with the other server's connection; the
// App drops the answer to a request from before the switch.
void useServer(HttpsTransport& transport, std::string& current, const std::string& server) {
  if (server == current) return;
  current = server;
  BaseUrl b = normalizeBaseUrl(server);
  transport.configure(b.ok ? b.url : std::string(), b.https);
}

void netTask(void* p) {
  NetTaskArgs* a = (NetTaskArgs*)p;
  HttpsTransport transport(a->name);
  std::string server;  // what `transport` is configured for
  esp_task_wdt_add(nullptr);
  for (;;) {
    esp_task_wdt_reset();
    HttpRequest req;
    uint32_t timeoutMs = 0;
    bool have;
    {
      std::lock_guard<std::mutex> l(g_mu);
      have = g_app->nextRequest(a->channel, nowMs(), req, timeoutMs);
    }
    useServer(transport, server, req.server);
    if (!have) {
      delay(20);
      continue;
    }
    HttpResponse resp = transport.send(req, timeoutMs);  // blocks; up to ~25 s for the poll
    {
      std::lock_guard<std::mutex> l(g_mu);
      g_app->onResponse(a->channel, resp, nowMs());
    }
  }
}

// ---- voice prints -------------------------------------------------------------------

// Constant, so that a build without voice prints leaves all of it out.
constexpr bool kCanRecord = TCGD_VOICE && PIN_MIC_CLK >= 0 && PIN_MIC_DATA >= 0;
std::atomic<bool> g_voiceRunning{false};  // the voice task exists
std::atomic<bool> g_voiceAbort{false};    // the voice request that is out was cancelled

// Records into `pcm` until the App has heard enough, and hands it over.
void record(uint32_t recording, int16_t* pcm) {
  Mic mic;
  std::string why;
  if (!mic.begin(why)) {
    log_e("%s", why.c_str());
    std::lock_guard<std::mutex> l(g_mu);
    g_app->onMicFailed(recording, why, nowMs());
    return;
  }
  VoiceRecorder r;
  r.begin(pcm, kVoiceMaxSamples);
  int16_t raw[256];  // 16 ms
  uint64_t reportAt = 0;
  for (;;) {
    esp_task_wdt_reset();
    size_t n = mic.read(raw, 256, 100);
    r.feed(raw, n);
    if (!r.full() && nowMs() < reportAt) continue;
    reportAt = nowMs() + 80;
    std::lock_guard<std::mutex> l(g_mu);
    if (r.count() > 0) g_app->onMicLevel(recording, r.ms(), r.level(), nowMs());
    if (g_app->voice().mic() != recording || r.full()) break;
  }
  mic.end();
  bool silent = r.silent();
  log_i("recorded %u ms, loudness %d", (unsigned)r.ms(), r.loudness());
  r.finish();
  std::lock_guard<std::mutex> l(g_mu);
  g_app->onMicClip(recording, pcm, r.count(), silent, nowMs());
}

void voiceWork() {
  auto freeRam = [] { return (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT); };
  std::unique_ptr<int16_t, void (*)(void*)> pcm(
      (int16_t*)heap_caps_malloc(kVoiceMaxSamples * sizeof(int16_t), MALLOC_CAP_SPIRAM), heap_caps_free);
  HttpsTransport transport("voice", &g_voiceAbort);
  std::string server;
  uint64_t usedAt = 0;  // the connection, 0 = closed
  for (;;) {
    esp_task_wdt_reset();
    HttpRequest req;
    uint32_t timeoutMs = 0, recording;
    bool have, busy;
    {
      std::lock_guard<std::mutex> l(g_mu);
      recording = g_app->voice().mic();
      if (recording != 0 && !pcm) {
        g_app->onMicFailed(recording, "not enough memory", nowMs());
        recording = 0;
      }
      have = recording == 0 && g_app->nextRequest(Channel::Voice, nowMs(), req, timeoutMs);
      if (have) g_voiceAbort = false;  // whatever it said was about the one before
      busy = g_app->voiceBusy();
    }
    if (recording != 0) {
      record(recording, pcm.get());
    } else if (have) {
      useServer(transport, server, req.server);
      HttpResponse resp = transport.send(req, timeoutMs);
      usedAt = nowMs();
      log_i("voice request done; internal RAM %u free", freeRam());
      std::lock_guard<std::mutex> l(g_mu);
      g_app->onResponse(Channel::Voice, resp, nowMs());
    } else if (!busy) {
      return;
    } else {
      // Not kept through a long look at the review: the server might have closed
      // it by then, and it holds internal RAM.
      if (usedAt != 0 && nowMs() - usedAt > VOICE_IDLE_CLOSE_MS) {
        transport.disconnect();
        usedAt = 0;
      }
      delay(20);
    }
  }
}

void voiceTask(void*) {
  esp_task_wdt_add(nullptr);
  voiceWork();  // everything it holds is freed when it returns
  esp_task_wdt_delete(nullptr);
  g_voiceRunning = false;
  vTaskDelete(nullptr);
}

// Every loop, with g_mu held.
void updateVoice(uint64_t now) {
  if (!kCanRecord) return;
  g_voiceAbort = g_app->voice().abortRequest();
  uint32_t recording = g_app->voice().mic();
  if (recording == 0 || g_voiceRunning) return;
  unsigned freeRam = (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
  log_i("voice print: internal RAM %u free, largest block %u", freeRam,
        (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT));
  g_voiceRunning = true;
  // Above the other network tasks: a TLS handshake there mustn't cost samples.
  if (freeRam < VOICE_MIN_FREE_INTERNAL ||
      xTaskCreatePinnedToCore(voiceTask, "voice", 12288, nullptr, 2, nullptr, 0) != pdPASS) {
    g_voiceRunning = false;
    log_e("voice print: not enough internal RAM");
    g_app->onMicFailed(recording, "not enough memory", now);
  }
}

// ---- boot ---------------------------------------------------------------------------

const char* resetReasonName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_POWERON: return "power on";
    case ESP_RST_SW: return "software restart";
    case ESP_RST_PANIC: return "crash";
    case ESP_RST_INT_WDT:
    case ESP_RST_TASK_WDT:
    case ESP_RST_WDT: return "watchdog";
    case ESP_RST_BROWNOUT: return "BROWNOUT (supply voltage too low)";
    case ESP_RST_USB: return "USB";
    default: return "other";
  }
}

// Something on the screen before the radio starts: on a battery there is no
// serial log, and a reset while Wi-Fi comes up would otherwise look like a
// dead device. Dim, so the backlight adds little to the radio's start-up load.
void bootScreen(bool brownout) {
  if (g_frame == nullptr) return;
  g_canvas->fill(color::kBg);
  g_canvas->drawText(LCD_WIDTH / 2, 150, "TCGLense", 4, color::kAccent);
  if (brownout) {
    g_canvas->drawText(LCD_WIDTH / 2, 200, "Restarted: low voltage", 2, color::kWarn);
    g_canvas->drawText(LCD_WIDTH / 2, 230, "Charge it or plug in USB-C", 1, color::kText);
  } else {
    g_canvas->drawText(LCD_WIDTH / 2, 200, "Starting...", 2, color::kDim);
  }
  g_canvas->drawText(LCD_WIDTH / 2, 336, fitText("v" TCGD_FIRMWARE_VERSION, 100, 1), 1, color::kDim);
  g_display.push(g_frame);
  g_display.backlight(BACKLIGHT_DIM);
  if (brownout) delay(BROWNOUT_NOTICE_MS);
}

// ---- UI loop helpers --------------------------------------------------------------------

uint64_t g_lastInputMs = 0;
uint32_t g_renderedRev = 0;
uint64_t g_lastRenderMs = 0;
ScreenPower g_screenPower = ScreenPower::Dim;  // as the boot screen leaves it
int g_backlight = -1;
bool g_touchDown = false;

// `idleMs`: since the last input. Takes g_mu; call every loop, as the settings
// can change at any time.
void updateBacklight(uint64_t idleMs) {
  int percent;
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_screenPower = screenPower(idleMs, g_app->dimAfter(), g_app->screenOff(), g_app->keepAwake());
    percent = g_app->screenBrightness();
  }
  int level = backlightLevel(g_screenPower, percent, BACKLIGHT_MAX, BACKLIGHT_DIM);
  if (level != g_backlight) {
    g_backlight = level;
    g_display.backlight((uint16_t)level);
  }
}

void pollInputs(uint64_t now) {
  int rx = 0, ry = 0, x = 0, y = 0;
  bool down = g_touch.read(rx, ry);
  if (down) mapTouch(g_touchMap, rx, ry, x, y);
  Gesture g = g_gestures.update(down, x, y, now);
  int steps = g_knob.take();
  if (down || steps != 0) {
    g_lastInputMs = now;
    // The first touch or detent after dimming only wakes the screen.
    if (g_screenPower != ScreenPower::On) {
      updateBacklight(0);
      g_touchDown = down;
      return;
    }
  }
  bool swallow = g_touchDown;  // the touch that woke the screen does nothing else
  if (g_touchDown && !g_gestures.down()) g_touchDown = false;
  std::lock_guard<std::mutex> l(g_mu);
  now = nowMs();  // the other tasks may have moved the App on since the loop began
  if (g.type != GestureType::None && !swallow) {
    log_i("gesture %s at %d,%d", gestureName(g.type), g.x, g.y);
    uint32_t rev = g_app->revision();
    g_app->onGesture(g, now);
    g_hapticLogic.onGesture(g, g_app->revision() != rev);
  }
  if (steps != 0) {
    uint32_t rev = g_app->revision();
    g_app->onKnob(steps, now);
    g_hapticLogic.onKnob(g_app->revision() != rev);
  }
}

uint64_t g_batteryDueMs = 0;
uint64_t g_batteryLogMs = 0;

void logBattery(int mv, const BatteryStatus& s) {
  if (s.source == PowerSource::Battery) log_i("battery %d mV, %d%%", mv, s.percent);
  else if (s.source == PowerSource::External) log_i("battery rail %d mV: external power", mv);
  else log_w("battery reading %d mV is implausible: no indicator", mv);
}

// Reads the battery when it is due. The first call always does.
void pollBattery(uint64_t now) {
  if (PIN_BATTERY_ADC < 0 || now < g_batteryDueMs) return;
  bool first = g_batteryDueMs == 0;
  int mv = readBatteryMv();
  BatteryStatus before = g_battery.status();
  const BatteryStatus& s = g_battery.update(mv, now);
  g_batteryDueMs = now + g_battery.nextInMs();
  if (first || s != before || now - g_batteryLogMs >= BATTERY_LOG_MS) {
    logBattery(mv, s);
    g_batteryLogMs = now;
  }
  std::lock_guard<std::mutex> l(g_mu);
  g_app->setBattery(s);
}

// The motor and the LED ring. ringInput() says when both stay off: until the
// device has been online once and while the setup hotspot is open, except in an
// offline game and the settings.
void feedback(uint64_t now) {
  HapticEffect effect;
  RingInput in;
  {
    std::lock_guard<std::mutex> l(g_mu);
    in = ringInput(*g_app, g_screenPower, now);
    effect = g_hapticLogic.update(in.allowed, g_screenPower, g_app->screen(), now);
  }
  g_haptics.play(effect);
  LedColor px[kMaxRingLeds];
  g_ringLogic.update(in, now, px, g_leds.count());
  g_leds.show(px, now);
}

}  // namespace

void setup() {
  Serial.begin(115200);
  log_i("TCGLense life counter %s on %s", TCGD_FIRMWARE_VERSION, BOARD_NAME);
  esp_reset_reason_t reset = esp_reset_reason();
  log_i("reset reason %d: %s", (int)reset, resetReasonName(reset));
  if (PIN_AMP_ENABLE >= 0) {
    pinMode(PIN_AMP_ENABLE, OUTPUT);  // no audio: keep the speaker amplifier off
    digitalWrite(PIN_AMP_ENABLE, LOW);
  }

  // The frame buffer goes to PSRAM (8 MB octal on the Guition board).
  g_frame = (uint16_t*)heap_caps_malloc(LCD_WIDTH * LCD_HEIGHT * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (g_frame == nullptr) g_frame = (uint16_t*)malloc(LCD_WIDTH * LCD_HEIGHT * 2);
  log_i("frame buffer %s; PSRAM %u free; heap %u free", g_frame ? "ok" : "FAILED", (unsigned)ESP.getFreePsram(),
        (unsigned)ESP.getFreeHeap());
  g_canvas = new Canvas(LCD_WIDTH, LCD_HEIGHT, g_frame);

  g_leds.begin();  // off: the LEDs keep their colour through a reset
  if (!g_display.begin()) log_e("display init failed");
  bootScreen(reset == ESP_RST_BROWNOUT);
  if (!g_touch.begin()) log_e("touch I2C init failed");
  g_haptics.begin();  // on the touch bus
  if (!g_knob.begin()) log_e("knob timer failed");
  g_touchMap.swapXY = TP_SWAP_XY;
  g_touchMap.invertX = TP_INVERT_X;
  g_touchMap.invertY = TP_INVERT_Y;
  g_touchMap.width = LCD_WIDTH;
  g_touchMap.height = LCD_HEIGHT;

  StoredSettings s;
  g_storage.load(s, g_apPassword);
  BaseUrl b = normalizeBaseUrl(s.server);
  if (!b.ok) b = normalizeBaseUrl(TCGD_DEFAULT_SERVER);
  s.server = b.url;
  if (!b.https) log_w("server %s is plain http:// - only for a trusted LAN / development", b.url.c_str());
  if (g_apPassword.size() < 8) {
    g_apPassword = randomPassword();
    g_storage.saveApPassword(g_apPassword);
  }
  g_apSsid = "TCGLense-Life-" + deviceSuffix();

  AppConfig cfg;
  cfg.model = BOARD_MODEL;
  cfg.firmware = TCGD_FIRMWARE_VERSION;
  cfg.ledRing = g_leds.enabled();
  cfg.mic = kCanRecord && Mic::present();
  g_app = new App(cfg, g_storage, g_rng, appLog);
  g_app->begin(s, nowMs());
  g_app->setPortalInfo(g_apSsid, g_apPassword, "192.168.4.1");
  BatteryMonitor::Config battery;
  battery.intervalMs = BATTERY_READ_MS;
  g_battery = BatteryMonitor(battery);
  pollBattery(nowMs());  // before the radio starts pulling the voltage down
  log_i("setup hotspot %s / %s; server %s; %s", g_apSsid.c_str(), g_apPassword.c_str(), s.server.c_str(),
        g_app->paired() ? "paired" : "unpaired");

  // ESP-IDF 5.5's esp_aes_init() allocates the AES DMA interrupt lazily
  // without a lock: it checks op_complete_sem == NULL, calls esp_intr_alloc()
  // for an exclusive interrupt, and only sets op_complete_sem afterwards.
  // Spawning net-main and net-poll together (each constructing a
  // WiFiClientSecure -> mbedtls_ctr_drbg_init() -> esp_aes_init()), or racing
  // with Wi-Fi WPA2, lets two tasks enter esp_aes_intr_alloc() at once; the
  // second gets ESP_ERR_NOT_FOUND ("No free interrupt inputs for AES
  // interrupt") and calls abort(). Initialise AES once here before Wi-Fi or
  // the network tasks start.
  {
    mbedtls_aes_context aes;
    mbedtls_aes_init(&aes);
    mbedtls_aes_free(&aes);
  }

  g_wifi.begin(g_apSsid, g_apPassword, s.server);

#if ESP_ARDUINO_VERSION_MAJOR >= 3
  esp_task_wdt_config_t wdt = {};
  wdt.timeout_ms = WATCHDOG_TIMEOUT_S * 1000;
  wdt.idle_core_mask = 0;  // only the tasks that add themselves (the network tasks)
  wdt.trigger_panic = true;
  if (esp_task_wdt_reconfigure(&wdt) != ESP_OK) esp_task_wdt_init(&wdt);  // not initialised by the core
#else
  esp_task_wdt_init(WATCHDOG_TIMEOUT_S, true);
#endif
  static NetTaskArgs mainArgs{Channel::Main, "main"};
  static NetTaskArgs pollArgs{Channel::Poll, "poll"};
  // TLS handshakes need a deep stack.
  xTaskCreatePinnedToCore(netTask, "net-main", 12288, &mainArgs, 1, nullptr, 0);
  xTaskCreatePinnedToCore(netTask, "net-poll", 12288, &pollArgs, 1, nullptr, 0);
  g_lastInputMs = nowMs();
  updateBacklight(0);
}

void loop() {
  // Wi-Fi + the setup portal. Joining from the portal blocks for seconds: read
  // the clock after it, or messages would have run out before they are drawn.
  bool up = g_wifi.process();
  uint64_t now = nowMs();
  std::string submitted;
  bool gotServer = g_wifi.takeSubmittedServer(submitted);
  g_wifi.takePortalOpened();
  {
    std::lock_guard<std::mutex> l(g_mu);
    g_app->setWifi(g_wifi.portalActive() ? WifiState::Portal : (up ? WifiState::Up : WifiState::Connecting), now);
    g_app->setPortalClosable(g_wifi.canClosePortal());
    if (gotServer) {
      BaseUrl b = normalizeBaseUrl(submitted);
      if (b.ok) {
        g_storage.saveServer(b.url);
        g_app->setServer(b.url, now);
        log_i("server set to %s", b.url.c_str());
      } else {
        log_w("server URL rejected: %s", b.error.c_str());
        g_app->serverRejected(b.error, now);
      }
    }
    g_wifi.setOfflineGame(g_app->offlineOpen());
    if (g_app->takePortalRequest()) g_wifi.openPortal();
    if (g_app->takePortalCloseRequest()) g_wifi.closePortal();
  }

  pollInputs(now);
  pollBattery(now);
  // A voice print keeps the clock up and the modem awake, touched or not.
  bool voiceBusy;
  {
    std::lock_guard<std::mutex> l(g_mu);
    updateVoice(nowMs());
    voiceBusy = g_app->voiceBusy();
  }
  g_power.update({voiceBusy ? now : g_lastInputMs, g_wifi.portalActive(), up, g_wifi.connecting()}, now);

  // Render when anything visible changed (and at least once a second).
  bool render;
  {
    std::lock_guard<std::mutex> l(g_mu);
    now = nowMs();  // likewise
    g_app->tick(now);
    render = g_app->revision() != g_renderedRev || now - g_lastRenderMs >= 1000;
    if (render) {
      renderApp(*g_app, now, *g_canvas);
      g_renderedRev = g_app->revision();
      g_lastRenderMs = now;
    }
  }
  if (render) g_display.push(g_frame);

  // Dim, then switch the backlight off, after a while without input.
  updateBacklight(now - g_lastInputMs);
  feedback(now);
  delay(10);
}
