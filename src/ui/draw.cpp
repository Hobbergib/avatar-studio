#include "draw.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <emmintrin.h>

namespace av {

// ---- Recording -------------------------------------------------------------

static uint64_t stir(uint64_t h, uint64_t v) {
    h ^= v + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
    return h * 0xff51afd7ed558ccdull;
}

void Frame::clear() {
    cmds_.clear();
    clips_.assign(1, {0, 0, kScreenW, kScreenH});
    levels_.assign(1, {0, 0, 1, 1});
}

void Frame::push(int dx, int dy, float opacity) {
    const Level l = levels_.back();
    levels_.push_back({l.dx + dx, l.dy + dy, l.base * l.own * opacity, 1});
}
void Frame::pop() { if (levels_.size() > 1) levels_.pop_back(); }

static void shift(Frame::Cmd& c, int dx, int dy) {
    c.box.x += dx; c.box.y += dy;
    if (c.kind != Frame::Kind::Line && c.kind != Frame::Kind::Text) return;
    c.p[0] += float(dx); c.p[1] += float(dy);
    if (c.kind == Frame::Kind::Line) { c.p[2] += float(dx); c.p[3] += float(dy); }
}

Frame::Strip Frame::since(size_t mark) const {
    const Level& l = levels_.back();
    return {std::vector<Cmd>(cmds_.begin() + long(mark), cmds_.end()), l.dx, l.dy, l.base * l.own};
}

void Frame::replay(const Strip& s, int dx, int dy, float opacity) {
    const Level& l = levels_.back();
    dx += l.dx - s.dx;
    dy += l.dy - s.dy;
    const float k = opacity * l.base * l.own / std::max(s.base, 0.004f);
    for (Cmd c : s.cmds) {
        shift(c, dx, dy);
        c.clip.x += dx; c.clip.y += dy;
        c.clip = intersect(c.clip, clips_.back());
        c.alpha = std::clamp(int(float(c.alpha) * k + 0.5f), 0, 255);
        seal(std::move(c));
    }
}

void Frame::add(Cmd c) {
    const Level& l = levels_.back();
    shift(c, l.dx, l.dy);
    c.clip = intersect(c.box, clips_.back());
    c.alpha = std::clamp(int(l.base * l.own * 255 + 0.5f), 0, 255);
    seal(std::move(c));
}

void Frame::seal(Cmd c) {
    if (c.clip.empty() || !c.alpha) return;
    uint64_t h = uint64_t(c.kind) + 1;
    for (int v : {c.box.x, c.box.y, c.box.w, c.box.h, c.clip.x, c.clip.y, c.clip.w, c.clip.h, c.radius, c.thick, c.alpha})
        h = stir(h, uint32_t(v));
    h = stir(h, c.color);
    for (float v : c.p) { uint32_t b; memcpy(&b, &v, 4); h = stir(h, b); }
    if (c.img) h = stir(h, c.img->id);
    if (c.run) h = stir(h, c.run->id);
    c.hash = h;
    cmds_.push_back(std::move(c));
}

void Frame::image(const ImagePtr& img, int x, int y, int radius) {
    if (!img || img->empty()) return;
    Cmd c;
    c.kind = Kind::Image;
    c.box = {x, y, img->w, img->h};
    c.radius = radius;
    c.img = img;
    add(std::move(c));
}
void Frame::fill(const Rect& r, Pixel color, int radius) {
    Cmd c;
    c.kind = Kind::Fill;
    c.box = r;
    c.color = color;
    c.radius = std::min(radius, std::min(r.w, r.h) / 2);
    add(std::move(c));
}
void Frame::stroke(const Rect& r, Pixel color, int radius, int thickness) {
    Cmd c;
    c.kind = Kind::Stroke;
    c.box = r;
    c.color = color;
    c.radius = std::min(radius, std::min(r.w, r.h) / 2);
    c.thick = thickness;
    add(std::move(c));
}
void Frame::line(float x0, float y0, float x1, float y1, float t, Pixel color) {
    Cmd c;
    c.kind = Kind::Line;
    int l = int(std::floor(std::min(x0, x1) - t)), u = int(std::floor(std::min(y0, y1) - t));
    c.box = {l, u, int(std::ceil(std::max(x0, x1) + t)) - l, int(std::ceil(std::max(y0, y1) + t)) - u};
    c.color = color;
    c.p[0] = x0; c.p[1] = y0; c.p[2] = x1; c.p[3] = y1; c.p[4] = t;
    add(std::move(c));
}
int Frame::text(Face f, int size, int x, int baseline, const std::string& s, Pixel color) {
    auto run = fonts.layout(f, size, s);
    if (!run->items.empty()) {
        Cmd c;
        c.kind = Kind::Text;
        c.box = {x + run->left, baseline + run->top, run->right - run->left, run->bottom - run->top};
        c.p[0] = float(x);
        c.p[1] = float(baseline);
        c.color = color;
        c.run = run;
        add(std::move(c));
    }
    return run->width;
}
void Frame::pushClip(const Rect& r) {
    const Level& l = levels_.back();
    clips_.push_back(intersect({r.x + l.dx, r.y + l.dy, r.w, r.h}, clips_.back()));
}
void Frame::popClip() { if (clips_.size() > 1) clips_.pop_back(); }

// ---- Painting --------------------------------------------------------------

namespace {

inline Pixel over(Pixel d, Pixel s, uint32_t a) {  // a: 0..256
    uint32_t rb = d & 0xFF00FF, g = d & 0x00FF00;
    rb += (((s & 0xFF00FF) - rb) * a) >> 8;
    g += (((s & 0x00FF00) - g) * a) >> 8;
    return 0xFF000000u | (rb & 0xFF00FF) | (g & 0x00FF00);
}
inline uint32_t to256(uint32_t a) { return a + (a >> 7); }

void span(Pixel* d, int n, Pixel color, uint32_t a) {
    if (a >= 256) { std::fill_n(d, n, color | 0xFF000000u); return; }
    if (!a) return;
    const __m128i zero = _mm_setzero_si128();
    const __m128i s = _mm_mullo_epi16(_mm_unpacklo_epi8(_mm_set1_epi32(int(color)), zero), _mm_set1_epi16(short(a)));
    const __m128i ia = _mm_set1_epi16(short(256 - a)), full = _mm_set1_epi32(int(0xFF000000u));
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        __m128i p = _mm_loadu_si128(reinterpret_cast<__m128i*>(d + i));
        __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, zero), ia), s), 8);
        __m128i hi = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, zero), ia), s), 8);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(d + i), _mm_or_si128(_mm_packus_epi16(lo, hi), full));
    }
    for (; i < n; i++) d[i] = over(d[i], color, a);
}

