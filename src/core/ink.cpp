#include "ink.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace av {

bool Ink::empty() const {
    for (auto& t : t_)
        if (t) return false;
    return true;
}
bool Ink::operator==(const Ink& o) const {
    for (int i = 0; i < kTiles * kTiles; i++)
        if (t_[i] != o.t_[i]) return false;
    return true;
}

Stroke::Stroke(const Ink& before, Pen pen, Pixel color, float width) : before_(before), now_(before), pen_(pen), color_(color), half_(std::max(width, 1.5f) / 2) {
    reach_ = pen == Pen::Brush ? half_ * 1.35f + 1 : pen == Pen::Neon ? half_ * 2.6f + 3 : half_ + 1;
}

// What a pixel looks like at this closeness to the line.
Pixel Stroke::mark(Pixel under, float near) const {
    const float d = (1 - near) * reach_;
    float a = std::clamp(half_ - d + 0.5f, 0.0f, 1.0f), white = 0;
    switch (pen_) {
        case Pen::Pen: break;
        case Pen::Marker: a *= 0.5f; break;
        case Pen::Brush: {
            const float t = std::min(1.0f, d / reach_), u = 1 - t * t;
            a = u * u;
            break;
        }
        case Pen::Neon: {  // a light core inside a glow
            const float core = half_ * 0.42f;
            white = std::clamp((core - d) / std::max(1.0f, core * 0.7f) + 0.5f, 0.0f, 1.0f);
            const float t = std::clamp((d - core) / (reach_ - core), 0.0f, 1.0f);
            a = std::max(white, 0.92f * std::pow(1 - t, 2.4f));
            break;
        }
        case Pen::Spray: a = near; break;
        case Pen::Eraser: {
            const auto k = uint32_t(256 - int(a * 256 + 0.5f));
            const uint32_t rb = (((under & 0xFF00FF) * k + 0x800080) >> 8) & 0xFF00FF;
            const uint32_t ag = ((((under >> 8) & 0xFF00FF) * k + 0x800080) >> 8) & 0xFF00FF;
            return rb | (ag << 8);
        }
        case Pen::Count: break;
    }
    const float keep = 1 - a;
    const auto channel = [&](int c, int u) { return int((float(c) + (255 - float(c)) * white * 0.9f) * a + float(u) * keep + 0.5f); };
    const int alpha = int(255 * a + float(alphaOf(under)) * keep + 0.5f);
    return argb(alpha, std::min(alpha, channel(redOf(color_), redOf(under))), std::min(alpha, channel(greenOf(color_), greenOf(under))),
                std::min(alpha, channel(blueOf(color_), blueOf(under))));
}

// Makes the tiles under r ours to change.
void Stroke::touch(const Rect& r) {
    for (int ty = r.y / Ink::kTile; ty <= (r.bottom() - 1) / Ink::kTile; ty++)
        for (int tx = r.x / Ink::kTile; tx <= (r.right() - 1) / Ink::kTile; tx++) {
            const int i = ty * Ink::kTiles + tx;
            if (mine_[i]) continue;
            if (!before_.t_[i] && pen_ == Pen::Eraser) continue;  // nothing to rub out
            mine_[i] = std::make_shared<Ink::Tile>();
            if (before_.t_[i]) memcpy(mine_[i]->px, before_.t_[i]->px, sizeof mine_[i]->px);
            else memset(mine_[i]->px, 0, sizeof mine_[i]->px);
            near_[i].assign(Ink::kTile * Ink::kTile, 0);
            now_.t_[i] = mine_[i];
        }
    dirty_ = unite(dirty_, r);
}

