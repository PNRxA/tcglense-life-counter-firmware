# Hardware

The parts, the pin maps with their sources, and what only a real device can confirm. [Back to the README](../README.md).

## What you need

| Part | Notes |
|---|---|
| Guition **JC3636K718C** | ESP32-S3R8 (8 MB octal PSRAM), 16 MB flash, 1.8" round 360 × 360 ST77916 (QSPI), CST816 touch, a knob that turns but does not press. Sold as a "smart knob" / "1.8 inch knob display". The Waveshare **ESP32-S3-Knob-Touch-LCD-1.8** is a near-twin with **different pins**: build env `ws-knob-18` (even less verified, see [below](#waveshare-esp32-s3-knob-touch-lcd-18-ws-knob-18)). |
| USB-C cable (data) | Power, flashing and the serial log. The board has native USB only (no UART bridge). |
| 2.4 GHz Wi-Fi | The ESP32-S3 has no 5 GHz radio. |
| A TCGLense server with `LIFE_DEVICES_ENABLED=true` | `https://tcglense.com` by default, or your own instance. The server side is the TCGLense pull request for issue #852 (branch `feat/life-counter-device`). |

The board's speaker and microSD slot are not used (the speaker amplifier is
switched off at boot). The microphone is used for voice prints only.

## Sources

Nothing below was checked on a device by this project. Sources (tags used in
`src/board_pins.h`):