// Blends a row of pixels, each by its own alpha times `a` (0..256).
void blendRow(Pixel* d, const Pixel* s, int n, uint32_t a, bool opaque) {
    const __m128i zero = _mm_setzero_si128(), full = _mm_set1_epi32(int(0xFF000000u)), k256 = _mm_set1_epi16(256);
    const __m128i whole = _mm_set1_epi16(short(a));
    int i = 0;
    for (; i + 4 <= n; i += 4) {
        const __m128i p = _mm_loadu_si128(reinterpret_cast<const __m128i*>(d + i)), q = _mm_loadu_si128(reinterpret_cast<const __m128i*>(s + i));
        __m128i wl = whole, wh = whole;
        if (!opaque) {
            __m128i al = _mm_srli_epi32(q, 24);
            al = _mm_add_epi32(al, _mm_srli_epi32(al, 7));          // 0..256
            al = _mm_or_si128(al, _mm_slli_epi32(al, 16));
            wl = _mm_unpacklo_epi32(al, al);
            wh = _mm_unpackhi_epi32(al, al);
            if (a < 256) { wl = _mm_srli_epi16(_mm_mullo_epi16(wl, whole), 8); wh = _mm_srli_epi16(_mm_mullo_epi16(wh, whole), 8); }
        }
        const __m128i lo = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpacklo_epi8(p, zero), _mm_sub_epi16(k256, wl)), _mm_mullo_epi16(_mm_unpacklo_epi8(q, zero), wl)), 8);
        const __m128i hi = _mm_srli_epi16(_mm_add_epi16(_mm_mullo_epi16(_mm_unpackhi_epi8(p, zero), _mm_sub_epi16(k256, wh)), _mm_mullo_epi16(_mm_unpackhi_epi8(q, zero), wh)), 8);
        _mm_storeu_si128(reinterpret_cast<__m128i*>(d + i), _mm_or_si128(_mm_packus_epi16(lo, hi), full));
    }
    for (; i < n; i++) d[i] = over(d[i], s[i], opaque ? a : (to256(s[i] >> 24) * a) >> 8);
}

