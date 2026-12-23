#include "edit.h"

#include <algorithm>
#include <cmath>

namespace av {

const Backdrop kBackdrops[] = {
    {"None", 0},           {"White", 0xFFFFFFFF}, {"Black", 0xFF000000}, {"PlayStation blue", 0xFF0A4DA2},
    {"Sky", 0xFF6FB7E9},   {"Moss", 0xFF5E7F4E},  {"Sunflower", 0xFFF2B632}, {"Coral", 0xFFE8705A},
    {"Plum", 0xFF6B3F69},  {"Stone", 0xFF8C9291},
};
const int kBackdropCount = int(sizeof(kBackdrops) / sizeof(kBackdrops[0]));

bool Layer::operator==(const Layer& o) const {
    return id == o.id && photo == o.photo && cut == o.cut && ink == o.ink && x == o.x && y == o.y && size == o.size &&
           angle == o.angle && mirror == o.mirror && strength == o.strength;
}

bool Edit::operator==(const Edit& o) const {
    return cx == o.cx && cy == o.cy && zoom == o.zoom && turns == o.turns && mirror == o.mirror &&
           brightness == o.brightness && contrast == o.contrast && saturation == o.saturation &&
           blackWhite == o.blackWhite && shape == o.shape && cut == o.cut && backdrop == o.backdrop &&
           scene == o.scene && layers == o.layers && depth == o.depth;
}

Mips buildMips(const Image& src) {
    Mips m;
    Image base = src;
    if (!base.opaque) {
        for (Pixel& p : base.px) {
            int a = alphaOf(p);
            p = argb(a, (redOf(p) * a + 127) / 255, (greenOf(p) * a + 127) / 255, (blueOf(p) * a + 127) / 255);
        }
    }
    m.level.push_back(std::move(base));
    while (std::min(m.level.back().w, m.level.back().h) > 32) {
        const Image& s = m.level.back();
        Image d(s.w / 2, s.h / 2);
        d.opaque = s.opaque;
        for (int y = 0; y < d.h; y++) {
            const Pixel *a = s.row(y * 2), *b = s.row(y * 2 + 1);
            Pixel* o = d.row(y);
            for (int x = 0; x < d.w; x++) {
                Pixel p[4] = {a[x * 2], a[x * 2 + 1], b[x * 2], b[x * 2 + 1]};
                uint32_t rb = 0x20002, ag = 0x20002;
                for (Pixel q : p) { rb += q & 0xFF00FF; ag += (q >> 8) & 0xFF00FF; }
                o[x] = ((rb >> 2) & 0xFF00FF) | (((ag >> 2) & 0xFF00FF) << 8);
            }
        }
        m.level.push_back(std::move(d));
    }
    return m;
}

namespace {
int shownW(const Mips& m, const Edit& e) { return e.turns & 1 ? m.h() : m.w(); }
int shownH(const Mips& m, const Edit& e) { return e.turns & 1 ? m.w() : m.h(); }
double cropSide(const Mips& m, const Edit& e) { return std::min(m.w(), m.h()) / e.zoom; }
}  // namespace

double minZoom(const Mips& m) { return double(std::min(m.w(), m.h())) / std::max(m.w(), m.h()); }

void clampView(const Mips& m, Edit& e) {
    // A picture without its background may be small and off to a side.
    const bool loose = e.cut != nullptr;
    e.zoom = std::clamp(e.zoom, minZoom(m) * (loose ? 0.35 : 1), kMaxZoom);
    double half = cropSide(m, e) / 2;
    auto axis = [&](double c, double len) {
        double a = half / len, b = 1 - half / len, from = std::min(a, b), to = std::max(a, b);
        if (loose) { from = std::min(from, 0.5 - a * 0.98); to = std::max(to, 0.5 + a * 0.98); }
        return std::clamp(c, from, to);
    };
    e.cx = axis(e.cx, shownW(m, e));
    e.cy = axis(e.cy, shownH(m, e));
}

void turnRight(const Mips& m, Edit& e) {
    // Turning what is on screen: if it is mirrored, the turn under the mirror runs the other way.
    e.turns = (e.turns + (e.mirror ? 3 : 1)) & 3;
    double x = e.cx;
    e.cx = 1 - e.cy;
    e.cy = x;
    clampView(m, e);
}
void turnLeft(const Mips& m, Edit& e) {
    for (int i = 0; i < 3; i++) turnRight(m, e);
}
void flip(Edit& e) {
    e.mirror = !e.mirror;
    e.cx = 1 - e.cx;
}
void pan(const Mips& m, Edit& e, double dx, double dy) {
    double s = cropSide(m, e);
    e.cx += dx * s / shownW(m, e);
    e.cy += dy * s / shownH(m, e);
    clampView(m, e);
}
void zoomBy(const Mips& m, Edit& e, double f) {
    e.zoom *= f;
    clampView(m, e);
}

void layerCorners(const Layer& l, double out[4][2]) {
    double w = 1, h = 1;
    if (l.photo) { w = l.photo->w(); h = l.photo->h(); }
    const double k = l.size / std::max(w, h) / 2, a = l.angle * M_PI / 180, c = std::cos(a), s = std::sin(a);
    const double to[4][2] = {{-w, -h}, {w, -h}, {w, h}, {-w, h}};
    for (int i = 0; i < 4; i++) {
        const double x = to[i][0] * k, y = to[i][1] * k;
        out[i][0] = l.x + x * c - y * s;
        out[i][1] = l.y + x * s + y * c;
    }
}

}  // namespace av
