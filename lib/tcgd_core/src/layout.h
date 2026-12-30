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
#include <stdlib.h>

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

// A row that can be tapped: centre y, size; centred on the screen.
struct TapRow {
  int y, w, h;
};
// The offline game's menu (Resume, New game, Back) and its replace warning (Keep, Delete).
constexpr TapRow kOfflineMenuRows[3] = {{142, 300, 60}, {208, 260, 40}, {260, 260, 40}};
constexpr TapRow kOfflineReplaceRows[2] = {{192, 260, 44}, {246, 260, 44}};
// Which of the rows a touch is on, or -1.
template <int N>
inline int tapRowAt(const TapRow (&rows)[N], int x, int y) {
  for (int i = 0; i < N; i++)
    if (abs(x - kScreenW / 2) <= rows[i].w / 2 && abs(y - rows[i].y) <= rows[i].h / 2) return i;
  return -1;
}

// The label over an offline game (on screen: a "local game"): text, centre y, size.
constexpr char kOfflineLabel[] = "LOCAL GAME";
constexpr int kOfflineLabelY = 16, kOfflineLabelW = 72, kOfflineLabelH = 12;

// The "Local game" button of the Wi-Fi and pairing screens.
constexpr int kOfflineButtonY = 304;
constexpr int kOfflineButtonW = 180, kOfflineButtonH = 36;
// Is a touch on it (or just off its edge)?
inline bool offlineButtonAt(int x, int y) {
  constexpr int slop = 4;
  int dx = x - kScreenW / 2, dy = y - kOfflineButtonY;
  return dx >= -kOfflineButtonW / 2 - slop && dx <= kOfflineButtonW / 2 + slop && dy >= -kOfflineButtonH / 2 - slop &&
         dy <= kOfflineButtonH / 2 + slop;
}

// ---- voice print (voice.h) ------------------------------------------------------
// The microphone on the game screen: in the centre disc under the total or,
// with 1-2 seats, a button of its own clear of the totals and the battery.
struct MicSpot {
  int x, y;
  int button;  // radius of the button drawn around it, 0 = none (it is in the disc)
};
MicSpot micSpot(const Layout& l);
// Where the battery goes with 2 seats while the microphone is in the middle.
constexpr int kBatteryBesideMicX = 250;
// Does a touch start a voice print? The whole centre disc, or the button and a bit around it.
bool micAt(const Layout& l, float x, float y);

// The two buttons at the bottom of the voice screens.
constexpr int kVoiceButtonDx = 63, kVoiceButtonY = 288, kVoiceButtonW = 118, kVoiceButtonH = 36;
// 0 = left, 1 = right, -1 = neither.
inline int voiceButtonAt(int x, int y) {
  if (abs(y - kVoiceButtonY) > kVoiceButtonH / 2 + 6) return -1;
  int dx = abs(x - kScreenW / 2);
  if (dx > kVoiceButtonDx + kVoiceButtonW / 2 + 6 || dx < 3) return -1;
  return x < kScreenW / 2 ? 0 : 1;
}
// The assistant's message in the review: a tap on it, or on the copies above
// it (it is only two lines high), opens the whole of it.
constexpr int kVoiceSaidTop = 160, kVoiceSaidBottom = 228;
inline bool voiceSaidAt(int x, int y) { return x >= 0 && x < kScreenW && y >= kVoiceSaidTop && y <= kVoiceSaidBottom; }
// The printer's row in the review.
constexpr TapRow kVoicePrinterRow = {246, 250, 28};
inline bool voicePrinterRowAt(int x, int y) {
  return abs(x - kScreenW / 2) <= kVoicePrinterRow.w / 2 && abs(y - kVoicePrinterRow.y) <= kVoicePrinterRow.h / 2 + 3;
}

}  // namespace tcgd