// Distance from a pixel centre to the edge of a rounded box; negative inside.
inline float boxDistance(float px, float py, float hw, float hh, float r) {
    float qx = std::fabs(px) - (hw - r), qy = std::fabs(py) - (hh - r);
    float ox = std::max(qx, 0.0f), oy = std::max(qy, 0.0f);
    return std::sqrt(ox * ox + oy * oy) + std::min(std::max(qx, qy), 0.0f) - r;
}
inline uint32_t edge(float d) { return uint32_t(std::clamp(0.5f - d, 0.0f, 1.0f) * 256.0f + 0.5f); }

}  // namespace

Renderer::Renderer(Pool& p)
    : pool_(p), canvas_(size_t(kScreenW) * kScreenH, 0xFF000000u), old_(size_t(kCols * kRows), 0),
      now_(size_t(kCols * kRows), 0), bins_(size_t(kCols * kRows)) {}

const std::vector<int>& Renderer::paint(const Frame& f) {
    for (size_t i = 0; i < now_.size(); i++) { now_[i] = 1; bins_[i].clear(); }
    for (size_t k = 0; k < f.cmds_.size(); k++) {
        const Rect& r = f.cmds_[k].clip;
        for (int ty = r.y / kTileH; ty <= (r.bottom() - 1) / kTileH; ty++)
            for (int tx = r.x / kTileW; tx <= (r.right() - 1) / kTileW; tx++) {
                size_t i = size_t(ty * kCols + tx);
                now_[i] = stir(now_[i], f.cmds_[k].hash);
                bins_[i].push_back(int(k));
            }
    }
    changed_.clear();
    for (size_t i = 0; i < now_.size(); i++)
        if (now_[i] != old_[i]) changed_.push_back(int(i));
    pool_.run(int(changed_.size()), [&](int i) { paintTile(f, changed_[size_t(i)]); });
    old_ = now_;
    return changed_;
}

