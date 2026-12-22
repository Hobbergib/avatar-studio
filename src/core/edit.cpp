#include "edit.h"

#include <algorithm>
#include <cmath>
#include <emmintrin.h>

namespace av {

const Backdrop kBackdrops[] = {
    {"None", 0},           {"White", 0xFFFFFFFF}, {"Black", 0xFF000000}, {"PlayStation blue", 0xFF0A4DA2},
    {"Sky", 0xFF6FB7E9},   {"Moss", 0xFF5E7F4E},  {"Sunflower", 0xFFF2B632}, {"Coral", 0xFFE8705A},
    {"Plum", 0xFF6B3F69},  {"Stone", 0xFF8C9291},
};
const int kBackdropCount = int(sizeof(kBackdrops) / sizeof(kBackdrops[0]));

bool Edit::operator==(const Edit& o) const {
    return cx == o.cx && cy == o.cy && zoom == o.zoom && turns == o.turns && mirror == o.mirror &&
           brightness == o.brightness && contrast == o.contrast && saturation == o.saturation &&
           blackWhite == o.blackWhite && shape == o.shape && backdrop == o.backdrop;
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
    e.zoom = std::clamp(e.zoom, minZoom(m), kMaxZoom);
    double half = cropSide(m, e) / 2;
    auto axis = [&](double c, double len) {
        double a = half / len, b = 1 - half / len;
        return std::clamp(c, std::min(a, b), std::max(a, b));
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

namespace {

struct Sampler {
    const Image* img;
    // Source position (16.16) of output pixel (x, y): origin + x * dx + y * dy.
    int64_t ox, oy, dxx, dxy, dyx, dyy;
};

Sampler makeSampler(const Mips& m, const Edit& e, int size) {
    double side = cropSide(m, e);
    size_t lv = 0;
    double step = side / size;  // source pixels per output pixel
    while (lv + 1 < m.level.size() && step >= 2.0 - 1e-6) { step /= 2; lv++; }
    const Image& img = m.level[lv];
    double W = shownW(m, e), H = shownH(m, e);

    // Unit square of the turned picture back to the unit square of the source.
    auto toSource = [&](double u, double v, double& su, double& sv) {
        if (e.mirror) u = 1 - u;
        switch (e.turns & 3) {
            case 0: su = u; sv = v; break;
            case 1: su = v; sv = 1 - u; break;
            case 2: su = 1 - u; sv = 1 - v; break;
            default: su = 1 - v; sv = u; break;
        }
    };
    auto at = [&](double x, double y, double& sx, double& sy) {
        double u = e.cx + ((x + 0.5) / size - 0.5) * side / W, v = e.cy + ((y + 0.5) / size - 0.5) * side / H;
        toSource(u, v, sx, sy);
        sx = sx * img.w - 0.5;
        sy = sy * img.h - 0.5;
    };
    double x0, y0, x1, y1, x2, y2;
    at(0, 0, x0, y0);
    at(1, 0, x1, y1);
    at(0, 1, x2, y2);
    auto fx = [](double v) { return int64_t(std::llround(v * 65536)); };
    return {&img, fx(x0), fx(y0), fx(x1 - x0), fx(y1 - y0), fx(x2 - x0), fx(y2 - y0)};
}

// Bilinear, premultiplied. Returns 0 outside the picture.
inline Pixel sample(const Image& im, int64_t sx, int64_t sy) {
    int x = int(sx >> 16), y = int(sy >> 16);
    int fx = int((sx >> 8) & 255), fy = int((sy >> 8) & 255);
    if (x >= 0 && y >= 0 && x + 1 < im.w && y + 1 < im.h) {
        const Pixel* r = im.px.data() + size_t(y) * im.w + x;
        const __m128i zero = _mm_setzero_si128();
        __m128i a = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(r)), zero);
        __m128i b = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(r + im.w)), zero);
        __m128i v = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(a, _mm_set1_epi16(short(256 - fy))),
                                                 _mm_mullo_epi16(b, _mm_set1_epi16(short(fy)))), 8);
        const __m128i wx = _mm_unpacklo_epi64(_mm_set1_epi16(short(256 - fx)), _mm_set1_epi16(short(fx)));
        v = _mm_mullo_epi16(v, wx);
        v = _mm_srli_epi16(_mm_add_epi16(v, _mm_srli_si128(v, 8)), 8);
        return Pixel(_mm_cvtsi128_si32(_mm_packus_epi16(v, zero)));
    }
    // At the rim: inside the picture's outer half pixel use the nearest pixels, beyond it nothing.
    const int64_t half = 0x8000, slack = 1024;
    const int64_t xmax = (int64_t(im.w) << 16) - half, ymax = (int64_t(im.h) << 16) - half;
    if (sx < -half - slack || sy < -half - slack || sx > xmax + slack || sy > ymax + slack) return 0;
    sx = std::clamp<int64_t>(sx, 0, int64_t(im.w - 1) << 16);
    sy = std::clamp<int64_t>(sy, 0, int64_t(im.h - 1) << 16);
    x = int(sx >> 16); y = int(sy >> 16);
    fx = int((sx >> 8) & 255); fy = int((sy >> 8) & 255);
    int acc[4] = {0, 0, 0, 0};
    for (int j = 0; j < 2; j++)
        for (int i = 0; i < 2; i++) {
            int wt = (i ? fx : 256 - fx) * (j ? fy : 256 - fy);
            Pixel p = im.row(std::min(y + j, im.h - 1))[std::min(x + i, im.w - 1)];
            acc[0] += alphaOf(p) * wt; acc[1] += redOf(p) * wt; acc[2] += greenOf(p) * wt; acc[3] += blueOf(p) * wt;
        }
    return argb(acc[0] >> 16, acc[1] >> 16, acc[2] >> 16, acc[3] >> 16);
}

