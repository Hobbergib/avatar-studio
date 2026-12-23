// Puts the layers of an avatar together, a row at a time.
#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>

#include "edit.h"

namespace av {
namespace {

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
    Pixel apply(Pixel p) const {  // premultiplied in and out
        const int a = alphaOf(p);
        if (!a) return p;
        int r = redOf(p), g = greenOf(p), b = blueOf(p);
        if (a < 255) { r = std::min(255, r * 255 / a); g = std::min(255, g * 255 / a); b = std::min(255, b * 255 / a); }
        r = lut[r]; g = lut[g]; b = lut[b];
        if (sat != 256) {
            int y = (r * 54 + g * 183 + b * 19) >> 8;
            r = std::clamp(y + (((r - y) * sat) >> 8), 0, 255);
            g = std::clamp(y + (((g - y) * sat) >> 8), 0, 255);
            b = std::clamp(y + (((b - y) * sat) >> 8), 0, 255);
        }
        if (a < 255) { r = (r * a + 127) / 255; g = (g * a + 127) / 255; b = (b * a + 127) / 255; }
        return argb(a, r, g, b);
    }
};

inline __m128i wide(Pixel p) { return _mm_unpacklo_epi8(_mm_cvtsi32_si128(int(p)), _mm_setzero_si128()); }
inline Pixel narrow(__m128i v) { return Pixel(_mm_cvtsi128_si32(_mm_packus_epi16(v, v))); }

// Between four neighbours: r points at the upper left one, `below` is the next row.
inline __m128i between(const Pixel* r, const Pixel* below, int fx, int fy) {
    const __m128i zero = _mm_setzero_si128(), round = _mm_set1_epi16(128);
    const __m128i a = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(r)), zero);
    const __m128i b = _mm_unpacklo_epi8(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(below)), zero);
    __m128i v = _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(_mm_mullo_epi16(a, _mm_set1_epi16(short(256 - fy))), _mm_mullo_epi16(b, _mm_set1_epi16(short(fy)))), round), 8);
    v = _mm_mullo_epi16(v, _mm_unpacklo_epi64(_mm_set1_epi16(short(256 - fx)), _mm_set1_epi16(short(fx))));
    return _mm_srli_epi16(_mm_add_epi16(_mm_add_epi16(v, _mm_srli_si128(v, 8)), round), 8);
}

// Lays colour v over a pixel. k is its strength, 0..256.
inline void lay(Pixel& d, __m128i v, int k) {
    const __m128i round = _mm_set1_epi16(128);
    if (k < 256) v = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(v, _mm_set1_epi16(short(k))), round), 8);
    const int a = _mm_extract_epi16(v, 3);
    if (a >= 255) { d = narrow(v); return; }
    if (!a) return;
    const __m128i under = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(wide(d), _mm_set1_epi16(short(256 - (a + (a >> 7))))), round), 8);
    d = narrow(_mm_add_epi16(under, v));
}

// A picture or drawing laid over the avatar: where each output pixel falls in it.
struct Plane {
    const Image* img = nullptr;
    const Ink* ink = nullptr;
    int w = 0, h = 0;
    static constexpr int kBits = 24;  // after the point
    static constexpr int64_t kOne = int64_t(1) << kBits, kHalf = kOne / 2;
    int64_t ox = 0, oy = 0, dxx = 0, dxy = 0, dyx = 0, dyy = 0;  // whole numbers are pixel centres
    float grow = 1;      // output pixels per source pixel
    int strength = 256;
    const Tone* tone = nullptr;

    // How much an output pixel takes from each of three neighbours in a row,
    // when it is up to two of them wide. All of it is 65535.
    struct Share { int first; uint16_t of[4]; };
    std::vector<Share> columns;
    std::vector<uint64_t> mixed;  // 16 bits a channel

    static int part(int64_t v) { return int(v >> (kBits - 8)) & 255; }  // after the point, in 256ths
    static Share share(int64_t centre, int64_t step) {
        const int64_t wide = std::clamp(std::abs(step), kOne, 2 * kOne), from = centre + kHalf - wide / 2;
        const int64_t a = std::min(kOne - (from & (kOne - 1)), wide), b = std::min(wide - a, kOne);
        const auto of = [&](int64_t v) { return uint16_t(v * 65535 / wide); };
        return {int(from >> kBits), {of(a), of(b), of(wide - a - b), 0}};
    }

