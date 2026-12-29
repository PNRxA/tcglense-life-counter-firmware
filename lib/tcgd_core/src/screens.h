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
constexpr uint16_t kSeatName = rgb565(200, 204, 212);     // names on an unselected seat's tint
constexpr uint16_t kSeatOutline = rgb565(240, 240, 240);  // around the selected seat
constexpr uint16_t kSeat = rgb565(34, 40, 56);            // unselected button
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

// Each seat has its own hue: a dark tint while unselected, a brighter shade of
// it when selected, and a light one for text on black.
struct SeatColors {
  uint16_t dim, selected, text;
};

// By seat position. The first six follow the TCGLense app's seat colours
// (SEAT_COLOR_VARS in its web/src/lib/lifeSeries.ts); the app then repeats
// them, the device doesn't. Neighbours on the ring, including the last seat
// back to the first at every seat count, must stay easy to tell apart, and
// white text readable on both shades (tested in test_ui).
constexpr SeatColors kSeatPalette[kMaxSeats] = {
    {rgb565(90, 27, 1), rgb565(164, 56, 3), rgb565(254, 153, 117)},  // 1 ember
    {rgb565(1, 69, 61), rgb565(7, 122, 109), rgb565(101, 204, 188)},  // 2 teal
    {rgb565(60, 33, 97), rgb565(122, 74, 186), rgb565(196, 164, 254)},  // 3 violet
    {rgb565(85, 67, 3), rgb565(132, 105, 2), rgb565(212, 180, 85)},  // 4 gold
    {rgb565(1, 52, 94), rgb565(17, 107, 181), rgb565(124, 189, 255)},  // 5 blue
    {rgb565(61, 64, 68), rgb565(106, 109, 115), rgb565(180, 184, 190)},  // 6 silver
    {rgb565(0, 54, 23), rgb565(1, 103, 50), rgb565(114, 207, 142)},  // 7 green
    {rgb565(105, 33, 67), rgb565(188, 53, 119), rgb565(254, 142, 188)},  // 8 pink
    {rgb565(2, 68, 88), rgb565(3, 116, 149), rgb565(101, 197, 235)},  // 9 cyan
    {rgb565(53, 77, 2), rgb565(86, 121, 2), rgb565(157, 201, 87)},  // 10 lime
    {rgb565(25, 22, 100), rgb565(63, 64, 196), rgb565(163, 178, 254)},  // 11 indigo
    {rgb565(90, 29, 89), rgb565(168, 52, 168), rgb565(249, 131, 247)},  // 12 magenta
};
constexpr const SeatColors& seatColors(int position) {
  return kSeatPalette[(position % kMaxSeats + kMaxSeats) % kMaxSeats];
}

void renderApp(const App& app, uint64_t nowMs, Canvas& c);

// The game screen alone, for a game and a selected seat index (also used by
// the simulator to draw the 1..12-seat layout samples).
void renderGame(const DeviceGame& g, const int* displayLives, const int* pending, int selected, Canvas& c);

}  // namespace tcgd
