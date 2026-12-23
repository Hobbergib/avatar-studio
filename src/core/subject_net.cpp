// The small U-2-Net by Qin and others (2020), written out by hand: 119
// convolutions, about 12.6 billion multiplications. tools/make_cutout.py
// packs its weights.
#include <immintrin.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include "cutout.h"

namespace av {
namespace {

constexpr int kLanes = 8, kMargin = 8;

// Numbers in groups of eight channels, each group a picture of its own, with
// a border of zeros for the convolutions to read. Copies share the numbers.
struct Map {
    int c = 0, h = 0, w = 0;
    std::shared_ptr<std::vector<float>> hold;
    float* at = nullptr;  // the first group's upper left corner

    int groups() const { return (c + kLanes - 1) / kLanes; }
    ptrdiff_t line() const { return ptrdiff_t(w + 2 * kMargin) * kLanes; }
    float* row(int group, int y) const { return at + (ptrdiff_t(group) * (h + 2 * kMargin) + y) * line(); }
};

// Tiny numbers are slow to calculate with, and mean nothing here.
struct FlushTiny {
    unsigned before = _mm_getcsr();
    FlushTiny() { _mm_setcsr(before | 0x8040); }
    ~FlushTiny() { _mm_setcsr(before); }
};

// N points in a row for G output groups: adds what `groups` input groups
// contribute to `out`.
template <int G, int N>
__attribute__((always_inline)) inline void tile(const float* const* in, int x, int groups, int lastLanes, const ptrdiff_t* around, const float* w, float* const* out) {
    __m256 sum[G][N];
    for (int g = 0; g < G; g++) for (int n = 0; n < N; n++) sum[g][n] = _mm256_load_ps(out[g] + (x + n) * kLanes);
    for (int i = 0; i < groups; i++) {
        const int lanes = i == groups - 1 ? lastLanes : kLanes;
        for (int k = 0; k < 9; k++) {
            const float* p = in[i] + x * kLanes + around[k];
            for (int c = 0; c < lanes; c++, w += G * kLanes)
                for (int n = 0; n < N; n++) {
                    const __m256 v = _mm256_broadcast_ss(p + n * kLanes + c);
                    for (int g = 0; g < G; g++) sum[g][n] = _mm256_add_ps(sum[g][n], _mm256_mul_ps(v, _mm256_load_ps(w + g * kLanes)));
                }
        }
    }
    for (int g = 0; g < G; g++) for (int n = 0; n < N; n++) _mm256_store_ps(out[g] + (x + n) * kLanes, sum[g][n]);
}

template <int G>
void line(const float* const* in, int width, int groups, int lastLanes, const ptrdiff_t* around, const float* w, float* const* out) {
    int x = 0;
    for (; x + 4 <= width; x += 4) tile<G, 4>(in, x, groups, lastLanes, around, w, out);
    for (; x < width; x++) tile<G, 1>(in, x, groups, lastLanes, around, w, out);
}

class Net {
public:
    Net(const uint8_t* model, size_t size, Pool& pool, const std::function<bool(float)>& progress) : pool_(pool), progress_(progress) {
        uint32_t n = 0;
        if (size >= 8) memcpy(&n, model + 4, 4);
        if (size < 8 || memcmp(model, "CUT1", 4) || size != 8 + size_t(n) * 4) { ok = false; return; }
        next_ = model + 8;
        left_ = n;
    }

    bool ok = true;       // false: stopped, or the weights don't fit
    bool allUsed() const { return left_ == 0; }