    // Where output (x, y) falls, given for three points of an exact map.
    template <class Map> void aim(const Map& at) {
        double x0, y0, x1, y1, x2, y2;
        at(0, 0, x0, y0); at(1, 0, x1, y1); at(0, 1, x2, y2);
        const auto fx = [](double v) { return int64_t(std::llround(v * double(kOne))); };
        ox = fx(x0); oy = fx(y0); dxx = fx(x1 - x0); dxy = fx(y1 - y0); dyx = fx(x2 - x0); dyy = fx(y2 - y0);
    }

    // The columns of [a, b) where lo <= start + x * step <= hi.
    static void within(int64_t start, int64_t step, int64_t lo, int64_t hi, int& a, int& b) {
        if (!step) { if (start < lo || start > hi) b = a; return; }
        double p = double(lo - start) / double(step), q = double(hi - start) / double(step);
        if (p > q) std::swap(p, q);
        a = std::max(a, int(std::clamp(std::ceil(p), -1e8, 1e8)));
        b = std::max(a, std::min(b, int(std::clamp(std::floor(q), -1e8, 1e8)) + 1));
    }

    void four(int x, int y, Pixel out[4]) const {
        for (int k = 0; k < 4; k++) {
            const int xx = std::clamp(x + (k & 1), 0, w - 1), yy = std::clamp(y + (k >> 1), 0, h - 1);
            out[k] = img ? img->row(yy)[xx] : ink->get(xx, yy);
        }
    }

    void put(Pixel& d, __m128i v, int k) const {
        if (tone) v = wide(tone->apply(narrow(v)));
        lay(d, v, k);
    }

    void row(int y, int x0, int x1, Pixel* out) {
        const int64_t rx = ox + dyx * y, ry = oy + dyy * y;
        // Shown smaller at an angle, four samples a pixel leave nothing out.
        const bool soft = img && grow < 0.98f;
        const int64_t apart = soft ? (std::abs(dxx) + std::abs(dxy)) / 4 : 0;
        // Outside [a, b) there is nothing; inside [c, d) no edge is near.
        const int64_t margin = int64_t(double(kHalf) / grow), rim = kHalf + margin, full = margin - kHalf;
        int a = x0, b = x1;
        within(rx, dxx, -rim, (w - 1) * kOne + rim, a, b);
        within(ry, dxy, -rim, (h - 1) * kOne + rim, a, b);
        if (a >= b) return;
        int c = a, d = b;
        const int64_t in = std::max<int64_t>(0, full - kOne / 128) + apart;
        within(rx, dxx, in, (w - 1) * kOne - std::max<int64_t>(1, in), c, d);
        within(ry, dxy, in, (h - 1) * kOne - std::max<int64_t>(1, in), c, d);
        if (c >= d) c = d = b;
        const auto strengthAt = [&](int x) {
            const auto depth = [](int64_t s, int n) { return float(std::min(s + kHalf, n * kOne - kHalf - s)) / float(kOne); };
            const float cover = std::clamp(std::min(depth(rx + dxx * x, w), depth(ry + dxy * x, h)) * grow + 0.52f, 0.0f, 1.0f);
            return int(float(strength) * cover + 0.5f);
        };
        if (img && ((!dxy && !dyx) || (!dxx && !dyy))) {
            average(y, x0, x1, a, b);
            for (int x = a; x < b; x++) {
                const Share& s = columns[size_t(x - x0)];
                const uint64_t* m = mixed.data() + (s.first - firstMixed);
                const __m128i of = _mm_loadl_epi64(reinterpret_cast<const __m128i*>(s.of));
                __m128i v = _mm_mulhi_epu16(_mm_loadu_si128(reinterpret_cast<const __m128i*>(m)), _mm_unpacklo_epi64(_mm_shufflelo_epi16(of, 0), _mm_shufflelo_epi16(of, 0x55)));
                v = _mm_add_epi16(_mm_add_epi16(v, _mm_srli_si128(v, 8)), _mm_mulhi_epu16(_mm_loadl_epi64(reinterpret_cast<const __m128i*>(m + 2)), _mm_shufflelo_epi16(of, 0xAA)));
                put(out[x - x0], _mm_srli_epi16(_mm_add_epi16(v, _mm_set1_epi16(128)), 8), x >= c && x < d ? strength : strengthAt(x));
            }
            return;
        }
        const auto sampled = [&](const auto& at, int64_t sx, int64_t sy) {
            if (!soft) return at(sx, sy);
            const int64_t ax = (dxx + dyx) / 4, ay = (dxy + dyy) / 4, bx = (dxx - dyx) / 4, by = (dxy - dyy) / 4;
            const __m128i sum = _mm_add_epi16(_mm_add_epi16(at(sx + ax, sy + ay), at(sx - ax, sy - ay)), _mm_add_epi16(at(sx + bx, sy + by), at(sx - bx, sy - by)));
            return _mm_srli_epi16(_mm_add_epi16(sum, _mm_set1_epi16(2)), 2);
        };
        const auto edge = [&](int from, int to) {
            for (int x = from; x < to; x++) {
                const int k = strengthAt(x);
                if (k <= 0) continue;
                put(out[x - x0], sampled([&](int64_t sx, int64_t sy) {
                    const int64_t px = std::clamp<int64_t>(sx, 0, (w - 1) * kOne), py = std::clamp<int64_t>(sy, 0, (h - 1) * kOne);
                    Pixel p[4];
                    four(int(px >> kBits), int(py >> kBits), p);
                    return between(p, p + 2, part(px), part(py));
                }, rx + dxx * x, ry + dxy * x), k);
            }
        };
        edge(a, c);
        int64_t sx = rx + dxx * c, sy = ry + dxy * c;
        if (img) {
            const Pixel* base = img->px.data();
            for (int x = c; x < d; x++, sx += dxx, sy += dxy) {
                put(out[x - x0], sampled([&](int64_t px, int64_t py) {
                    const Pixel* r = base + (py >> kBits) * w + (px >> kBits);
                    return between(r, r + w, part(px), part(py));
                }, sx, sy), strength);
            }
        } else {
            for (int x = c; x < d; x++, sx += dxx, sy += dxy) {
                const int ix = int(sx >> kBits), iy = int(sy >> kBits), u = ix % Ink::kTile, v = iy % Ink::kTile;
                if (u < Ink::kTile - 1 && v < Ink::kTile - 1) {
                    const Pixel* t = ink->tile(iy / Ink::kTile * Ink::kTiles + ix / Ink::kTile);
                    if (!t) continue;
                    t += v * Ink::kTile + u;
                    if (!(t[0] | t[1] | t[Ink::kTile] | t[Ink::kTile + 1])) continue;
                    put(out[x - x0], between(t, t + Ink::kTile, part(sx), part(sy)), strength);
                } else {
                    Pixel p[4];
                    four(ix, iy, p);
                    put(out[x - x0], between(p, p + 2, part(sx), part(sy)), strength);
                }
            }
        }
        edge(d, b);
    }

private:
    int firstMixed = 0;