struct Tone {
    uint8_t lut[256];
    int sat;  // 256 = unchanged
    bool identity;
    explicit Tone(const Edit& e) {
        double c = e.contrast < 0 ? 1 + e.contrast / 125.0 : 1 + e.contrast / 60.0;
        for (int i = 0; i < 256; i++)
            lut[i] = uint8_t(std::clamp(int(std::lround((i - 128) * c + 128 + e.brightness * 1.1)), 0, 255));
        double s = e.blackWhite ? 0 : e.saturation < 0 ? 1 + e.saturation / 100.0 : 1 + e.saturation / 66.0;
        sat = int(std::lround(s * 256));
        identity = sat == 256 && !e.brightness && !e.contrast;
    }
    void apply(int& r, int& g, int& b) const {
        if (identity) return;
        r = lut[r]; g = lut[g]; b = lut[b];
        if (sat != 256) {
            int y = (r * 54 + g * 183 + b * 19) >> 8;
            r = std::clamp(y + (((r - y) * sat) >> 8), 0, 255);
            g = std::clamp(y + (((g - y) * sat) >> 8), 0, 255);
            b = std::clamp(y + (((b - y) * sat) >> 8), 0, 255);
        }
    }
};

// How much of a pixel lies inside the shape, 0..255.
int coverage(Shape s, int size, int x, int y) {
    if (s == Shape::Square) return 255;
    double c = size / 2.0, r = s == Shape::Circle ? c : size * 0.22;
    double dx = std::fabs(x + 0.5 - c) - (c - r), dy = std::fabs(y + 0.5 - c) - (c - r);
    if (dx <= 0 || dy <= 0) return 255;  // only the corners are round
    return std::clamp(int((r - std::sqrt(dx * dx + dy * dy) + 0.5) * 255), 0, 255);
}

inline int mix(int a, int b, int t) { return a + ((b - a) * t + 127) / 255; }

}  // namespace