void Renderer::paintTile(const Frame& f, int tile) {
    const Rect tr = tileRect(tile);
    for (int k : bins_[size_t(tile)]) {
        const Frame::Cmd& c = f.cmds_[size_t(k)];
        const Rect r = intersect(c.clip, tr);
        const uint32_t alpha = to256(uint32_t(c.alpha));
        const float hw = float(c.box.w) / 2, hh = float(c.box.h) / 2;
        const float cx = float(c.box.x) + hw, cy = float(c.box.y) + hh;
        for (int y = r.y; y < r.bottom(); y++) {
            Pixel* d = canvas_.data() + size_t(y) * kScreenW;
            // On this row, the columns [solid0, solid1) need no edge maths.
            auto solid = [&](int radius, int& a, int& b) {
                bool corner = y < c.box.y + radius || y >= c.box.bottom() - radius;
                a = std::clamp(corner ? c.box.x + radius : c.box.x, r.x, r.right());
                b = std::clamp(corner ? c.box.right() - radius : c.box.right(), a, r.right());
            };
            switch (c.kind) {
                case Frame::Kind::Image: {
                    const Pixel* s = c.img->row(y - c.box.y) - c.box.x;
                    int a, b;
                    solid(c.radius, a, b);
                    if (alpha == 256 && c.img->opaque) {
                        memcpy(d + a, s + a, size_t(b - a) * 4);
                    } else {
                        blendRow(d + a, s + a, b - a, alpha, c.img->opaque);
                    }
                    for (int side = 0; side < 2; side++)
                        for (int x = side ? b : r.x; x < (side ? r.right() : a); x++) {
                            uint32_t e = edge(boxDistance(float(x) + 0.5f - cx, float(y) + 0.5f - cy, hw, hh, float(c.radius)));
                            d[x] = over(d[x], s[x], (((to256(s[x] >> 24) * alpha) >> 8) * e) >> 8);
                        }
                    break;
                }
                case Frame::Kind::Fill: {
                    uint32_t ca = (to256(c.color >> 24) * alpha) >> 8;
                    int a, b;
                    solid(c.radius, a, b);
                    span(d + a, b - a, c.color, ca);
                    for (int side = 0; side < 2; side++)
                        for (int x = side ? b : r.x; x < (side ? r.right() : a); x++)
                            d[x] = over(d[x], c.color, (ca * edge(boxDistance(float(x) + 0.5f - cx, float(y) + 0.5f - cy, hw, hh, float(c.radius)))) >> 8);
                    break;
                }
                case Frame::Kind::Stroke: {
                    uint32_t ca = (to256(c.color >> 24) * alpha) >> 8;
                    int band = std::max(c.radius, c.thick) + 1;
                    bool middle = y >= c.box.y + band && y < c.box.bottom() - band;
                    for (int x = r.x; x < r.right(); x++) {
                        if (middle && x == std::max(r.x, c.box.x + c.thick)) {  // hollow part
                            x = std::max(x, std::min(r.right(), c.box.right() - c.thick));
                            if (x >= r.right()) break;
                        }
                        float dist = boxDistance(float(x) + 0.5f - cx, float(y) + 0.5f - cy, hw, hh, float(c.radius));
                        uint32_t e = std::min(edge(dist), 256 - edge(dist + float(c.thick)));
                        if (e) d[x] = over(d[x], c.color, (ca * e) >> 8);
                    }
                    break;
                }
                case Frame::Kind::Line: {
                    uint32_t ca = (to256(c.color >> 24) * alpha) >> 8;
                    float vx = c.p[2] - c.p[0], vy = c.p[3] - c.p[1], len2 = std::max(vx * vx + vy * vy, 1e-6f);
                    for (int x = r.x; x < r.right(); x++) {
                        float px = float(x) + 0.5f - c.p[0], py = float(y) + 0.5f - c.p[1];
                        float t = std::clamp((px * vx + py * vy) / len2, 0.0f, 1.0f);
                        float dx = px - vx * t, dy = py - vy * t;
                        uint32_t e = edge(std::sqrt(dx * dx + dy * dy) - c.p[4] / 2);
                        if (e) d[x] = over(d[x], c.color, (ca * e) >> 8);
                    }
                    break;
                }
                case Frame::Kind::Text: {
                    uint32_t ca = (to256(c.color >> 24) * alpha) >> 8;
                    int ox = int(c.p[0]), base = int(c.p[1]);
                    for (const Run::Item& it : c.run->items) {
                        const Glyph& g = *it.g;
                        int gy = y - (base + g.top), gx = ox + it.x + g.left;
                        if (gy < 0 || gy >= g.h || gx >= r.right() || gx + g.w <= r.x) continue;
                        const uint8_t* s = g.a.data() + size_t(gy) * g.w - gx;
                        for (int x = std::max(gx, r.x), e = std::min(gx + g.w, r.right()); x < e; x++)
                            if (s[x]) d[x] = over(d[x], c.color, (to256(s[x]) * ca) >> 8);
                    }
                    break;
                }
            }
        }
    }
}

}  // namespace av
