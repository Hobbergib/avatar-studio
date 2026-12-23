#include "cutout.h"

#include <emmintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace av {
namespace {

// Four numbers per point, 0..1 for colours.
struct Field {
    int w = 0, h = 0;
    std::vector<float> v;
    Field() = default;
    Field(int w_, int h_) : w(w_), h(h_), v(size_t(w_) * size_t(h_) * 4) {}
    float* at(int x, int y) { return &v[(size_t(y) * size_t(w) + size_t(x)) * 4]; }
    const float* at(int x, int y) const { return &v[(size_t(y) * size_t(w) + size_t(x)) * 4]; }
};

template <class F>
void rows(Pool& pool, int h, const F& f) {
    const int parts = std::min(h, 32);
    pool.run(parts, [&](int p) { for (int y = p * h / parts; y < (p + 1) * h / parts; y++) f(y); });
}

// Every point becomes the average of the points up to r away.
void blur(Field& f, int r, Pool& pool) {
    Field t(f.h, f.w);
    // Along the rows, and turned on its side, twice.
    const auto pass = [&](const Field& from, Field& to) {
        rows(pool, from.h, [&](int y) {
            const float* p = from.at(0, y);
            const int w = from.w;
            __m128 sum = _mm_setzero_ps();
            for (int x = 0; x < std::min(r, w); x++) sum = _mm_add_ps(sum, _mm_loadu_ps(p + x * 4));
            for (int x = 0; x < w; x++) {
                if (x + r < w) sum = _mm_add_ps(sum, _mm_loadu_ps(p + (x + r) * 4));
                if (x - r > 0) sum = _mm_sub_ps(sum, _mm_loadu_ps(p + (x - r - 1) * 4));
                const int n = std::min(x + r, w - 1) - std::max(x - r, 0) + 1;
                _mm_storeu_ps(to.at(y, x), _mm_mul_ps(sum, _mm_set1_ps(1 / float(n))));
            }
        });
    };
    pass(f, t);
    pass(t, f);
}

// How much of each point is subject, following the edges that the picture
// itself has (He and others, "Guided Image Filtering", 2010). `f` holds the
// colour and the rough answer; the result turns a colour into the fine one:
// r * [0] + g * [1] + b * [2] + [3].
Field followEdges(const Field& f, int r, float smooth, Pool& pool) {
    const int w = f.w, h = f.h;
    Field mean = f, a(w, h), b(w, h), c(w, h);
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++) {
            const float *p = f.at(x, y), R = p[0], G = p[1], B = p[2], m = p[3];
            const float va[4] = {R * R, R * G, R * B, G * G}, vb[4] = {G * B, B * B, R * m, G * m}, vc[4] = {B * m, 0, 0, 0};
            memcpy(a.at(x, y), va, 16); memcpy(b.at(x, y), vb, 16); memcpy(c.at(x, y), vc, 16);
        }
    });
    for (Field* k : {&mean, &a, &b, &c}) blur(*k, r, pool);
    Field out(w, h);
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++) {
            const float *u = mean.at(x, y), *s = a.at(x, y), *t = b.at(x, y);
            const float rr = s[0] - u[0] * u[0] + smooth, rg = s[1] - u[0] * u[1], rb = s[2] - u[0] * u[2], gg = s[3] - u[1] * u[1] + smooth,
                        gb = t[0] - u[1] * u[2], bb = t[1] - u[2] * u[2] + smooth;
            const float mr = t[2] - u[0] * u[3], mg = t[3] - u[1] * u[3], mb = c.at(x, y)[0] - u[2] * u[3];
            // The inverse of a symmetric 3 x 3 matrix.
            const float A = gg * bb - gb * gb, B = rb * gb - rg * bb, C = rg * gb - rb * gg, D = rr * bb - rb * rb, E = rg * rb - rr * gb, F = rr * gg - rg * rg;
            const float det = rr * A + rg * B + rb * C, k = det > 1e-12f ? 1 / det : 0;
            float* o = out.at(x, y);
            o[0] = (A * mr + B * mg + C * mb) * k;
            o[1] = (B * mr + D * mg + E * mb) * k;
            o[2] = (C * mr + E * mg + F * mb) * k;
            o[3] = u[3] - o[0] * u[0] - o[1] * u[1] - o[2] * u[2];
        }
    });
    blur(out, r, pool);
    return out;
}

