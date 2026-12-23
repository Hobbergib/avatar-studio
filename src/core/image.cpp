#include "image.h"

#include <algorithm>
#include <cmath>
#include <emmintrin.h>

namespace av {

Rect intersect(const Rect& a, const Rect& b) {
    int x = std::max(a.x, b.x), y = std::max(a.y, b.y);
    return {x, y, std::min(a.right(), b.right()) - x, std::min(a.bottom(), b.bottom()) - y};
}
Rect unite(const Rect& a, const Rect& b) {
    if (a.empty()) return b;
    if (b.empty()) return a;
    int x = std::min(a.x, b.x), y = std::min(a.y, b.y);
    return {x, y, std::max(a.right(), b.right()) - x, std::max(a.bottom(), b.bottom()) - y};
}

Image halve(const Image& s) {
    Image d(std::max(1, s.w / 2), std::max(1, s.h / 2));
    d.opaque = s.opaque;
    for (int y = 0; y < d.h; y++) {
        const Pixel* a = s.row(std::min(y * 2, s.h - 1));
        const Pixel* b = s.row(std::min(y * 2 + 1, s.h - 1));
        Pixel* out = d.row(y);
        for (int x = 0; x < d.w; x++) {
            int x0 = std::min(x * 2, s.w - 1), x1 = std::min(x * 2 + 1, s.w - 1);
            Pixel p[4] = {a[x0], a[x1], b[x0], b[x1]};
            if (s.opaque) {
                uint32_t rb = 0, g = 0;
                for (Pixel q : p) { rb += q & 0xFF00FF; g += (q >> 8) & 0xFF; }
                rb = ((rb + 0x20002) >> 2) & 0xFF00FF;
                g = (g + 2) >> 2;
                out[x] = 0xFF000000u | rb | (g << 8);
            } else {
                int A = 0, R = 0, G = 0, B = 0;
                for (Pixel q : p) {
                    int al = alphaOf(q);
                    A += al; R += redOf(q) * al; G += greenOf(q) * al; B += blueOf(q) * al;
                }
                if (!A) {  // keep a plausible colour under fully transparent pixels
                    out[x] = p[0] & 0xFFFFFF;
                } else {
                    out[x] = argb((A + 2) / 4, (R + A / 2) / A, (G + A / 2) / A, (B + A / 2) / A);
                }
            }
        }
    }
    return d;
}

Image resize(const Image& src, int w, int h) {
    w = std::max(1, w); h = std::max(1, h);
    Image tmp;
    const Image* s = &src;
    while (s->w >= w * 2 && s->h >= h * 2) { tmp = halve(*s); s = &tmp; }

    // Separable triangle filter, wide enough to cover any remaining reduction.
    struct Tap { int first; std::vector<float> weight; };
    auto taps = [](int from, int to) {
        std::vector<Tap> t(to);
        float scale = float(from) / float(to), radius = std::max(1.0f, scale);
        for (int i = 0; i < to; i++) {
            float c = (i + 0.5f) * scale - 0.5f;
            int lo = int(std::ceil(c - radius)), hi = int(std::floor(c + radius));
            lo = std::max(lo, 0); hi = std::min(hi, from - 1);
            float sum = 0;
            t[i].first = lo;
            for (int k = lo; k <= hi; k++) {
                float v = std::max(0.0f, 1.0f - std::fabs(k - c) / radius);
                t[i].weight.push_back(v);
                sum += v;
            }
            if (sum <= 0) { t[i].weight.assign(1, 1.0f); t[i].first = std::clamp(int(c + 0.5f), 0, from - 1); sum = 1; }
            for (float& v : t[i].weight) v /= sum;
        }
        return t;
    };
    auto tx = taps(s->w, w), ty = taps(s->h, h);
    std::vector<float> mid(size_t(w) * s->h * 4);
    for (int y = 0; y < s->h; y++) {
        const Pixel* in = s->row(y);
        float* out = &mid[size_t(y) * w * 4];
        for (int x = 0; x < w; x++, out += 4) {
            float a = 0, r = 0, g = 0, b = 0;
            const Tap& t = tx[x];
            for (size_t k = 0; k < t.weight.size(); k++) {
                Pixel p = in[t.first + int(k)];
                float wa = t.weight[k] * alphaOf(p);
                a += wa; r += wa * redOf(p); g += wa * greenOf(p); b += wa * blueOf(p);
            }
            out[0] = a; out[1] = r; out[2] = g; out[3] = b;
        }
    }
    Image d(w, h);
    d.opaque = s->opaque;
    std::vector<float> acc(size_t(w) * 4);
    for (int y = 0; y < h; y++) {
        std::fill(acc.begin(), acc.end(), 0.0f);
        const Tap& t = ty[y];
        for (size_t k = 0; k < t.weight.size(); k++) {
            const float* in = &mid[size_t(t.first + int(k)) * w * 4];
            float v = t.weight[k];
            for (int i = 0; i < w * 4; i++) acc[i] += in[i] * v;
        }
        Pixel* out = d.row(y);
        for (int x = 0; x < w; x++) {
            const float* c = &acc[size_t(x) * 4];
            float a = c[0];
            if (a < 0.5f) { out[x] = 0; continue; }
            auto u = [](float v) { return std::clamp(int(v + 0.5f), 0, 255); };
            out[x] = argb(s->opaque ? 255 : u(a), u(c[1] / a), u(c[2] / a), u(c[3] / a));
        }
    }
    return d;
}

void enlarge(const Pixel* src, int side, int from, int to, Pixel* out) {
    // Three parts of the nearest pixel and one of the next, both ways.
    const auto load = [](const Pixel* p) { return _mm_loadu_si128(reinterpret_cast<const __m128i*>(p)); };
    const auto near = [](__m128i a, __m128i b) { return _mm_avg_epu8(a, _mm_avg_epu8(a, b)); };
    std::vector<Pixel> line(size_t(side) + 8);
    for (int y = from; y < to; y++) {
        const Pixel* a = src + ptrdiff_t(y / 2) * side;
        const Pixel* b = src + ptrdiff_t(std::clamp(y / 2 + (y & 1 ? 1 : -1), 0, side - 1)) * side;
        Pixel* l = line.data() + 1;
        int x = 0;
        for (; x + 4 <= side; x += 4) _mm_storeu_si128(reinterpret_cast<__m128i*>(l + x), near(load(a + x), load(b + x)));
        for (; x < side; x++) l[x] = Pixel(_mm_cvtsi128_si32(near(_mm_cvtsi32_si128(int(a[x])), _mm_cvtsi32_si128(int(b[x])))));
        l[-1] = l[0];
        l[side] = l[side - 1];
        Pixel* o = out + ptrdiff_t(y) * side * 2;
        for (x = 0; x < side; x++) {
            const __m128i m = _mm_cvtsi32_si128(int(l[x]));
            _mm_storel_epi64(reinterpret_cast<__m128i*>(o + x * 2), _mm_unpacklo_epi32(near(m, _mm_cvtsi32_si128(int(l[x - 1]))), near(m, _mm_cvtsi32_si128(int(l[x + 1])))));
        }
    }
}

Image coverCrop(const Image& src, int w, int h) {
    double k = std::max(double(w) / src.w, double(h) / src.h);
    int sw = std::clamp(int(std::lround(w / k)), 1, src.w), sh = std::clamp(int(std::lround(h / k)), 1, src.h);
    int x0 = (src.w - sw) / 2, y0 = (src.h - sh) / 2;
    Image part(sw, sh);
    part.opaque = src.opaque;
    for (int y = 0; y < sh; y++) std::copy_n(src.row(y0 + y) + x0, sw, part.row(y));
    return resize(part, w, h);
}

}  // namespace av