    Map make(int c, int h, int w) {
        Map m;
        m.c = c; m.h = h; m.w = w;
        const size_t need = size_t(m.groups()) * size_t(h + 2 * kMargin) * size_t(m.line()) + kLanes;
        std::shared_ptr<std::vector<float>>* best = nullptr;
        for (auto& s : store_)
            if (s.use_count() == 1 && s->size() >= need && (!best || s->size() < (*best)->size())) best = &s;
        if (!best) { store_.push_back(std::make_shared<std::vector<float>>(need)); best = &store_.back(); }
        m.hold = *best;
        float* start = m.hold->data();
        while (reinterpret_cast<uintptr_t>(start) % 32) start++;
        m.at = start + kMargin * m.line() + kMargin * kLanes;
        const size_t side = kMargin * kLanes * sizeof(float), whole = size_t(m.line()) * sizeof(float);
        for (int g = 0; g < m.groups(); g++)
            for (int y = -kMargin; y < h + kMargin; y++) {
                float* r = m.row(g, y) - kMargin * kLanes;
                if (y < 0 || y >= h) memset(r, 0, whole);
                else { memset(r, 0, side); memset(r + (w + kMargin) * kLanes, 0, side); }
            }
        return m;
    }

    // A 3 x 3 convolution over one or two maps, taken together.
    Map conv(const std::vector<Map>& from, int channels, int spread = 1, bool cutNegative = true) {
        const int h = from[0].h, w = from[0].w;
        Map out = make(channels, h, w);
        if (!ok) return out;
        std::vector<const float*> in;
        int inputs = 0;
        for (const Map& m : from) {
            for (int g = 0; g < m.groups(); g++) in.push_back(m.row(g, 0));
            inputs += m.c;
        }
        const int groups = int(in.size()), lastLanes = inputs - (groups - 1) * kLanes;
        if (!load(channels, inputs)) return out;
        ptrdiff_t around[9];
        const ptrdiff_t stride = from[0].line();
        for (int k = 0; k < 9; k++) around[k] = ((k / 3 - 1) * stride + (k % 3 - 1) * kLanes) * spread;

        const int parts = std::min(h, 24);
        pool_.run(parts, [&](int part) {
            const FlushTiny fast;
            const int y0 = part * h / parts, y1 = (part + 1) * h / parts;
            for (int g = 0; g < out.groups(); g += 2) {
                const int both = std::min(2, out.groups() - g);
                for (int b = 0; b < both; b++) {
                    const __m256 v = _mm256_loadu_ps(&bias_[size_t(g + b) * kLanes]);
                    for (int y = y0; y < y1; y++) for (int x = 0; x < w; x++) _mm256_store_ps(out.row(g + b, y) + x * kLanes, v);
                }
                // Four input groups at a time, so that their weights stay close at hand.
                const float* weights = weights_ + size_t(g) * size_t(inputs) * 9 * kLanes;
                for (int i = 0; i < groups; i += 4) {
                    const int some = std::min(4, groups - i), last = i + some == groups ? lastLanes : kLanes;
                    for (int y = y0; y < y1; y++) {
                        const float* rows[4];
                        for (int k = 0; k < some; k++) rows[k] = in[size_t(i + k)] + y * stride;
                        float* to[2] = {out.row(g, y), both == 2 ? out.row(g + 1, y) : nullptr};
                        if (both == 2) line<2>(rows, w, some, last, around, weights, to);
                        else line<1>(rows, w, some, last, around, weights, to);
                    }
                    weights += size_t((some - 1) * kLanes + last) * 9 * size_t(both) * kLanes;
                }
                for (int b = 0; cutNegative && b < both; b++)
                    for (int y = y0; y < y1; y++)
                        for (int x = 0; x < w; x++) {
                            float* p = out.row(g + b, y) + x * kLanes;
                            _mm256_store_ps(p, _mm256_max_ps(_mm256_load_ps(p), _mm256_setzero_ps()));
                        }
            }
        });
        done_ += double(inputs) * channels * 9 * h * w;
        if (!progress_(float(std::min(1.0, done_ / kAll)))) ok = false;
        return out;
    }

