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
constexpr int kPortrait = 480, kPortraitY = 236;
constexpr int kCols = 4, kTile = 252, kGap = 32, kPitch = kTile + kGap;
constexpr int kGridX = kRight_ - (kCols * kPitch - kGap), kGridY = 236, kGridH = 724;
constexpr int kFooterY = 1012;
constexpr int kView = 760, kViewY = 180;
constexpr int kPanelX = kLeft_ + kView + 96, kPanelW = kRight_ - kPanelX, kRowH = 78;

constexpr const char* kVersion = "1.04";

enum class EditRow { Turn, Mirror, Brightness, Contrast, Saturation, BlackWhite, Shape, Backdrop, Count };

ImagePtr paintRoom(Pool& pool);  // the background
void drawButton(Frame& f, uint32_t button, int cx, int cy, Pixel ink);  // about 40 px tall
int buttonWidth(Frame& f, uint32_t button);
void drawStick(Frame& f, int cx, int cy, const char* letter);

}  // namespace av
