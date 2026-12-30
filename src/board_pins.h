// THE board pin map - the only place GPIO numbers live. Pick a board with a
// build flag (platformio.ini does): -DBOARD_JC3636K718C or -DBOARD_WS_KNOB_18.
//
// Nothing here has been checked on a real board by this project. Sources and
// confidence for every line are in docs/hardware.md; the short tags
// below are the ones used there.
#pragma once

#if defined(BOARD_JC3636K718C)
// ---- Guition JC3636K718C ------------------------------------------------------
#define BOARD_NAME "Guition JC3636K718C"
#define BOARD_MODEL "jc3636k718c"  // reported to the server at /pair

// Display: ST77916, 360x360 round, QSPI. High confidence (EH, ML schematic, XZ, LM, VR).
#define PIN_LCD_CS 12
#define PIN_LCD_SCK 11
#define PIN_LCD_D0 13
#define PIN_LCD_D1 14
#define PIN_LCD_D2 15
#define PIN_LCD_D3 16
#define PIN_LCD_RST 17
#define PIN_LCD_BL 21          // backlight, active HIGH (low-side FET, pulled down = off at reset)
#define LCD_BL_ACTIVE_HIGH 1
#define LCD_ROTATION 0         // ML (hardware-checked): no mirroring with the vendor table
#define LCD_SPI_HZ 40000000    // vendor 50 MHz, ESPHome 80 MHz; 40 MHz for a never-tested build

// Touch: CST816 on I2C. High confidence for pins, medium-high for the address.
#define PIN_TP_SDA 9
#define PIN_TP_SCL 10
#define PIN_TP_INT 7           // not used: polled (the chip may NAK while idle; that reads as "no touch")
#define PIN_TP_RST 8
#define TP_I2C_ADDR 0x15
#define TP_SWAP_XY 0           // ML: touch matches rotation 0 without mirroring (unverified here)
#define TP_INVERT_X 0
#define TP_INVERT_Y 0

// Knob: NOT quadrature, no push switch. Two lines, each pulled LOW for one
// pulse per detent, external 10k pull-ups. ESPHome/ML/VR: GPIO1 = clockwise,
// GPIO2 = counter-clockwise; the vendor's own knob.c swaps them, so the sense
// is a flag (KNOB_INVERT) to flip on the first power-on.
#define PIN_KNOB_CW 1
#define PIN_KNOB_CCW 2
#define KNOB_INVERT 0

// LED ring: WS2812, colour order GRB, supplied from the battery rail. GPIO0 is
// also the BOOT strap/button: read at reset only, so driving it later is fine.
// ML's schematic shows 12 LEDs, EH and LM drive 13; one too many is harmless.
#define PIN_LED_RING 0
#define LED_RING_COUNT 13

// Vibration: DRV2605L + LRA motor on the touch I2C bus (ML: answered on hardware).
#define HAPTIC_I2C_ADDR 0x5A

// Battery voltage: rail -> 10k/10k divider -> GPIO6 (ADC1, so it works with Wi-Fi
// on). LJ measured ~4.44 V with USB in (the charger's output) and ~4.08 V on
// battery. No USB-present or charger-status pin exists.
#define PIN_BATTERY_ADC 6
#define BATTERY_DIVIDER 2.0f   // rail / pin voltage: adjust if a multimeter disagrees

// Microphone: MSM261D4030H1CPM, PDM, for voice prints. The ESP32-S3 gives the
// clock on GPIO5 and reads the data on GPIO4 (EH, ML's schematic, and VR, whose
// firmware reads speech from it on this board). Its L/R pin is tied
// to GND = the left slot (ML schematic; VR reads left too). It has no power switch:
// without a clock it sleeps, and the clock only runs while listening.
#define PIN_MIC_CLK 5
#define PIN_MIC_DATA 4
#define MIC_SLOT_LEFT 1

// Present on the board, deliberately unused by this firmware: I2S DAC 3/45/42,
// amp enable 46, microSD.
#define PIN_AMP_ENABLE 46      // driven LOW at boot: speaker amp off

#elif defined(BOARD_WS_KNOB_18)
// ---- Waveshare ESP32-S3-Knob-Touch-LCD-1.8 (near-twin, DIFFERENT pins) -----------
// Waveshare's wiki prints no GPIO numbers. These come from two community
// projects (VR "Taiji" profile, IngoDuesentrieb hardware explorer). Medium
// confidence at best; the knob may even be quadrature on this board.
#define BOARD_NAME "Waveshare ESP32-S3-Knob-Touch-LCD-1.8"
#define BOARD_MODEL "ws-knob-1.8"

#define PIN_LCD_CS 14
#define PIN_LCD_SCK 13
#define PIN_LCD_D0 15
#define PIN_LCD_D1 16
#define PIN_LCD_D2 17
#define PIN_LCD_D3 18
#define PIN_LCD_RST 21
#define PIN_LCD_BL 47
#define LCD_BL_ACTIVE_HIGH 1   // assumed
#define LCD_ROTATION 2         // VR's Taiji profile
#define LCD_SPI_HZ 40000000

#define PIN_TP_SDA 11
#define PIN_TP_SCL 12
#define PIN_TP_INT -1          // unknown: polled
#define PIN_TP_RST 10
#define TP_I2C_ADDR 0x15
#define TP_SWAP_XY 0
#define TP_INVERT_X 1          // rotation 2 = 180 degrees: assume touch needs both flipped
#define TP_INVERT_Y 1

#define PIN_KNOB_CW 8          // VR: clockwise = 8, counter-clockwise = 7
#define PIN_KNOB_CCW 7
#define KNOB_INVERT 0

// Vibration: the same chip on the touch bus (hardware explorer: tested, LRA).
// No LED ring in any source; GPIO0 is the audio DAC's enable here, not LEDs.
#define HAPTIC_I2C_ADDR 0x5A

// Battery sense is GPIO1 in the sources, but they disagree on the divider (x2 or
// x3), and a wrong level is worse than none: -1 = no indicator.
#define PIN_BATTERY_ADC -1

#define PIN_AMP_ENABLE -1      // the speaker belongs to the second MCU (ESP32-U4WDH) on this board

// Two sources put a PDM microphone on this ESP32-S3 at CLK 45 / DATA 46 (hardware
// explorer: reads samples; VR has the pins but leaves it switched off). Nobody has
// confirmed usable speech and both are strapping pins, so it stays unused: -1 =
// no microphone, no voice prints.
#define PIN_MIC_CLK -1
#define PIN_MIC_DATA -1
#define MIC_SLOT_LEFT 1

#else
#error "Pick a board: build with -DBOARD_JC3636K718C or -DBOARD_WS_KNOB_18 (see platformio.ini)"
#endif

#define LCD_WIDTH 360
#define LCD_HEIGHT 360