    // For rows that run along the picture's own rows or columns: mixes the up
    // to three of those that output row y covers into one, for columns a to b.
    void average(int y, int x0, int x1, int a, int b) {
        const bool upright = dxx != 0;
        const int64_t step = upright ? dxx : dxy, start = upright ? ox : oy;
        const Share s = share(upright ? oy + dyy * y : ox + dyx * y, upright ? dyy : dyx);
        if (columns.empty()) for (int x = x0; x < x1; x++) columns.push_back(share(start + step * x, step));
        const int p = columns[size_t(a - x0)].first, q = columns[size_t(b - 1 - x0)].first, last = std::max(p, q) + 2;
        firstMixed = std::min(p, q);
        mixed.resize(size_t(last - firstMixed) + 2);  // the last may be written as one of two
        const int length = upright ? w : h, lines = upright ? h : w;
        const ptrdiff_t next = upright ? 1 : w, over = upright ? w : 1;
        const Pixel* line[3];
        __m128i part[3];
        int count = 0;
        for (int k = 0; k < 3; k++) {
            if (!s.of[k]) continue;
            line[count] = img->px.data() + std::clamp(s.first + k, 0, lines - 1) * over;
            part[count++] = _mm_set1_epi16(short(s.of[k]));
        }
        // One pixel, or two side by side.
        const auto mix = [&](int i, auto load) {
            __m128i v = _mm_setzero_si128();
            for (int k = 0; k < count; k++) v = _mm_add_epi16(v, _mm_mulhi_epu16(_mm_unpacklo_epi8(_mm_setzero_si128(), load(line[k] + std::clamp(i, 0, length - 1) * next)), part[k]));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(mixed.data() + (i - firstMixed)), v);
        };
        const auto one = [](const Pixel* p) { return _mm_cvtsi32_si128(int(*p)); };
        const auto two = [](const Pixel* p) { return _mm_loadl_epi64(reinterpret_cast<const __m128i*>(p)); };
        int i = firstMixed;
        if (upright) {
            for (; i < 0 && i <= last; i++) mix(i, one);
            for (; i + 1 < length && i <= last; i += 2) mix(i, two);
        }
        for (; i <= last; i++) mix(i, one);
    }
};

