#include "touch.h"

#include <Arduino.h>
#include <Wire.h>

#include "board_pins.h"

namespace tcgd {

bool Touch::begin() {
  if (PIN_TP_RST >= 0) {
    pinMode(PIN_TP_RST, OUTPUT);
    digitalWrite(PIN_TP_RST, LOW);
    delay(10);
    digitalWrite(PIN_TP_RST, HIGH);
    delay(50);
  }
  return Wire.begin(PIN_TP_SDA, PIN_TP_SCL, 400000);
}

bool Touch::read(int& x, int& y) {
  // CST816S register map: 0x02 finger count, 0x03 XH (high nibble = event),
  // 0x04 XL, 0x05 YH, 0x06 YL.
  Wire.beginTransmission((uint8_t)TP_I2C_ADDR);
  Wire.write(0x02);
  if (Wire.endTransmission(false) != 0) {
    errors_++;
    return false;
  }
  if (Wire.requestFrom((uint8_t)TP_I2C_ADDR, (uint8_t)5) != 5) {
    errors_++;
    return false;
  }
  uint8_t n = Wire.read(), xh = Wire.read(), xl = Wire.read(), yh = Wire.read(), yl = Wire.read();
  if ((n & 0x0F) == 0) return false;
  x = ((xh & 0x0F) << 8) | xl;
  y = ((yh & 0x0F) << 8) | yl;
  return true;
}

}  // namespace tcgd