void Stroke::segment(float x0, float y0, float x1, float y1) {
    const float R = reach_;
    const auto lo = [&](float a, float b) { return int(std::floor(std::clamp(std::min(a, b) - R, -1.0f, 9999.0f))); };
    const auto hi = [&](float a, float b) { return int(std::ceil(std::clamp(std::max(a, b) + R, -1.0f, 9999.0f))) + 1; };
    const Rect all = intersect({lo(x0, x1), lo(y0, y1), hi(x0, x1) - lo(x0, x1), hi(y0, y1) - lo(y0, y1)}, {0, 0, Ink::kSide, Ink::kSide});
    if (all.empty()) return;
    touch(all);
    const float vx = x1 - x0, vy = y1 - y0, len2 = std::max(vx * vx + vy * vy, 1e-6f), R2 = R * R;
    for (int ty = all.y / Ink::kTile; ty <= (all.bottom() - 1) / Ink::kTile; ty++)
        for (int tx = all.x / Ink::kTile; tx <= (all.right() - 1) / Ink::kTile; tx++) {
            const int i = ty * Ink::kTiles + tx;
            if (!mine_[i]) continue;
            const Pixel* under = before_.tile(i);
            const Rect r = intersect(all, {tx * Ink::kTile, ty * Ink::kTile, Ink::kTile, Ink::kTile});
            for (int y = r.y; y < r.bottom(); y++) {
                const size_t row = size_t(y % Ink::kTile * Ink::kTile);
                Pixel* out = mine_[i]->px + row;
                float* near = near_[i].data() + row;
                const float py = float(y) + 0.5f - y0;
                for (int x = r.x; x < r.right(); x++) {
                    const float px = float(x) + 0.5f - x0;
                    const float t = std::clamp((px * vx + py * vy) / len2, 0.0f, 1.0f);
                    const float dx = px - vx * t, dy = py - vy * t, d2 = dx * dx + dy * dy;
                    if (d2 >= R2) continue;
                    const float q = 1 - std::sqrt(d2) / R;
                    const int k = x % Ink::kTile;
                    if (q <= near[k]) continue;
                    near[k] = q;
                    out[k] = mark(under ? under[row + size_t(k)] : 0, q);
                }
            }
        }
}

// A puff of small dots, denser in the middle.
void Stroke::spray(float x, float y) {
    const auto random = [&] { seed_ ^= seed_ << 13; seed_ ^= seed_ >> 17; seed_ ^= seed_ << 5; return float(seed_ >> 8) / 16777216.0f; };
    const int n = std::clamp(int(half_ * 0.9f), 6, 70);
    for (int k = 0; k < n; k++) {
        const float a = random() * 6.2831853f, far = half_ * std::pow(random(), 0.75f);
        const float cx = x + std::cos(a) * far, cy = y + std::sin(a) * far, size = 0.9f + random() * std::min(2.0f, half_ * 0.05f + 0.4f), strong = 0.55f + 0.45f * random();
        const Rect box = intersect({int(std::floor(cx - size - 1)), int(std::floor(cy - size - 1)), int(size * 2) + 4, int(size * 2) + 4}, {0, 0, Ink::kSide, Ink::kSide});
        if (box.empty()) continue;
        touch(box);
        for (int yy = box.y; yy < box.bottom(); yy++)
            for (int xx = box.x; xx < box.right(); xx++) {
                const float q = strong * std::clamp(size + 0.5f - std::hypot(float(xx) + 0.5f - cx, float(yy) + 0.5f - cy), 0.0f, 1.0f);
                const int i = yy / Ink::kTile * Ink::kTiles + xx / Ink::kTile;
                const size_t at = size_t(yy % Ink::kTile * Ink::kTile + xx % Ink::kTile);
                if (q <= near_[i][at]) continue;
                near_[i][at] = q;
                const Pixel* under = before_.tile(i);
                mine_[i]->px[at] = mark(under ? under[at] : 0, q);
            }
    }
}

void Stroke::to(float x, float y) {
    if (pen_ == Pen::Spray) {
        // Even along the way, however fast the pen moves.
        const float len = points_ ? std::hypot(x - px_, y - py_) : 0;
        const int steps = std::clamp(int(len / std::max(4.0f, half_ * 0.7f)), 1, 24);
        for (int i = 1; i <= steps; i++) spray(points_ ? px_ + (x - px_) * float(i) / float(steps) : x, points_ ? py_ + (y - py_) * float(i) / float(steps) : y);
    } else if (!points_) {
        segment(x, y, x, y);
        mx_ = x; my_ = y;
    } else if (x != px_ || y != py_) {
        // A curve through the middles between points: no corners.
        const float ex = (px_ + x) / 2, ey = (py_ + y) / 2, len = std::hypot(ex - mx_, ey - my_);
        const int steps = std::clamp(int(len / std::max(2.0f, half_ * 0.35f)), 1, 10);
        float ax = mx_, ay = my_;
        for (int i = 1; i <= steps; i++) {
            const float t = float(i) / float(steps), u = 1 - t;
            const float bx = u * u * mx_ + 2 * u * t * px_ + t * t * ex, by = u * u * my_ + 2 * u * t * py_ + t * t * ey;
            segment(ax, ay, bx, by);
            ax = bx; ay = by;
        }
        mx_ = ex; my_ = ey;
    }
    points_++;
    px_ = x; py_ = y;
}

void Stroke::end() {
    if (points_ > 1 && pen_ != Pen::Spray) segment(mx_, my_, px_, py_);
}

Rect Stroke::takeDirty() {
    const Rect r = dirty_;
    dirty_ = {};
    return r;
}

}  // namespace av
