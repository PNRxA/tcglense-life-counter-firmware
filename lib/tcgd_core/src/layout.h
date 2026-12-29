// Where each seat goes on the 360 x 360 round screen, and which seat a touch
// lands on. Pure geometry, unit-tested on the host for 1..12 seats.
//
//   1 seat    the whole disc
//   2 seats   two half discs (seat 1 at the bottom, seat 2 at the top)
//   3-12      radial wedges around a central disc; seat 1's wedge is centred
//             at 6 o'clock and the rest follow clockwise (the app's order).
//             The central disc repeats the selected seat (name + big total)
//             and is not a seat itself.
//
// Angles are in degrees, clockwise from 12 o'clock.
#pragma once
#include <stddef.h>

#include <vector>

namespace tcgd {

struct SeatRegion {
  float rIn = 0;    // inner radius (0 = reaches the centre)
  float rOut = 0;   // outer radius
  float a0 = 0;     // start angle
  float span = 360; // angular width (a0 .. a0+span)
  float labelX = 0; // where the seat's total is centred
  float labelY = 0;
  int lifeScale = 1;  // font scale at which a 3-character total fits
  int nameScale = 0;  // font scale for the seat name (0 = no room: not shown)
  float nameY = 0;    // where the name is centred (when nameScale > 0)
};

struct Layout {
  int seats = 0;
  float cx = 180, cy = 180;  // circle centre
  float radius = 178;        // usable radius
  float centerR = 0;         // central disc radius (0 = none)
  int centerScale = 0;       // font scale of the central total
  std::vector<SeatRegion> regions;
};

constexpr int kScreenW = 360;
constexpr int kScreenH = 360;
constexpr float kRegionGap = 1.5f;  // px kept clear on every region edge (the separators)

// The layout for `seats` (clamped to 1..12).
Layout layoutFor(int seats, int width = kScreenW, int height = kScreenH);

// Is (x, y) inside the region, at least `pad` px from each of its edges?
bool insideRegion(const Layout& l, const SeatRegion& r, float x, float y, float pad = 0);

// The seat a touch at (x, y) selects, or -1 (centre disc, outside the circle,
// or exactly on a separator line... separators are hittable by the nearer seat).
int hitTest(const Layout& l, float x, float y);

// Text metrics of the 5x8 font at `scale`: each glyph is 5 columns + 1 gap.
inline int textWidth(size_t chars, int scale) { return chars == 0 ? 0 : (int)(chars * 6 - 1) * scale; }
inline int digitHeight(int scale) { return 7 * scale; }

// Does a `chars`-wide, `height`-tall box centred at (x, y) fit in the region
// with `pad` px to spare?
bool boxFits(const Layout& l, const SeatRegion& r, float x, float y, int width, int height, float pad);

// Largest scale <= maxScale at which `chars` characters (digit height) fit
// centred at the region's label point. 0 if not even scale 1 fits.
int fitScale(const Layout& l, const SeatRegion& r, size_t chars, int maxScale);

// ---- fixed screen geometry shared by the renderer and the touch handling ----
// New-game form rows (Players, Life, Format, Start): centre y, half height.
constexpr int kFormRowY[4] = {118, 172, 226, 292};
constexpr int kFormRowHalfH = 25;
// Which form row (0..3) a touch at y is on, or -1.
inline int formRowAt(int y) {
  for (int i = 0; i < 4; i++)
    if (y >= kFormRowY[i] - kFormRowHalfH && y <= kFormRowY[i] + kFormRowHalfH) return i;
  return -1;
}

// New-offline-game form rows (Players, Life, Start).
constexpr int kOfflineFormRowY[3] = {130, 190, 268};
inline int offlineFormRowAt(int y) {
  for (int i = 0; i < 3; i++)
    if (y >= kOfflineFormRowY[i] - kFormRowHalfH && y <= kOfflineFormRowY[i] + kFormRowHalfH) return i;
  return -1;
}

// The "OFFLINE GAME" label over an offline game: centre y, size.
constexpr int kOfflineLabelY = 16, kOfflineLabelW = 84, kOfflineLabelH = 12;

// The "Offline game" button of the Wi-Fi and pairing screens.
constexpr int kOfflineButtonY = 304;
constexpr int kOfflineButtonW = 180, kOfflineButtonH = 36;
// Is a touch on it (or just off its edge)?
inline bool offlineButtonAt(int x, int y) {
  constexpr int slop = 4;
  int dx = x - kScreenW / 2, dy = y - kOfflineButtonY;
  return dx >= -kOfflineButtonW / 2 - slop && dx <= kOfflineButtonW / 2 + slop && dy >= -kOfflineButtonH / 2 - slop &&
         dy <= kOfflineButtonH / 2 + slop;
}

}  // namespace tcgd