void renderEditing(const Mips& m, const Edit& e, int size, int y0, int y1, Pixel* out) {
    Sampler s = makeSampler(m, e, size);
    Tone tone(e);
    Pixel bg = kBackdrops[e.backdrop].color;
    for (int y = y0; y < y1; y++) {
        Pixel* o = out + size_t(y) * size;
        int64_t sx = s.ox + s.dyx * y, sy = s.oy + s.dyy * y;
        for (int x = 0; x < size; x++, sx += s.dxx, sy += s.dxy) {
            Pixel p = sample(*s.img, sx, sy);
            int a = alphaOf(p), r = redOf(p), g = greenOf(p), b = blueOf(p);
            if (a == 255) {
                tone.apply(r, g, b);
            } else {
                Pixel under = bg ? bg : ((x / 20 + y / 20) & 1) ? 0xFF3A5358 : 0xFF314A4F;
                if (a) {
                    r = std::min(255, r * 255 / a); g = std::min(255, g * 255 / a); b = std::min(255, b * 255 / a);
                    tone.apply(r, g, b);
                }
                r = mix(redOf(under), r, a); g = mix(greenOf(under), g, a); b = mix(blueOf(under), b, a);
            }
            int c = coverage(e.shape, size, x, y);
            if (c != 255) {  // outside: mostly the room's own colour
                int t = (255 - c) * 200 / 255;
                r = mix(r, 0x1B, t); g = mix(g, 0x2E, t); b = mix(b, 0x33, t);
            }
            o[x] = argb(255, r, g, b);
        }
    }
}

namespace {
// Gives fully transparent pixels the colour of a visible neighbour, so that
// compression and scaling on the console don't pull in a dark fringe.
void bleed(Image& im) {
    std::vector<uint8_t> known(im.px.size());
    for (size_t i = 0; i < known.size(); i++) known[i] = alphaOf(im.px[i]) > 0;
    for (int pass = 0; pass < 6; pass++) {
        std::vector<uint8_t> next = known;
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                size_t i = size_t(y) * im.w + x;
                if (known[i]) continue;
                int r = 0, g = 0, b = 0, n = 0;
                auto take = [&](int xx, int yy) {
                    if (xx < 0 || yy < 0 || xx >= im.w || yy >= im.h) return;
                    size_t k = size_t(yy) * im.w + xx;
                    if (!known[k]) return;
                    r += redOf(im.px[k]); g += greenOf(im.px[k]); b += blueOf(im.px[k]); n++;
                };
                take(x - 1, y); take(x + 1, y); take(x, y - 1); take(x, y + 1);
                if (n) { im.px[i] = argb(0, r / n, g / n, b / n); next[i] = 1; }
            }
        known.swap(next);
    }
}
}  // namespace

Image renderAvatar(const Mips& m, const Edit& e, int size) {
    int big = size * 2;  // drawn at twice the size, then averaged down
    Image im(big, big);
    Sampler s = makeSampler(m, e, big);
    Tone tone(e);
    Pixel bg = kBackdrops[e.backdrop].color;
    for (int y = 0; y < big; y++) {
        Pixel* o = im.row(y);
        int64_t sx = s.ox + s.dyx * y, sy = s.oy + s.dyy * y;
        for (int x = 0; x < big; x++, sx += s.dxx, sy += s.dxy) {
            Pixel p = sample(*s.img, sx, sy);
            int a = alphaOf(p), r = redOf(p), g = greenOf(p), b = blueOf(p);
            if (a && a < 255) {
                r = std::min(255, r * 255 / a); g = std::min(255, g * 255 / a); b = std::min(255, b * 255 / a);
            }
            if (a) tone.apply(r, g, b);
            if (bg && a < 255) {
                r = mix(redOf(bg), r, a); g = mix(greenOf(bg), g, a); b = mix(blueOf(bg), b, a);
                a = 255;
            }
            o[x] = argb(a * coverage(e.shape, big, x, y) / 255, r, g, b);
        }
    }
    im.updateOpaque();
    Image out = halve(im);
    out.updateOpaque();
    if (!out.opaque) bleed(out);
    return out;
}

}  // namespace av
