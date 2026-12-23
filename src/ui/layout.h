// Sizes, positions and colours shared by the screens.
#pragma once
#include "draw.h"

namespace av {

// A portrait studio: painted slate-teal canvas, one warm tungsten lamp.
constexpr Pixel kPaper = 0xFFF0F4F1;     // text
constexpr Pixel kMuted = 0xFFA9BDBC;     // secondary text
constexpr Pixel kWell = 0xFF1B2E33;      // sunken areas
constexpr Pixel kRaised = 0xFF35535A;    // lifted areas
constexpr Pixel kTungsten = 0xFFFFD27A;  // focus, and nothing else
constexpr Pixel kInk = 0xFF14262A;       // text on tungsten

constexpr int kLeft_ = 112, kRight_ = kScreenW - 112;
constexpr int kTabsY = 96;  // the middle of the row at the top
constexpr int kCols = 6, kTile = 256, kGap = 32, kPitch = kTile + kGap;
constexpr int kGridY = 236, kGridH = 724;
static_assert(kLeft_ + kCols * kPitch - kGap == kRight_, "the pictures fill the width");
constexpr int kFooterY = 1012;
constexpr int kView = 760, kViewY = 180;
constexpr int kPanelX = kLeft_ + kView + 96, kPanelW = kRight_ - kPanelX, kRowH = 60;
constexpr int kProfileRowH = 112, kMoreRowH = 84;
constexpr int kListRowH = 76, kListShown = 10;  // the list of layers

constexpr const char* kVersion = "1.00";

enum class EditRow {
    Turn, Mirror, Brightness, Contrast, Saturation, BlackWhite, Shape, CutOut, Backdrop, Advanced,
    Draw, Sticker, Layers,  // these three only with Advanced on
    Count
};
enum class LayerRow { Size, Angle, Mirror, Strength, CutOut, Order, Remove, Count };

constexpr int kPenColorCount = 20;
extern const Pixel kPenColors[kPenColorCount];
constexpr int kPenSizeCount = 10;
extern const float kPenSizes[kPenSizeCount];  // in canvas pixels

// Where things are in the side panels.
Rect dropRect(int i);           // the backgrounds: colours, then scenes
Rect penRect(int row, int i);   // pens, two rows of colours, the size

ImagePtr paintRoom(Pool& pool);  // the background
void drawButton(Frame& f, uint32_t button, int cx, int cy, Pixel ink);  // about 40 px tall
int buttonWidth(Frame& f, uint32_t button);

}  // namespace av
