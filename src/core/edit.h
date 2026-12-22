// Everything the editor can do to a picture, as plain values, and the code
// that turns picture + values into an avatar.
#pragma once
#include "image.h"

namespace av {

enum class Shape { Square, Rounded, Circle };

struct Backdrop { const char* name; Pixel color; };  // color 0 means none
extern const Backdrop kBackdrops[];
extern const int kBackdropCount;

struct Edit {
    // Centre of the crop in the picture as currently turned, 0..1 on each axis.
    double cx = 0.5, cy = 0.5;
    double zoom = 1;    // 1 = the crop touches the picture's shorter sides
    int turns = 0;      // clockwise quarter turns
    bool mirror = false;  // applied after the turns
    int brightness = 0, contrast = 0, saturation = 0;  // -100..100
    bool blackWhite = false;
    Shape shape = Shape::Square;
    int backdrop = 0;

    bool operator==(const Edit& o) const;
    bool operator!=(const Edit& o) const { return !(*this == o); }
};

// A picture with premultiplied alpha, plus ever smaller copies of it.
struct Mips {
    std::vector<Image> level;
    int w() const { return level.empty() ? 0 : level[0].w; }
    int h() const { return level.empty() ? 0 : level[0].h; }
};
Mips buildMips(const Image& src);

double minZoom(const Mips& m);  // the whole picture fits
constexpr double kMaxZoom = 8;

void clampView(const Mips& m, Edit& e);
void turnRight(const Mips& m, Edit& e);
void turnLeft(const Mips& m, Edit& e);
void flip(Edit& e);
// Moves the crop by a fraction of its own size.
void pan(const Mips& m, Edit& e, double dx, double dy);
void zoomBy(const Mips& m, Edit& e, double factor);

// Draws rows [y0, y1) of the size x size editor view: opaque, with the part
// outside the shape dimmed so the framing stays visible. Safe to call from
// several threads for different rows.
void renderEditing(const Mips& m, const Edit& e, int size, int y0, int y1, Pixel* out);

// The finished avatar with real transparency.
Image renderAvatar(const Mips& m, const Edit& e, int size);

}  // namespace av