    // Half the size; every point is the largest of four. What the
    // convolutions give is never negative, so the border doesn't matter.
    Map pool(const Map& m) {
        Map out = make(m.c, (m.h + 1) / 2, (m.w + 1) / 2);
        if (!ok) return out;
        pool_.run(m.groups(), [&](int g) {
            for (int y = 0; y < out.h; y++) {
                const float *a = m.row(g, y * 2), *b = m.row(g, y * 2 + 1);
                float* o = out.row(g, y);
                for (int x = 0; x < out.w; x++, a += 2 * kLanes, b += 2 * kLanes, o += kLanes)
                    _mm256_store_ps(o, _mm256_max_ps(_mm256_max_ps(_mm256_load_ps(a), _mm256_load_ps(a + kLanes)), _mm256_max_ps(_mm256_load_ps(b), _mm256_load_ps(b + kLanes))));
            }
        });
        return out;
    }

    // Enlarges smoothly to h x w.
    Map enlarge(const Map& m, int h, int w) {
        Map out = make(m.c, h, w);
        if (!ok) return out;
        struct Step { int a, b; float t; };
        const auto steps = [](int from, int to) {
            std::vector<Step> s(size_t(to), Step{});
            for (int i = 0; i < to; i++) {
                const float at = std::clamp((float(i) + 0.5f) * float(from) / float(to) - 0.5f, 0.0f, float(from - 1));
                const int a = int(at);
                s[size_t(i)] = {a, std::min(a + 1, from - 1), at - float(a)};
            }
            return s;
        };
        const std::vector<Step> xs = steps(m.w, w), ys = steps(m.h, h);
        pool_.run(m.groups(), [&](int g) {
            const FlushTiny fast;
            for (int y = 0; y < h; y++) {
                const Step& v = ys[size_t(y)];
                const float *a = m.row(g, v.a), *b = m.row(g, v.b);
                float* o = out.row(g, y);
                const __m256 down = _mm256_set1_ps(v.t);
                for (int x = 0; x < w; x++) {
                    const Step& u = xs[size_t(x)];
                    const __m256 right = _mm256_set1_ps(u.t);
                    const auto between = [&](const float* r) {
                        const __m256 p = _mm256_load_ps(r + u.a * kLanes), q = _mm256_load_ps(r + u.b * kLanes);
                        return _mm256_add_ps(p, _mm256_mul_ps(_mm256_sub_ps(q, p), right));
                    };
                    const __m256 p = between(a), q = between(b);
                    _mm256_store_ps(o + x * kLanes, _mm256_add_ps(p, _mm256_mul_ps(_mm256_sub_ps(q, p), down)));
                }
            }
        });
        return out;
    }

    void add(Map& to, const Map& m) {
        if (!ok) return;
        pool_.run(m.groups(), [&](int g) {
            for (int y = 0; y < m.h; y++) {
                float* o = to.row(g, y);
                const float* p = m.row(g, y);
                for (int x = 0; x < m.w * kLanes; x += kLanes) _mm256_store_ps(o + x, _mm256_add_ps(_mm256_load_ps(o + x), _mm256_load_ps(p + x)));
            }
        });
    }

    // One of the network's building blocks, a small network of its own: it
    // looks at ever smaller copies, `depth` levels down, and comes back up.
    Map block(int depth, const std::vector<Map>& from) {
        const Map start = conv(from, 64);
        std::vector<Map> down = {conv({start}, 16)};
        for (int i = 2; i < depth; i++) down.push_back(conv({pool(down.back())}, 16));
        Map up = conv({down.back()}, 16, 2);
        up = conv({up, down.back()}, 16);
        for (int i = depth - 3; i >= 0; i--) {
            const Map& same = down[size_t(i)];
            up = conv({enlarge(up, same.h, same.w), same}, i ? 16 : 64);
        }
        add(up, start);
        return up;
    }
    // The same for maps that are small already: wider steps instead.
    Map flatBlock(const std::vector<Map>& from) {
        const Map start = conv(from, 64);
        const Map a = conv({start}, 16), b = conv({a}, 16, 2), c = conv({b}, 16, 4);
        Map up = conv({conv({c}, 16, 8), c}, 16, 4);
        up = conv({up, b}, 16, 2);
        up = conv({up, a}, 64);
        add(up, start);
        return up;
    }

