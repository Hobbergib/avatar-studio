// Everything the editor can do to a picture, as plain values, and the code
// that turns picture + values into an avatar.
#pragma once
#include <string>
#include "image.h"
#include "ink.h"

namespace av {

enum class Shape { Square, Rounded, Circle };

struct Backdrop { const char* name; Pixel color; };  // color 0 means none
extern const Backdrop kBackdrops[];
extern const int kBackdropCount;

// A picture with premultiplied alpha, plus ever smaller copies of it.
struct Mips {
    std::vector<Image> level;
    int w() const { return level.empty() ? 0 : level[0].w; }
    int h() const { return level.empty() ? 0 : level[0].h; }
};
using MipsPtr = std::shared_ptr<const Mips>;
Mips buildMips(const Image& src);

// Something laid over (or under) the main picture: a sticker or a drawing.
// Places and sizes are fractions of the avatar.
struct Layer {
    int id = 0;
    std::string name;
    MipsPtr photo;                   // a sticker
    MipsPtr cut;                     // the same without its background, when that is wanted
    std::shared_ptr<const Ink> ink;  // a drawing
    double x = 0.5, y = 0.5;         // centre
    double size = 0.45;              // longer side
    double angle = 0;                // clockwise, in degrees
    bool mirror = false;
    int strength = 100;              // percent

    bool operator==(const Layer& o) const;
    bool operator!=(const Layer& o) const { return !(*this == o); }
};

struct Edit {
    // Centre of the crop in the picture as currently turned, 0..1 on each axis.
    double cx = 0.5, cy = 0.5;
    double zoom = 1;    // 1 = the crop touches the picture's shorter sides
    int turns = 0;      // clockwise quarter turns
    bool mirror = false;  // applied after the turns
    int brightness = 0, contrast = 0, saturation = 0;  // -100..100
    bool blackWhite = false;
    Shape shape = Shape::Square;
    MipsPtr cut;        // the picture without its background, when that is wanted
    int backdrop = 0;
    MipsPtr scene;      // set when the backdrop is a picture instead of a colour
    std::vector<Layer> layers;  // back to front
    int depth = 0;      // this many of them are behind the main picture

    bool operator==(const Edit& o) const;
    bool operator!=(const Edit& o) const { return !(*this == o); }
};

double minZoom(const Mips& m);  // the whole picture fits
constexpr double kMaxZoom = 8;

void clampView(const Mips& m, Edit& e);
void turnRight(const Mips& m, Edit& e);
void turnLeft(const Mips& m, Edit& e);
void flip(Edit& e);
// Moves the crop by a fraction of its own size.
void pan(const Mips& m, Edit& e, double dx, double dy);
void zoomBy(const Mips& m, Edit& e, double factor);

// The corners of a layer as seen on the avatar, clockwise from its own top left.
void layerCorners(const Layer& l, double out[4][2]);

// Draws one part of the size x size editor view: opaque, with what is outside
// the shape dimmed so the framing stays visible. `out` is where the part's
// first pixel goes. Safe to call from several threads for different parts.
void renderEditing(const Mips& m, const Edit& e, int size, const Rect& part, Pixel* out, int stride);

// The finished avatar with real transparency, in one or several sizes.
Image renderAvatar(const Mips& m, const Edit& e, int size);
std::vector<Image> renderAvatars(const Mips& m, const Edit& e, const std::vector<int>& sizes);

// A layer by itself, filling a square.
Image layerThumb(const Layer& l, int side);

}  // namespace av
