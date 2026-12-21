#include "display.h"

#include <Arduino.h>
#include <Arduino_GFX_Library.h>

#include "board_pins.h"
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

void writeBacklight(uint16_t level) {
  uint16_t v = LCD_BL_ACTIVE_HIGH ? level : (uint16_t)(1023 - level);
#if ESP_ARDUINO_VERSION_MAJOR >= 3
  ledcWrite(PIN_LCD_BL, v);
#else
  ledcWrite(0, v);
#endif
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
  return true;
}

void Display::push(uint16_t* frame) {
  if (g_panel) g_panel->draw16bitRGBBitmap(0, 0, frame, LCD_WIDTH, LCD_HEIGHT);
}

void Display::backlight(uint16_t level) { writeBacklight(level > 1023 ? 1023 : level); }

}  // namespace tcgd