// Uses the smallest copy that still has enough detail for `step` source pixels per output pixel.
const Image* pick(const Mips& m, double step) {
    size_t lv = 0;
    while (lv + 1 < m.level.size() && step >= 2.0 - 1e-6) { step /= 2; lv++; }
    return &m.level[lv];
}

Plane mainPlane(const Mips& m, const Edit& e, int size) {
    const double W = e.turns & 1 ? m.h() : m.w(), H = e.turns & 1 ? m.w() : m.h();
    const double side = std::min(m.w(), m.h()) / e.zoom;
    const Image* img = pick(m, side / size);
    Plane p;
    p.img = img;
    p.w = img->w; p.h = img->h;
    p.grow = float(size / side * m.w() / img->w);
    p.aim([&](double x, double y, double& sx, double& sy) {
        double u = e.cx + ((x + 0.5) / size - 0.5) * side / W;
        const double v = e.cy + ((y + 0.5) / size - 0.5) * side / H;
        if (e.mirror) u = 1 - u;
        // Unit square of the turned picture back to the unit square of the source.
        switch (e.turns & 3) {
            case 0: sx = u; sy = v; break;
            case 1: sx = v; sy = 1 - u; break;
            case 2: sx = 1 - u; sy = 1 - v; break;
            default: sx = 1 - v; sy = u; break;
        }
        sx = sx * img->w - 0.5;
        sy = sy * img->h - 0.5;
    });
    return p;
}

Plane layerPlane(const Layer& l, int size) {
    const Mips* m = l.cut ? l.cut.get() : l.photo.get();
    const double W = m ? m->w() : Ink::kSide, H = m ? m->h() : Ink::kSide;
    const double scale = std::max(l.size, 1e-6) / std::max(W, H);  // avatars per source pixel
    Plane p;
    if (m) {
        p.img = pick(*m, 1 / (scale * size));
        p.w = p.img->w; p.h = p.img->h;
    } else {
        p.ink = l.ink.get();
        p.w = p.h = Ink::kSide;
    }
    p.grow = float(scale * size * W / p.w);
    p.strength = std::clamp(l.strength, 0, 100) * 256 / 100;
    const double a = l.angle * M_PI / 180, c = std::cos(a), s = std::sin(a);
    p.aim([&](double x, double y, double& sx, double& sy) {
        const double u = (x + 0.5) / size - l.x, v = (y + 0.5) / size - l.y;
        double lx = u * c + v * s;
        const double ly = v * c - u * s;
        if (l.mirror) lx = -lx;
        sx = (lx / scale + W / 2) * p.w / W - 0.5;
        sy = (ly / scale + H / 2) * p.h / H - 0.5;
    });
    return p;
}

Plane scenePlane(const Mips& m, int size) {
    const double side = std::min(m.w(), m.h());
    Plane p;
    p.img = pick(m, side / size);
    p.w = p.img->w; p.h = p.img->h;
    p.grow = 64;  // it always covers everything
    p.aim([&](double x, double y, double& sx, double& sy) {
        sx = (((x + 0.5) / size - 0.5) * side / m.w() + 0.5) * p.w - 0.5;
        sy = (((y + 0.5) / size - 0.5) * side / m.h() + 0.5) * p.h - 0.5;
    });
    return p;
}

// All layers of one Edit at one size.
struct Stack {
    Tone tone;
    Pixel ground;  // a colour behind everything, or 0
    std::vector<Plane> planes;

    Stack(const Mips& m, const Edit& e, int size) : tone(e), ground(e.scene || e.backdrop < 0 || e.backdrop >= kBackdropCount ? 0 : kBackdrops[e.backdrop].color) {
        if (e.scene) planes.push_back(scenePlane(*e.scene, size));
        const int behind = std::clamp(e.depth, 0, int(e.layers.size()));
        const auto add = [&](const Layer& l) {
            if (((l.photo && l.photo->w()) || l.ink) && l.strength > 0 && l.size > 1e-4) planes.push_back(layerPlane(l, size));
        };
        for (int i = 0; i < behind; i++) add(e.layers[size_t(i)]);
        planes.push_back(mainPlane(e.cut ? *e.cut : m, e, size));
        if (!tone.identity) planes.back().tone = &tone;
        for (size_t i = size_t(behind); i < e.layers.size(); i++) add(e.layers[i]);
    }
    Stack(const Stack&) = delete;
    Stack& operator=(const Stack&) = delete;