// The subject's and the background's own colours around each point
// (Forte, "Approximate Fast Foreground Colour Estimation", 2021).
void ownColours(const Field& f, Field& subject, Field& backdrop, int r, Pool& pool) {
    const int w = f.w, h = f.h;
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++) {
            const float m = f.at(x, y)[3];
            float *s = subject.at(x, y), *b = backdrop.at(x, y);
            for (int k = 0; k < 3; k++) { s[k] *= m; b[k] *= 1 - m; }
            s[3] = m;
            b[3] = 1 - m;
        }
    });
    blur(subject, r, pool);
    blur(backdrop, r, pool);
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++)
            for (float* p : {subject.at(x, y), backdrop.at(x, y)})
                for (int k = 0; k < 3; k++) p[k] /= p[3] + 1e-5f;
    });
}
// What is left of a point's colour once the background's share is taken out.
inline __m128 without(__m128 c, __m128 subject, __m128 backdrop, __m128 m) {
    const __m128 one = _mm_set1_ps(1), rest = _mm_sub_ps(_mm_sub_ps(c, _mm_mul_ps(m, subject)), _mm_mul_ps(_mm_sub_ps(one, m), backdrop));
    return _mm_min_ps(one, _mm_max_ps(_mm_setzero_ps(), _mm_add_ps(subject, _mm_mul_ps(m, rest))));
}

// Smooth values between a field's points, for a picture of another size.
class Between {
public:
    Between(int from, int to) : steps_(size_t(to)) {
        for (int i = 0; i < to; i++) {
            const float at = std::clamp((float(i) + 0.5f) * float(from) / float(to) - 0.5f, 0.0f, float(from - 1));
            const int a = int(at);
            steps_[size_t(i)] = {a, std::min(a + 1, from - 1), at - float(a)};
        }
    }
    struct Step { int a, b; float t; };
    const Step& operator[](int i) const { return steps_[size_t(i)]; }
private:
    std::vector<Step> steps_;
};
inline __m128 sample(const Field& f, const Between::Step& x, const Between::Step& y) {
    const __m128 u = _mm_set1_ps(x.t), v = _mm_set1_ps(y.t);
    const __m128 a = _mm_loadu_ps(f.at(x.a, y.a)), b = _mm_loadu_ps(f.at(x.b, y.a)), c = _mm_loadu_ps(f.at(x.a, y.b)), d = _mm_loadu_ps(f.at(x.b, y.b));
    const __m128 top = _mm_add_ps(a, _mm_mul_ps(_mm_sub_ps(b, a), u)), low = _mm_add_ps(c, _mm_mul_ps(_mm_sub_ps(d, c), u));
    return _mm_add_ps(top, _mm_mul_ps(_mm_sub_ps(low, top), v));
}

// The rough answer: 320 x 320 numbers for the part `area` of the picture.
bool look(const uint8_t* model, size_t modelSize, const Image& solid, const Rect& area, Pool& pool, const std::function<bool(float)>& progress, std::vector<float>& mask) {
    Image part(area.w, area.h);
    for (int y = 0; y < area.h; y++) memcpy(part.row(y), solid.row(area.y + y) + area.x, size_t(area.w) * 4);
    const Image small = resize(part, kNetSide, kNetSide);
    int top = 1;
    for (Pixel p : small.px) top = std::max({top, redOf(p), greenOf(p), blueOf(p)});
    std::vector<float> rgb(small.px.size() * 3);
    for (size_t i = 0; i < small.px.size(); i++) {
        const Pixel p = small.px[i];
        rgb[i * 3] = (float(redOf(p)) / float(top) - 0.485f) / 0.229f;
        rgb[i * 3 + 1] = (float(greenOf(p)) / float(top) - 0.456f) / 0.224f;
        rgb[i * 3 + 2] = (float(blueOf(p)) / float(top) - 0.406f) / 0.225f;
    }
    return runNetwork(model, modelSize, rgb, pool, progress, mask);
}

