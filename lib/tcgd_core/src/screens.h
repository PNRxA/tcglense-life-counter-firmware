// Draws the App's current screen into a 360 x 360 canvas. Pure: the device
// pushes the result to the panel, the simulator writes it to a PNG.
#pragma once
#include <stdint.h>

#include "app.h"
#include "canvas.h"

namespace tcgd {

namespace color {
constexpr uint16_t kBg = rgb565(0, 0, 0);
constexpr uint16_t kText = rgb565(240, 240, 240);
constexpr uint16_t kDim = rgb565(130, 136, 150);
constexpr uint16_t kSeat = rgb565(34, 40, 56);
constexpr uint16_t kSeatSelected = rgb565(18, 110, 150);
constexpr uint16_t kCenter = rgb565(14, 18, 28);
constexpr uint16_t kAccent = rgb565(40, 170, 220);
constexpr uint16_t kOk = rgb565(40, 170, 90);
constexpr uint16_t kWarn = rgb565(235, 170, 40);
constexpr uint16_t kBad = rgb565(220, 60, 60);
constexpr uint16_t kWin = rgb565(60, 190, 100);
constexpr uint16_t kLoss = rgb565(200, 70, 70);
constexpr uint16_t kQrDark = rgb565(0, 0, 0);
constexpr uint16_t kQrLight = rgb565(255, 255, 255);
}  // namespace color

void renderApp(const App& app, uint64_t nowMs, Canvas& c);

// The game screen alone, for a game and a selected seat index (also used by
// the simulator to draw the 1..12-seat layout samples).
void renderGame(const DeviceGame& g, const int* displayLives, const int* pending, int selected, Canvas& c);

}  // namespace tcgd
