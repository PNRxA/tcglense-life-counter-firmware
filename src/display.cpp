#include "display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>

#include "board_pins.h"
#include "config.h"
#include "st77916_init.h"

namespace tcgd {

namespace {

// Subclass instead of the init-table constructor arguments, so the vendor
// table is sent exactly as transcribed (Arduino_GFX's built-in ST77916 table
// is a different panel's) - and so this compiles on every GFX release that
// has Arduino_ST77916.
class BoardST77916 : public Arduino_ST77916 {
 public:
  BoardST77916(Arduino_DataBus* b, int8_t rst) : Arduino_ST77916(b, rst, LCD_ROTATION, true, LCD_WIDTH, LCD_HEIGHT) {}

 protected:
  void tftInit() override {
    pinMode(_rst, OUTPUT);
    digitalWrite(_rst, HIGH);
    delay(10);
    digitalWrite(_rst, LOW);
    delay(120);
    digitalWrite(_rst, HIGH);
    delay(120);
    _bus->batchOperation(jc3636k718_init_operations, sizeof(jc3636k718_init_operations));
  }
};

Arduino_DataBus* g_bus = nullptr;
Arduino_GFX* g_panel = nullptr;
bool g_ready = false;
uint16_t* g_lastFrame = nullptr;
bool g_asleep = false;
uint32_t g_sleptAtMs = 0;

void writeBacklight(uint16_t level) {
  uint16_t v = LCD_BL_ACTIVE_HIGH ? level : (uint16_t)(1023 - level);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_LCD_BL, v);
#else
  ledcWrite(0, v);
#endif
}

void draw(uint16_t* frame) { g_panel->draw16bitRGBBitmap(0, 0, frame, LCD_WIDTH, LCD_HEIGHT); }

// The controller wants 120 ms between SLPIN and SLPOUT, in either order, and
// 120 ms after SLPOUT before DISPON. Waking waits for both, so going to sleep
// never has to: the last SLPOUT (or the init table's) is always long enough ago.
constexpr uint32_t kSleepSettleMs = 120;

void sleepPanel() {
  g_bus->sendCommand(ST77916_DISPOFF);
  g_bus->sendCommand(ST77916_SLPIN);
  g_sleptAtMs = millis();
  g_asleep = true;
}

void wakePanel() {
  uint32_t slept = millis() - g_sleptAtMs;
  if (slept <= kSleepSettleMs) delay(kSleepSettleMs + 1 - slept);
  g_bus->sendCommand(ST77916_SLPOUT);
  delay(kSleepSettleMs + 1);  // + 1: a delay can be up to a tick short
  g_bus->sendCommand(ST77916_DISPON);
  g_asleep = false;
  if (g_lastFrame) draw(g_lastFrame);
}

}  // namespace

bool Display::begin() {
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcAttach(PIN_LCD_BL, 20000, 10);
#else
  ledcSetup(0, 20000, 10);
  ledcAttachPin(PIN_LCD_BL, 0);
#endif
  writeBacklight(0);
  g_bus = new Arduino_ESP32QSPI(PIN_LCD_CS, PIN_LCD_SCK, PIN_LCD_D0, PIN_LCD_D1, PIN_LCD_D2, PIN_LCD_D3);
  g_panel = new BoardST77916(g_bus, PIN_LCD_RST);
  if (!g_panel->begin(LCD_SPI_HZ)) {
    log_e("display begin failed");
    return false;
  }
  g_panel->fillScreen(0x0000);
  g_ready = true;
  return true;
}

void Display::push(uint16_t* frame) {
  g_lastFrame = frame;
  if (g_ready && !g_asleep) draw(frame);
}

void Display::backlight(uint16_t level) {
  if (level > 0 && g_asleep) wakePanel();  // still dark
  writeBacklight(level > 1023 ? 1023 : level);
  if (TCGD_PANEL_SLEEP && level == 0 && g_ready && !g_asleep) sleepPanel();
}

}  // namespace tcgd