- **EH** — [MichalZaniewicz/esphome-guition-jc3636k718c-va](https://github.com/MichalZaniewicz/esphome-guition-jc3636k718c-va) `base/core.yaml`: a working ESPHome build whose pins and ST77916 init table come from the vendor demo `JC3636K718_knob_EN`.
- **ML** — [M0LTE/esp32-knob](https://github.com/M0LTE/esp32-knob) `docs/hardware.md`: checked against the manufacturer schematics, several items confirmed on hardware.
- **XZ** — the vendor's xiaozhi `board-jc3636k718/config.h`.
- **LM** — [kaspizzo/lamarzocco](https://github.com/kaspizzo/lamarzocco) `firmware/esp32/main/board_config.h`.
- **LJ** — [leeyj/guition-jc3636k718-knob-firmware](https://github.com/leeyj/guition-jc3636k718-knob-firmware) `knob/knob.ino`: battery sense, measured on hardware.
- **VR** — [albertzhang86/voltra-remote](https://github.com/albertzhang86/voltra-remote): an Arduino firmware (Arduino_GFX + arduino-esp32 3.3) with Guition and Waveshare ("Taiji") profiles.

## Guition JC3636K718C

| Function | GPIO | Sources | Confidence |
|---|---|---|---|
| LCD QSPI CS / SCK / D0–D3 / RST | 12 / 11 / 13,14,15,16 / 17 | EH, ML (schematic), XZ, LM, VR | high |
| Backlight | 21, active HIGH, PWM | EH, ML (low-side FET, off at reset), XZ, LM, VR | high |
| Touch CST816, I²C 0x15 | SDA 9, SCL 10, RST 8 (INT 7, unused: polled) | EH, ML, XZ, LM, VR | high for pins, medium-high for the address |
| Knob "clockwise" / "counter-clockwise" | 1 / 2, active LOW, external 10 k pull-ups | EH (logs), ML (hardware), LM, VR | high for the pins; **the sense is disputed** (the vendor's `knob.c` swaps them) |
| Speaker amp enable | 46, driven LOW (off) | ML (schematic) | medium |
| LED ring, WS2812 (GRB), on the battery rail | 0 (also the BOOT strap, read at reset only) | EH, ML (schematic), LM | high for pin and type; medium for the count (ML's schematic shows 12, EH and LM drive 13, so 13 are sent) |
| Vibration, DRV2605L at I²C 0x5A + LRA motor | the touch bus (9 / 10); no enable pin | ML (hardware + schematic), LM | high for the chip, medium-high for the motor type |
| Battery voltage, through a 10 k/10 k divider (×2) | 6 (ADC1, usable with Wi-Fi on) | EH, ML (pin), LJ (pin, divider; measured ~4.44 V with USB in, ~4.08 V on battery) | high for the pin, medium-high for the divider |
| Microphone, PDM (MSM261D4030H1CPM) | clock 5 (output), data 4 (input) | EH (`i2s_lrclk_pin: GPIO5`, `i2s_din_pin: GPIO4`, `pdm`), ML (schematic and the vendor's `pincfg.h`), VR (reads speech from it, levels below) | high for the pins; medium-high for the left slot (ML: L/R tied to GND, listed there as unconfirmed on hardware; VR reads the left one) |
| Unused: I²S DAC 3/45/42, microSD | | EH, ML | — |

- **Knob:** not a quadrature encoder and no push switch. Each detent pulls one
  of two lines LOW for one pulse (~50–80 ms; a few ms when spun fast), the
  line saying the direction. VR saw microsecond glitches on the *other* line
  when a detent releases, so the firmware samples both lines every 500 µs and
  counts a pulse only after it has been stable for 1 ms, on press and release
  (`KnobDecoder` in `lib/tcgd_core/src/input.h`). `KNOB_INVERT` flips the
  sense.
- **Battery:** no USB-present or charger-status pin, only the voltage. With USB in
  GPIO6 sees the charger's output, not the cell.
- **Microphone:** `src/mic.cpp` drives it with ESP-IDF's PDM receiver (I2S0, the only
  one that has it): 16 kHz mono 16-bit, left slot. It has no power switch of its own;
  without a clock it sleeps, so the clock runs only while listening and the pin
  is held LOW otherwise. VR measured a DC offset of ~1360 and speech at an RMS of only
  400–800 (of 32767) from 1–2 m. So the recorder
  (`lib/tcgd_core/src/voice_audio.*`) drops the first 150 ms (start-up, and the
  motor's tick; the microphone's own start-up time wasn't found in a data sheet),
  removes everything below ~50 Hz, and raises the whole clip by one factor, at most
  16×, to an RMS of 6000, clipping what overflows. Below an RMS of 40 it counts as silence.
- **Memory for a voice print:** the recording (320 KB) lives in PSRAM. What is short is
  **internal** RAM: a third TLS session (two 16 KB buffers and ~10 KB of state,
  which this Arduino core always takes from internal RAM), a 12 KB task stack (it
  can't go to PSRAM: a `401` makes that task write flash) and, only while listening, 8 KB
  of DMA buffers. About **57–65 KB by calculation, never measured.** All of it is
  allocated when the user starts and freed when the last answer is in; the
  connection is also dropped after 10 s unused, as on the review page. With
  less than 72 KB free (`VOICE_MIN_FREE_INTERNAL` in `src/config.h`) the counter says so
  instead of starting. The log prints the free amount at the start and after every
  request.
- **Display:** ST77916, RGB565, panel inverted (INVON in the table), colour
  order RGB, rotation 0, no offsets (ML hardware-confirmed; the vendor's
  xiaozhi config mirrors X/Y instead). The firmware sends the **vendor init
  table** (`src/st77916_init.h`, transcribed from EH), never Arduino_GFX's
  built-in ST77916 table (a different panel's). QSPI at 40 MHz (vendor 50,
  EH 80) to be safe.
- **Memory:** 16 MB QIO flash, 8 MB octal PSRAM (`memory_type = qio_opi`).
  The 253 KB frame buffer lives in PSRAM; the whole frame is rendered by the
  pure core and pushed on every visible change.

## Waveshare ESP32-S3-Knob-Touch-LCD-1.8 (`ws-knob-18`)

Waveshare's wiki prints no GPIO numbers; these come from VR's "Taiji" profile
and IngoDuesentrieb's *esp32-s3-knob-hardware-explorer* — **medium
confidence at best**: LCD CS 14, SCK 13, D0–D3 15–18, RST 21, backlight 47;
touch SDA 11, SCL 12, RST 10; knob 8 (clockwise) / 7; display rotation 2. The
board has a second MCU (ESP32-U4WDH) that owns audio. One source treats its
knob as **quadrature**; this firmware assumes the same two-pulse scheme as
the Guition board (VR does too) — unverified. Its battery sense is GPIO1, but
the sources disagree on the divider (×2 or ×3), so `PIN_BATTERY_ADC` is −1
there: no battery indicator. The second MCU owns the speaker, but two sources put a
PDM **microphone** on the ESP32-S3 itself, clock 45 and data 46: the hardware
explorer, which reports reading samples from it, and VR, which has the pins but
leaves voice switched off as unverified. Both are strapping pins and nobody reports
usable speech, so `PIN_MIC_CLK` / `PIN_MIC_DATA` are −1 there: no voice prints. The Guition clone of the
Waveshare is the JC3636K**5**18, **not** the K718: don't mix the pin maps.

## Unverified — only real hardware can confirm

- that the vendor init table, as transcribed, gives a stable picture (a
  truncated table reportedly gives a noisy image that fades), and that
  Arduino_GFX's own `begin()` doesn't undo it;
- colour order (RGB vs BGR) and inversion; orientation (rotation 0, no
  mirroring) and that the 360 × 360 image is centred without offsets;
- backlight polarity and PWM range (active HIGH, 10-bit, 20 kHz), and how the
  brightness steps look: whether 10 % is readable and dimming shows from there;
- touch: CST816 at 0x15, the register layout used, that idle NAKs are
  harmless when polling, and that touch X/Y match the screen at rotation 0;
- knob: which line is clockwise, pulse width at speed, that the 1 ms
  qualification neither misses fast detents nor counts glitches;
- that PSRAM (octal) initialises with `qio_opi` and the frame buffer lands in
  it; full-frame push speed at 40 MHz QSPI;
- the CA bundle with ESP-IDF 5.5's `esp_crt_bundle` (same format as 4.4 by
  every source read, but never handshaken on the device);
- LED ring: colour order, count, 3.3 V data against a battery-rail supply (stray
  flashes), and the current (by calculation at most ~52 mA at the default
  15 % brightness and ~273 mA at 100 %), including whether the battery rail holds up,
  also next to the setup hotspot in a local game;
- vibration: strength and crispness (the motor's rated voltage and resonant
  frequency are not documented);
- battery indicator: the divider and ADC accuracy, the 4.3 V threshold for
  external power, how far load (radio, backlight, LEDs) pulls the level down, how
  well the curve fits the cell, and what the pin reads with no cell connected;
- the microphone: that sound arrives at all with this clock and slot, how loud speech
  is at arm's length, whether 150 ms is enough start-up, whether the silence limit suits
  a noisy room, and whether speech recorded this way is understood;
- internal RAM with three TLS sessions open, and the upload time of 320 KB;
- the captive portal on iOS/Android; Wi-Fi reconnect behaviour;
- power saving: that the panel wakes cleanly from sleep, that access points keep
  a counter whose modem sleeps longer, that Wi-Fi restarts after the radio was
  off, and what any of it saves;
- everything about the Waveshare board.