    void row(int y, int x0, int x1, Pixel* out) {
        std::fill(out, out + (x1 - x0), ground);
        for (Plane& p : planes) p.row(y, x0, x1, out);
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
// The columns of row y that are wholly inside.
void insideOf(Shape s, int size, int y, int& a, int& b) {
    a = 0; b = size;
    if (s == Shape::Square) return;
    const double c = size / 2.0, r = s == Shape::Circle ? c : size * 0.22, dy = std::fabs(y + 0.5 - c) - (c - r);
    if (dy <= 0) return;
    const double half = c - r + std::sqrt(std::max(0.0, (r - 0.5) * (r - 0.5) - dy * dy));
    a = std::clamp(int(std::ceil(c - half + 1)), 0, size);
    b = std::clamp(int(std::floor(c + half - 1)), a, size);
    if (dy > r - 1) a = b = size / 2;
}

inline int mix(int a, int b, int t) { return a + ((b - a) * t + 127) / 255; }

}  // namespace

void renderEditing(const Mips& m, const Edit& e, int size, const Rect& part, Pixel* out, int stride) {
    Stack stack(m, e, size);
    for (int y = part.y; y < part.bottom(); y++, out += stride) {
        stack.row(y, part.x, part.right(), out);
        int a, b;
        insideOf(e.shape, size, y, a, b);
        for (int x = part.x; x < part.right(); x++) {
            Pixel& p = out[x - part.x];
            if (alphaOf(p) < 255) {  // nothing there: a chequered floor
                const Pixel floor = ((x * 38 / size + y * 38 / size) & 1) ? 0xFF3A5358 : 0xFF314A4F;
                const int k = 255 - alphaOf(p);
                p = argb(255, std::min(255, redOf(p) + (redOf(floor) * k + 127) / 255), std::min(255, greenOf(p) + (greenOf(floor) * k + 127) / 255),
                         std::min(255, blueOf(p) + (blueOf(floor) * k + 127) / 255));
            }
            if (x >= a && x < b) continue;
            const int c = coverage(e.shape, size, x, y);
            if (c != 255) {  // outside: mostly the room's own colour
                const int t = (255 - c) * 200 / 255;
                p = argb(255, mix(redOf(p), 0x1B, t), mix(greenOf(p), 0x2E, t), mix(blueOf(p), 0x33, t));
            }
        }
    }
}

namespace {

// To straight alpha, with the shape cut out of it.
void unmultiply(Pixel& p, int cover) {
    const int a = alphaOf(p);
    int r = redOf(p), g = greenOf(p), b = blueOf(p);
    if (a && a < 255) { r = std::min(255, (r * 255 + a / 2) / a); g = std::min(255, (g * 255 + a / 2) / a); b = std::min(255, (b * 255 + a / 2) / a); }
    p = argb((a * cover + 127) / 255, r, g, b);
}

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

std::vector<Image> renderAvatars(const Mips& m, const Edit& e, const std::vector<int>& sizes) {
    // Drawn once at twice the largest size, then reduced.
    int most = 1;
    for (int s : sizes) most = std::max(most, s);
    const int big = std::max(most * 2, 880);
    Image im(big, big);
    Stack stack(m, e, big);
    for (int y = 0; y < big; y++) {
        Pixel* o = im.row(y);
        stack.row(y, 0, big, o);
        for (int x = 0; x < big; x++) unmultiply(o[x], coverage(e.shape, big, x, y));
    }
    im.updateOpaque();
    std::vector<Image> out;
    for (int s : sizes) {
        out.push_back(resize(im, s, s));
        out.back().updateOpaque();
        if (!out.back().opaque) bleed(out.back());
    }
    return out;
}

Image renderAvatar(const Mips& m, const Edit& e, int size) { return std::move(renderAvatars(m, e, {size})[0]); }

Image layerThumb(const Layer& l, int side) {
    Layer q = l;
    q.x = q.y = 0.5;
    q.size = 1;
    q.angle = 0;
    q.strength = 100;
    Image im(side, side);
    if (!q.photo && !q.ink) return im;
    Plane p = layerPlane(q, side);
    for (int y = 0; y < side; y++) {
        p.row(y, 0, side, im.row(y));
        for (int x = 0; x < side; x++) unmultiply(im.row(y)[x], 255);
    }
    im.updateOpaque();
    return im;
}

}  // namespace av
