#include <algorithm>
#include <cmath>
#include "app.h"
#include "layout.h"

namespace av {

ImagePtr paintRoom(Pool& pool) {
    auto im = std::make_shared<Image>(kScreenW, kScreenH);
    // Smooth value noise for the brushed look of a painted canvas.
    auto hash = [](int x, int y) {
        uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
        h = (h ^ (h >> 13)) * 1274126177u;
        return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
    };
    auto noise = [&](float x, float y) {
        int xi = int(std::floor(x)), yi = int(std::floor(y));
        float fx = x - float(xi), fy = y - float(yi);
        fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
        float a = hash(xi, yi) + (hash(xi + 1, yi) - hash(xi, yi)) * fx;
        float b = hash(xi, yi + 1) + (hash(xi + 1, yi + 1) - hash(xi, yi + 1)) * fx;
        return a + (b - a) * fy;
    };
    pool.run(kScreenH / 8, [&](int band) {
        for (int y = band * 8; y < band * 8 + 8; y++) {
            Pixel* o = im->row(y);
            for (int x = 0; x < kScreenW; x++) {
                float dx = (float(x) - 352) / 1250, dy = (float(y) - 430) / 860;
                float light = std::exp(-(dx * dx + dy * dy) * 2.1f);
                float m = (noise(float(x) / 210, float(y) / 150) - 0.5f) * 0.10f + (noise(float(x) / 70 + 9, float(y) / 46) - 0.5f) * 0.045f;
                float t = std::clamp(light + m, 0.0f, 1.0f);
                float grain = hash(x, y + 5000) - 0.5f;  // hides banding
                auto mix = [&](int a, int b) { return std::clamp(int(float(a) + float(b - a) * t + grain + 0.5f), 0, 255); };
                o[x] = argb(255, mix(0x17, 0x40), mix(0x29, 0x64), mix(0x2E, 0x69));
            }
        }
    });
    return im;
}

static const char* pillText(uint32_t b) {
    return b == kL1 ? "L1" : b == kR1 ? "R1" : b == kOptions ? "OPTIONS" : nullptr;
}
static bool isStick(uint32_t b) { return b == kStickL || b == kStickR; }

int buttonWidth(Frame& f, uint32_t b) {
    if (b == (kL1 | kR1)) return buttonWidth(f, kL1) + 8 + buttonWidth(f, kR1);
    const char* t = pillText(b);
    return t ? f.fonts.width(Face::Bold, 22, t) + 28 : 40;
}
void drawButton(Frame& f, uint32_t b, int cx, int cy, Pixel ink) {
    if (b == (kL1 | kR1)) {
        const int half = buttonWidth(f, b) / 2;
        drawButton(f, kL1, cx - half + buttonWidth(f, kL1) / 2, cy, ink);
        drawButton(f, kR1, cx + half - buttonWidth(f, kR1) / 2, cy, ink);
        return;
    }
    if (const char* t = pillText(b)) {
        int w = f.fonts.width(Face::Bold, 22, t);
        f.stroke({cx - w / 2 - 14, cy - 18, w + 28, 36}, ink, 12, 2);
        f.text(Face::Bold, 22, cx - w / 2, cy + 8, t, ink);
        return;
    }
    if (isStick(b)) {
        const char* t = b == kStickL ? "L" : "R";
        f.stroke({cx - 20, cy - 20, 40, 40}, kMuted, 20, 2);
        f.fill({cx - 13, cy - 13, 26, 26}, kInk, 13);
        f.text(Face::Bold, 20, cx - f.fonts.width(Face::Bold, 20, t) / 2, cy + 7, t, ink);
        return;
    }
    if (b == kPadAll) {
        f.fill({cx - 7, cy - 18, 14, 36}, ink, 4);
        f.fill({cx - 18, cy - 7, 36, 14}, ink, 4);
        return;
    }
    f.fill({cx - 20, cy - 20, 40, 40}, (kInk & 0xFFFFFF) | 0xB0000000u, 20);
    float x = float(cx), y = float(cy);
    switch (b) {
        case kCross:
            f.line(x - 7, y - 7, x + 7, y + 7, 3, ink);
            f.line(x + 7, y - 7, x - 7, y + 7, 3, ink);
            break;
        case kCircle: f.stroke({cx - 10, cy - 10, 20, 20}, ink, 10, 3); break;
        case kSquare: f.stroke({cx - 9, cy - 9, 18, 18}, ink, 1, 3); break;
        case kTriangle:
            f.line(x, y - 10, x + 10, y + 7, 3, ink);
            f.line(x + 10, y + 7, x - 10, y + 7, 3, ink);
            f.line(x - 10, y + 7, x, y - 10, 3, ink);
            break;
        default: break;
    }
}

int App::paragraph(Frame& f, Face face, int size, int x, int y, int width, int leading, const std::string& s, Pixel c) {
    for (const std::string& l : f.fonts.wrap(face, size, s, width)) {
        f.text(face, size, x, y, l, c);
        y += leading;
    }
    return y;
}

}  // namespace av
