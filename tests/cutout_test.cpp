// The background remover: the network against the official runtime's answer,
// and the whole thing on drawn pictures.
#include <cmath>
#include <cstring>
#include <fstream>
#include <iterator>
#include <time.h>
#include <unistd.h>

#include "../src/core/cutout.h"
#include "check.h"

int g_failed = 0, g_checks = 0;
using namespace av;

static double nowMs() { timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return double(t.tv_sec) * 1e3 + double(t.tv_nsec) / 1e6; }
static std::vector<uint8_t> load(const std::string& p) {
    std::ifstream f(p, std::ios::binary);
    return std::vector<uint8_t>((std::istreambuf_iterator<char>(f)), {});
}

// The ball in front of stripes that tools/make_cutout.py draws.
static void drawn(int x, int y, float* c) {
    const float X = float(x), Y = float(y);
    const bool ball = (X - 170) * (X - 170) + (Y - 150) * (Y - 150) < 8100;
    const float light = std::min(1.0f, std::max(0.15f, 1 - ((X - 140) * (X - 140) + (Y - 115) * (Y - 115)) / 30000));
    const float stripes = 0.55f + 0.1f * float((x + y) / 16 % 2);
    c[0] = ball ? 0.95f * light : stripes;
    c[1] = ball ? 0.35f * light : stripes + 0.1f;
    c[2] = ball ? 0.10f * light : stripes + 0.2f;
}

static void network(const std::vector<uint8_t>& model, const std::string& answer, Pool& pool) {
    static const float mean[3] = {0.485f, 0.456f, 0.406f}, spread[3] = {0.229f, 0.224f, 0.225f};
    std::vector<float> in(size_t(kNetSide) * kNetSide * 3), out;
    for (int y = 0; y < kNetSide; y++)
        for (int x = 0; x < kNetSide; x++) {
            float* c = &in[(size_t(y) * kNetSide + size_t(x)) * 3];
            drawn(x, y, c);
            for (int k = 0; k < 3; k++) c[k] = (c[k] - mean[k]) / spread[k];
        }
    float last = 0;
    bool rising = true;
    const auto watch = [&](float p) { rising &= p >= last && p <= 1.0001f; last = p; return true; };
    const double t = nowMs();
    CHECK(runNetwork(model.data(), model.size(), in, pool, watch, out));
    printf("cutout: network %.0f ms\n", nowMs() - t);
    CHECK(rising && std::fabs(last - 1) < 1e-3f);
    const std::vector<uint8_t> raw = load(answer);
    std::vector<float> want(raw.size() / 4);
    memcpy(want.data(), raw.data(), want.size() * 4);
    CHECK(want.size() == 1600 && out.size() == size_t(kNetSide) * kNetSide);
    double worst = 0;
    for (size_t i = 0; i < want.size() && out.size() == size_t(kNetSide) * kNetSide; i++) worst = std::max(worst, double(std::fabs(out[(i / 40 * 8 + 4) * kNetSide + i % 40 * 8 + 4] - want[i])));
    printf("cutout: largest difference from the official runtime %.5f\n", worst);
    CHECK(worst < 2e-3);
    // Twice gives the same, whatever was in memory before.
    std::vector<float> again;
    CHECK(runNetwork(model.data(), model.size(), in, pool, [](float) { return true; }, again) && again == out);

    // Stops when it is told to, and refuses a damaged file.
    int calls = 0;
    CHECK(!runNetwork(model.data(), model.size(), in, pool, [&](float) { return ++calls < 5; }, out) && calls == 5);
    const auto go = [](float) { return true; };
    CHECK(!runNetwork(model.data(), 0, in, pool, go, out));
    CHECK(!runNetwork(model.data(), model.size() - 2, in, pool, go, out));
    std::vector<uint8_t> other = model;
    other[0] ^= 1;
    CHECK(!runNetwork(other.data(), other.size(), in, pool, go, out));
}

// A shaded red ball on a pale wall, W x H, its centre in the middle.
static Image ball(int w, int h, double radius) {
    Image im(w, h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const double dx = x + 0.5 - w / 2.0, dy = y + 0.5 - h / 2.0, d = std::sqrt(dx * dx + dy * dy);
            const double in = std::min(1.0, std::max(0.0, radius + 0.5 - d));
            const double light = std::max(0.25, 1 - std::hypot(dx + radius * 0.35, dy + radius * 0.4) / (radius * 1.8));
            const double wall = 190 + 40.0 * y / h, c[3] = {235 * light, 45 * light, 30 * light}, b[3] = {wall * 0.85, wall * 0.95, wall};
            int v[3];
            for (int k = 0; k < 3; k++) v[k] = int(c[k] * in + b[k] * (1 - in) + 0.5);
            im.row(y)[x] = argb(255, v[0], v[1], v[2]);
        }
    im.updateOpaque();
    return im;
}