// Forgets specks: whatever isn't close to a sizeable part of the subject.
// Returns the size of the largest part.
int keepLarge(std::vector<float>& mask) {
    constexpr int n = kNetSide, reach = 10;
    std::vector<int> part(mask.size(), -1), size;
    std::vector<int> todo;
    for (int i = 0; i < n * n; i++) {
        if (part[size_t(i)] >= 0 || mask[size_t(i)] < 0.5f) continue;
        const int id = int(size.size());
        size.push_back(0);
        todo.assign(1, i);
        part[size_t(i)] = id;
        while (!todo.empty()) {
            const int at = todo.back(), x = at % n, y = at / n;
            todo.pop_back();
            size[size_t(id)]++;
            const auto visit = [&](bool inside, int to) {
                if (inside && part[size_t(to)] < 0 && mask[size_t(to)] >= 0.5f) { part[size_t(to)] = id; todo.push_back(to); }
            };
            visit(x > 0, at - 1); visit(x < n - 1, at + 1); visit(y > 0, at - n); visit(y < n - 1, at + n);
        }
    }
    const int largest = size.empty() ? 0 : *std::max_element(size.begin(), size.end());
    std::vector<uint8_t> near(mask.size(), 0), wide(mask.size(), 0);
    for (int i = 0; i < n * n; i++) {
        if (part[size_t(i)] < 0 || size[size_t(part[size_t(i)])] * 20 < largest) continue;
        for (int x = std::max(0, i % n - reach); x <= std::min(n - 1, i % n + reach); x++) near[size_t(i / n * n + x)] = 1;
    }
    for (int i = 0; i < n * n; i++)
        if (near[size_t(i)]) for (int y = std::max(0, i / n - reach); y <= std::min(n - 1, i / n + reach); y++) wide[size_t(y * n + i % n)] = 1;
    for (int i = 0; i < n * n; i++) if (!wide[size_t(i)]) mask[size_t(i)] = 0;
    return largest;
}

}  // namespace

