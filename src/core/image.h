// Pixel containers shared by the decoder, the editor and the UI.
#pragma once
#include <atomic>
#include <cstdint>
#include <memory>
#include <vector>

namespace av {

// 0xAARRGGBB with straight (not premultiplied) alpha.
using Pixel = uint32_t;

inline Pixel argb(int a, int r, int g, int b) {
    return (uint32_t(a) << 24) | (uint32_t(r) << 16) | (uint32_t(g) << 8) | uint32_t(b);
}
inline int alphaOf(Pixel p) { return int(p >> 24); }
inline int redOf(Pixel p) { return int((p >> 16) & 255); }
inline int greenOf(Pixel p) { return int((p >> 8) & 255); }
inline int blueOf(Pixel p) { return int(p & 255); }

struct Rect {
    int x = 0, y = 0, w = 0, h = 0;
    int right() const { return x + w; }
    int bottom() const { return y + h; }
    bool empty() const { return w <= 0 || h <= 0; }
    Rect inset(int d) const { return {x + d, y + d, w - 2 * d, h - 2 * d}; }
};
Rect intersect(const Rect& a, const Rect& b);
Rect unite(const Rect& a, const Rect& b);  // the smallest one around both

struct Image {
    int w = 0, h = 0;
    bool opaque = true;   // every pixel has alpha 255
    uint64_t id = 0;      // unique per set of pixels; lets the renderer spot changes
    std::vector<Pixel> px;

    Image() = default;
    Image(int w_, int h_, Pixel fill = 0) : w(w_), h(h_), px(size_t(w_) * size_t(h_), fill) { touch(); }

    Pixel* row(int y) { return px.data() + size_t(y) * size_t(w); }
    const Pixel* row(int y) const { return px.data() + size_t(y) * size_t(w); }
    bool empty() const { return px.empty(); }
    void touch() {
        static std::atomic<uint64_t> next{1};
        id = next++;
    }
    void updateOpaque() {
        opaque = true;
        for (Pixel p : px)
            if ((p >> 24) != 255) { opaque = false; return; }
    }
};
using ImagePtr = std::shared_ptr<const Image>;

// Halves an image with a 2x2 box filter that weighs colour by alpha.
Image halve(const Image& src);
// High quality resize to exactly w x h.
Image resize(const Image& src, int w, int h);
// Rows [from, to) of a square picture at twice its size, without steps.
void enlarge(const Pixel* src, int side, int from, int to, Pixel* out);
// Fills a w x h image, cropping whatever sticks out.
Image coverCrop(const Image& src, int w, int h);

}  // namespace av
