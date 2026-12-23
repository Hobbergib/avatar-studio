// Freehand drawing on a see-through canvas. The canvas is kept in tiles that
// copies share, so keeping the drawing from before every line costs little.
#pragma once
#include "image.h"

namespace av {

enum class Pen { Pen, Brush, Marker, Neon, Spray, Eraser, Count };

class Ink {
public:
    static constexpr int kSide = 896, kTile = 128, kTiles = kSide / kTile;
    struct Tile { Pixel px[kTile * kTile]; };  // premultiplied alpha

    const Pixel* tile(int i) const { return t_[i] ? t_[i]->px : nullptr; }  // null: nothing there
    Pixel get(int x, int y) const {
        const Pixel* t = tile(y / kTile * kTiles + x / kTile);
        return t ? t[y % kTile * kTile + x % kTile] : 0;
    }
    bool empty() const;
    bool operator==(const Ink& o) const;
    bool operator!=(const Ink& o) const { return !(*this == o); }

private:
    friend class Stroke;
    std::shared_ptr<const Tile> t_[kTiles * kTiles];
};

// One line, from pen down to pen up, on top of an earlier drawing.
class Stroke {
public:
    Stroke(const Ink& before, Pen pen, Pixel color, float width);
    void to(float x, float y);  // in canvas pixels; the first call puts the pen down
    void end();                 // draws the last bit
    Rect takeDirty();           // the canvas area that changed since the last call
    const Ink& ink() const { return now_; }

private:
    void segment(float x0, float y0, float x1, float y1);
    void spray(float x, float y);
    void touch(const Rect& r);
    Pixel mark(Pixel under, float near) const;

    Ink before_, now_;
    Pen pen_;
    Pixel color_;
    float half_, reach_;  // the line's half width, and how far its glow goes
    std::shared_ptr<Ink::Tile> mine_[Ink::kTiles * Ink::kTiles];
    // How close each pixel came to the line: 1 on it, 0 out of reach.
    std::vector<float> near_[Ink::kTiles * Ink::kTiles];
    Rect dirty_;
    int points_ = 0;
    float px_ = 0, py_ = 0, mx_ = 0, my_ = 0;  // the last point, and where the curve got to
    uint32_t seed_ = 0x9E3779B9;
};

}  // namespace av
