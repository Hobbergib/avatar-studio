// Draws the package's pictures with the app's own renderer:
//   icon0.png  the home screen icon
//   pic1.png   the background, the same as the app's, so it opens seamlessly
#include <algorithm>
#include <cmath>
#include <cstring>
#include <fstream>
#include "../src/core/dds.h"
#include "../src/ui/layout.h"

using namespace av;

static void save(const Image& im, const std::string& path) {
    auto png = encodePng(im);
    std::ofstream(path, std::ios::binary).write(reinterpret_cast<const char*>(png.data()), long(png.size()));
}

namespace {

struct Color { float r, g, b; };
Color of(Pixel p) { return {float(redOf(p)), float(greenOf(p)), float(blueOf(p))}; }
Color mix(Color a, Color b, float t) { return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t}; }
float ease(float a, float b, float v) { const float t = std::clamp((v - a) / (b - a), 0.0f, 1.0f); return t * t * (3 - 2 * t); }
float inside(float d) { return std::clamp(0.5f - d, 0.0f, 1.0f); }  // d: distance to an edge, negative within

float hash(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u;
    h = (h ^ (h >> 13)) * 1274126177u;
    return float((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}
float noise(float x, float y) {
    const int xi = int(std::floor(x)), yi = int(std::floor(y));
    float fx = x - float(xi), fy = y - float(yi);
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    const float a = hash(xi, yi) + (hash(xi + 1, yi) - hash(xi, yi)) * fx, b = hash(xi, yi + 1) + (hash(xi + 1, yi + 1) - hash(xi, yi + 1)) * fx;
    return a + (b - a) * fy;
}

// A paintbrush lying along u, its tip at 0. v is the distance from the middle.
struct Brush { static constexpr float kHair = 92, kCollar = 134, kEnd = 330; };
float brushEdge(float u, float v) {  // negative inside
    float half;
    if (u < 0) return std::hypot(u, v);
    if (u < Brush::kHair) half = 33 * std::pow(std::sin(std::min(1.0f, u / 66) * 1.5708f), 0.72f) - 7 * ease(56, Brush::kHair, u);
    else if (u < Brush::kCollar) half = 25 - 3 * ease(Brush::kHair, Brush::kCollar, u);
    else half = 19 + 5 * ease(Brush::kCollar, 176, u) - 12 * ease(190, Brush::kEnd, u);
    if (u > Brush::kEnd - 9) return std::hypot(u - Brush::kEnd + 9, std::max(std::fabs(v) - half + 9, 0.0f)) - 9;  // a round end
    return std::fabs(v) - half;
}
Color brushColor(float u, float v) {
    const float side = v / 26;  // -1..1 across; the light comes from one side
    if (u < Brush::kHair) {
        const float strand = noise(v * 0.42f, u * 0.018f);
        const Color hair = mix(of(0xFF14262A), of(0xFF47666B), strand * 0.65f + std::max(0.0f, -side) * 0.35f);
        const Color paint = mix(of(0xFFE79A2E), of(0xFFFFE3A0), std::clamp(0.55f - side * 0.55f + (strand - 0.5f) * 0.35f, 0.0f, 1.0f));
        return mix(paint, hair, ease(-3, 3, u - 54 - 9 * (noise(v * 0.16f + 7, 3) - 0.5f) * 2));
    }
    if (u < Brush::kCollar) {
        const float shine = std::exp(-(side + 0.32f) * (side + 0.32f) * 9);
        Color c = mix(of(0xFF6F8A8C), of(0xFFF4FBF8), shine);
        c = mix(c, of(0xFF2B454B), 0.55f * std::max(0.0f, side));
        for (float g : {102.0f, 110.0f, 124.0f}) c = mix(c, of(0xFF2B454B), 0.55f * std::exp(-(u - g) * (u - g) / 3));
        return c;
    }
    const float shine = std::exp(-(side + 0.30f) * (side + 0.30f) * 14);
    return mix(mix(of(0xFFE9EFEB), of(0xFF9DB2B1), std::clamp(side * 0.9f + 0.1f, 0.0f, 1.0f)), of(0xFFFFFFFF), shine * 0.8f);
}

Image icon(const Image& room) {
    constexpr float kX = 232, kY = 262, kFace = 148, kRing = 187, kWide = 19;
    // The brush meets the ring at the lower right and leans to the side.
    const float at = 0.93f, tipX = kX + std::cos(at) * kRing - 15, tipY = kY + std::sin(at) * kRing + 12;
    const float ux = std::cos(-1.05f), uy = std::sin(-1.05f);
    Image im(512, 512);
    for (int y = 0; y < 512; y++)
        for (int x = 0; x < 512; x++) {
            const float px = float(x) + 0.5f, py = float(y) + 0.5f, dx = px - kX, dy = py - kY, far = std::hypot(dx, dy);
            Color c = of(room.row(180 + y)[96 + x]);
            c = mix(c, of(kTungsten), 0.10f * std::exp(-(far - kRing) * (far - kRing) / 2600));
            // The sitter.
            Color face = of(0xFF2A4A51);
            const float head = std::hypot(dx, dy + 42) - 54;
            const float bx = std::fabs(dx) - 14, by = dy - 134, body = std::hypot(std::max(bx, 0.0f), by) - 98;
            face = mix(face, of(kPaper), std::max(inside(head), inside(body)));
            c = mix(c, face, inside(far - kFace));
            // The ring is one stroke, from its dry beginning round to the brush.
            float turn = std::atan2(dy, dx) - at - 0.05f;
            while (turn < -0.15f) turn += 6.2831853f;  // 0 at the brush, growing towards where the line began
            const float back = turn / 4.7f, off = turn > 0 ? far - kRing - 2.5f * (noise(turn * 1.6f, 1) - 0.5f)
                                                         : std::hypot(px - kX - std::cos(at + 0.05f) * kRing, py - kY - std::sin(at + 0.05f) * kRing);
            if (back < 1.02f) {
                const float half = kWide * (0.62f + 0.38f * ease(1.0f, 0.55f, back)) + 2.2f * (noise(turn * 5, off > 0 ? 4 : 9) - 0.5f);
                const float strand = noise(off * 0.34f + 40, turn * 1.1f), dry = ease(0.52f, 1.0f, back);
                float a = inside(std::fabs(off) - half) * (1 - ease(-0.10f, 0.12f, dry * 1.02f - strand - 0.06f));
                a *= 1 - ease(0.0f, 0.05f, back - 0.965f + 0.045f * strand);
                const Color paint = mix(of(0xFFE79A2E), of(0xFFFFE6AC), std::clamp(0.62f - off / kWide * 0.34f + (strand - 0.5f) * 0.55f, 0.0f, 1.0f));
                c = mix(c, paint, a);
            }
            // The brush and its shadow.
            const auto brush = [&](float qx, float qy, float& u, float& v) { qx -= tipX; qy -= tipY; u = qx * ux + qy * uy; v = -qx * uy + qy * ux; };
            float u, v;
            brush(px - 5, py - 11, u, v);
            c = mix(c, of(0xFF0C181B), 0.42f * ease(13, -9, brushEdge(u, v)));
            brush(px, py, u, v);
            c = mix(c, brushColor(u, v), inside(brushEdge(u, v)));
            const auto to = [](float f) { return std::clamp(int(f + 0.5f), 0, 255); };
            im.row(y)[x] = argb(255, to(c.r), to(c.g), to(c.b));
        }
    return im;
}

}  // namespace

int main(int, char** argv) {
    const std::string to = argv[1];
    Pool pool(3);
    const ImagePtr room = paintRoom(pool);
    save(*room, to + "/pic1.png");
    save(icon(*room), to + "/icon0.png");
}