static void pictures(const std::vector<uint8_t>& model, Pool& pool) {
    const auto go = [](float) { return true; };
    const auto cut = [&](const Image& im, Image& out) { return removeBackground(model.data(), model.size(), im, pool, go, out); };
    for (const int size : {1500, 300}) {
        const Image im = ball(size, size * 4 / 5, size * 0.27);
        Image out;
        const double t = nowMs();
        CHECK(cut(im, out) == CutError::None);
        printf("cutout: %d x %d in %.0f ms\n", im.w, im.h, nowMs() - t);
        CHECK(out.w == im.w && out.h == im.h && !out.opaque);
        if (out.px.size() != im.px.size()) continue;
        int inside = 0, insideOk = 0, sameColour = 0, outside = 0, outsideOk = 0, edge = 0, blue = 0;
        for (int y = 0; y < im.h; y++)
            for (int x = 0; x < im.w; x++) {
                const double d = std::hypot(x + 0.5 - im.w / 2.0, y + 0.5 - im.h / 2.0) / (size * 0.27);
                const Pixel p = out.row(y)[x], q = im.row(y)[x];
                if (d < 0.95) {
                    inside++;
                    insideOk += alphaOf(p) > 250;
                    sameColour += std::abs(redOf(p) - redOf(q)) + std::abs(greenOf(p) - greenOf(q)) + std::abs(blueOf(p) - blueOf(q)) <= 6;
                } else if (d > 1.05) {
                    outside++;
                    outsideOk += alphaOf(p) < 5;
                } else if (alphaOf(p) > 20) {  // no rim in the wall's colour
                    edge++;
                    blue += blueOf(p) > redOf(p) + 20;
                }
            }
        CHECK(insideOk > inside * 0.995 && sameColour > inside * 0.995);
        CHECK(outsideOk > outside * 0.995);
        CHECK(edge > 0 && blue < edge * 0.03);
        printf("cutout: inside %.2f%%, colours %.2f%%, outside %.2f%%, rim %.2f%%\n", 100.0 * insideOk / inside, 100.0 * sameColour / inside, 100.0 * outsideOk / outside, 100.0 * blue / edge);
        // What was see-through already stays so.
        Image half = im;
        for (int y = 0; y < half.h; y++) for (int x = 0; x < half.w / 2; x++) half.row(y)[x] = 0;
        half.updateOpaque();
        Image rest;
        if (cut(half, rest) == CutError::None) {
            int wrong = 0;
            for (int y = 0; y < half.h; y++) for (int x = 0; x < half.w / 2; x++) wrong += alphaOf(rest.row(y)[x]) != 0;
            CHECK(wrong == 0);
        }
    }
    // Pictures of nothing, and odd shapes.
    Image out;
    CHECK(cut(Image(600, 400, 0xFF88AACC), out) == CutError::NothingFound);
    for (const auto& s : {std::pair<int, int>{1, 1}, {3, 900}, {1200, 2}, {17, 31}}) {
        const Image im = ball(s.first, s.second, std::min(s.first, s.second) * 0.4);
        const CutError e = cut(im, out);
        CHECK(e == CutError::NothingFound || (e == CutError::None && out.w == im.w && out.h == im.h));
    }
    // Being told to stop at any moment, and a damaged file.
    const Image im = ball(400, 400, 120);
    for (const float at : {0.0f, 0.3f, 0.89f, 0.95f})
        CHECK(removeBackground(model.data(), model.size(), im, pool, [&](float p) { return p < at; }, out) == CutError::Stopped);
    CHECK(removeBackground(model.data(), 100, im, pool, go, out) == CutError::BadModel);
}

// Two jobs may use one pool: one that was stopped a moment ago, and the next.
static void shared(Pool& pool) {
    std::atomic<int> wrong{0};
    struct Side { Pool* pool; std::atomic<int>* wrong; int n; } a{&pool, &wrong, 40}, b{&pool, &wrong, 25};
    const auto busy = [](void* p) -> void* {
        const Side& s = *static_cast<Side*>(p);
        for (int round = 0; round < 3000; round++) {
            std::vector<std::atomic<int>> seen(static_cast<size_t>(s.n));
            s.pool->run(s.n, [&](int i) { if (i < 0 || i >= s.n) (*s.wrong)++; else seen[size_t(i)]++; });
            for (auto& k : seen) if (k != 1) (*s.wrong)++;
        }
        return nullptr;
    };
    pthread_t t;
    pthread_create(&t, nullptr, busy, &b);
    busy(&a);
    pthread_join(t, nullptr);
    CHECK(wrong == 0);
}

int main(int argc, char** argv) {
    alarm(100);  // a hang is a failure
    const std::string answers = argc > 1 ? argv[1] : "tests/answers";
    const std::vector<uint8_t> model = load("assets/cutout.bin");
    Pool pool(3);
    shared(pool);
    network(model, answers + "/cutout.bin", pool);
    pictures(model, pool);
    printf("cutout: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