    void run(const std::vector<float>& rgb, std::vector<float>& mask) {
        constexpr int n = kNetSide;
        Map picture = make(3, n, n);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float* p = picture.row(0, y) + x * kLanes;
                for (int k = 0; k < kLanes; k++) p[k] = k < 3 ? rgb[size_t(y * n + x) * 3 + size_t(k)] : 0;
            }
        const Map a = block(7, {picture}), b = block(6, {pool(a)}), c = block(5, {pool(b)}), d = block(4, {pool(c)});
        const Map e = flatBlock({pool(d)}), f = flatBlock({pool(e)});
        const auto up = [&](const Map& m, const Map& same) { return enlarge(m, same.h, same.w); };
        std::vector<Map> views(6);  // six opinions, from coarse to fine
        views[5] = f;
        views[4] = flatBlock({up(f, e), e});
        views[3] = block(4, {up(views[4], d), d});
        views[2] = block(5, {up(views[3], c), c});
        views[1] = block(6, {up(views[2], b), b});
        views[0] = block(7, {up(views[1], a), a});
        for (Map& v : views) v = enlarge(conv({v}, 1, 1, false), n, n);
        if (!ok || left_ != 7) { ok = false; return; }
        float w[7];
        read(w, 7);
        mask.resize(size_t(n) * n);
        for (int y = 0; y < n; y++)
            for (int x = 0; x < n; x++) {
                float sum = w[6];
                for (int k = 0; k < 6; k++) sum += w[k] * views[size_t(k)].row(0, y)[x * kLanes];
                mask[size_t(y * n + x)] = 1 / (1 + std::exp(-sum));
            }
    }

private:
    static constexpr double kAll = 12597350400.0;  // multiplications in all

    void read(float* to, size_t n) {
        memcpy(to, next_, n * 4);
        next_ += n * 4;
        left_ -= n;
    }

    // The next convolution's weights, in the order that `tile` reads them.
    bool load(int outputs, int inputs) {
        const size_t n = size_t(outputs) * size_t(inputs) * 9;
        if (left_ < n + size_t(outputs)) return ok = false;
        raw_.resize(n);
        read(raw_.data(), n);
        const int groups = (outputs + kLanes - 1) / kLanes;
        bias_.assign(size_t(groups) * kLanes, 0);
        read(bias_.data(), size_t(outputs));
        sorted_.assign(size_t(groups) * kLanes * size_t(inputs) * 9 + kLanes, 0);
        weights_ = sorted_.data();
        while (reinterpret_cast<uintptr_t>(weights_) % 32) weights_++;
        float* w = weights_;
        for (int g = 0; g < groups; g += 2) {
            const int both = std::min(2, groups - g);
            for (int from = 0; from < inputs; from += kLanes)
                for (int k = 0; k < 9; k++)
                    for (int i = from; i < std::min(from + kLanes, inputs); i++)
                        for (int o = g * kLanes; o < (g + both) * kLanes; o++, w++)
                            if (o < outputs) *w = raw_[(size_t(o) * size_t(inputs) + size_t(i)) * 9 + size_t(k)];
        }
        return true;
    }

    Pool& pool_;
    const std::function<bool(float)>& progress_;
    const uint8_t* next_ = nullptr;
    size_t left_ = 0;
    double done_ = 0;
    std::vector<std::shared_ptr<std::vector<float>>> store_;
    std::vector<float> raw_, bias_, sorted_;
    float* weights_ = nullptr;
};

}  // namespace

bool runNetwork(const uint8_t* model, size_t modelSize, const std::vector<float>& rgb, Pool& pool, const std::function<bool(float)>& progress, std::vector<float>& mask) {
    Net net(model, modelSize, pool, progress);
    if (net.ok && rgb.size() == size_t(kNetSide) * kNetSide * 3) net.run(rgb, mask);
    return net.ok && net.allUsed();
}

}  // namespace av