CutError removeBackground(const uint8_t* model, size_t modelSize, const Image& picture, Pool& pool, const std::function<bool(float)>& progress, Image& out) {
    // Where the picture is see-through already, it stays that way; the
    // network gets to see grey there.
    Image solid = picture;
    if (!picture.opaque) {
        for (Pixel& p : solid.px) {
            const int grey = (255 - alphaOf(p)) / 2;
            p = argb(255, std::min(255, redOf(p) + grey), std::min(255, greenOf(p) + grey), std::min(255, blueOf(p) + grey));
        }
        solid.opaque = true;
    }
    bool stopped = false;
    float from = 0, share = 0.9f;
    const auto tell = [&](float p) { stopped = stopped || !progress(from + p * share); return !stopped; };
    std::vector<float> mask;
    if (!look(model, modelSize, solid, {0, 0, solid.w, solid.h}, pool, tell, mask)) return stopped ? CutError::Stopped : CutError::BadModel;
    if (keepLarge(mask) < kNetSide * kNetSide / 400) return CutError::NothingFound;
    // A clear yes or no reads better than a ghost of something.
    for (float& m : mask) {
        const float t = std::clamp((m - 0.25f) * 2, 0.0f, 1.0f);
        m = t * t * (3 - 2 * t);
    }

    // The rest works on a copy of at most 640 points a side, and only the last
    // step on the picture itself.
    const double scale = std::min(1.0, 640.0 / std::max(solid.w, solid.h));
    const int w = std::max(1, int(solid.w * scale + 0.5)), h = std::max(1, int(solid.h * scale + 0.5));
    const Image small = w == solid.w && h == solid.h ? solid : resize(solid, w, h);
    Field f(w, h);
    {
        Field rough(kNetSide, kNetSide);
        for (size_t i = 0; i < mask.size(); i++) rough.v[i * 4] = mask[i];
        const Between xs(kNetSide, w), ys(kNetSide, h);
        rows(pool, h, [&](int y) {
            for (int x = 0; x < w; x++) {
                const Pixel p = small.row(y)[x];
                float* o = f.at(x, y);
                o[0] = float(redOf(p)) / 255; o[1] = float(greenOf(p)) / 255; o[2] = float(blueOf(p)) / 255;
                o[3] = _mm_cvtss_f32(sample(rough, xs[x], ys[y]));
            }
        });
    }
    const int reach = std::max(2, std::max(w, h) / 64);
    const Field fine = followEdges(f, reach, 2e-4f, pool);
    const auto certain = [](float m) { return std::clamp((m - 0.08f) / 0.84f, 0.0f, 1.0f); };
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++) {
            float* p = f.at(x, y);
            const float* k = fine.at(x, y);
            p[3] = certain(p[0] * k[0] + p[1] * k[1] + p[2] * k[2] + k[3]);
        }
    });
    Field subject = f, backdrop = f;
    ownColours(f, subject, backdrop, reach * 4, pool);
    rows(pool, h, [&](int y) {
        for (int x = 0; x < w; x++) {
            const float* p = f.at(x, y);
            _mm_storeu_ps(subject.at(x, y), without(_mm_loadu_ps(p), _mm_loadu_ps(subject.at(x, y)), _mm_loadu_ps(backdrop.at(x, y)), _mm_set1_ps(p[3])));
        }
    });
    ownColours(f, subject, backdrop, std::max(1, reach / 2), pool);
    if (!progress(0.97f)) return CutError::Stopped;

    out = Image(solid.w, solid.h);
    out.opaque = false;
    const Between xs(w, solid.w), ys(h, solid.h);
    rows(pool, solid.h, [&](int y) {
        const Pixel* p = solid.row(y);
        const Pixel* original = picture.row(y);
        Pixel* o = out.row(y);
        const __m128i none = _mm_setzero_si128();
        const __m128 to1 = _mm_set1_ps(1 / 255.0f), swap = _mm_set1_ps(255);
        for (int x = 0; x < solid.w; x++) {
            // In the order blue, green, red, alpha; the fields hold red first.
            const __m128i bytes = _mm_unpacklo_epi16(_mm_unpacklo_epi8(_mm_cvtsi32_si128(int(p[x])), none), none);
            const __m128 bgr = _mm_mul_ps(_mm_cvtepi32_ps(bytes), to1), c = _mm_shuffle_ps(bgr, bgr, _MM_SHUFFLE(3, 0, 1, 2));
            const __m128 k = sample(fine, xs[x], ys[y]);
            float t[4];
            _mm_storeu_ps(t, _mm_mul_ps(c, k));  // the fourth is 1 * k[3]
            const float m = certain(t[0] + t[1] + t[2] + t[3]);
            const int a = int(m * float(alphaOf(original[x])) + 0.5f);
            if (!a) { o[x] = 0; continue; }
            const __m128 own = without(c, sample(subject, xs[x], ys[y]), sample(backdrop, xs[x], ys[y]), _mm_set1_ps(m));
            alignas(16) int v[4];
            _mm_store_si128(reinterpret_cast<__m128i*>(v), _mm_cvtps_epi32(_mm_mul_ps(own, swap)));
            o[x] = argb(a, v[0], v[1], v[2]);
        }
    });
    progress(1);
    return CutError::None;
}

}  // namespace av
