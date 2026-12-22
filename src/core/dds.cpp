#include "dds.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#pragma clang diagnostic ignored "-Wmissing-field-initializers"
#define STB_DXT_IMPLEMENTATION
#define STB_DXT_STATIC
#include "stb_dxt.h"
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#define STBI_WRITE_NO_STDIO
#include "stb_image_write.h"
#pragma clang diagnostic pop

namespace av {
namespace {
void put32(std::vector<uint8_t>& v, size_t at, uint32_t x) {
    for (int i = 0; i < 4; i++) v[at + size_t(i)] = uint8_t(x >> (8 * i));
}
uint32_t get32(const std::vector<uint8_t>& v, size_t at) {
    return uint32_t(v[at]) | (uint32_t(v[at + 1]) << 8) | (uint32_t(v[at + 2]) << 16) | (uint32_t(v[at + 3]) << 24);
}
constexpr uint32_t kDxt5 = 0x35545844, kDxt1 = 0x31545844;

void decodeColors(const uint8_t* b, bool threeColor, Pixel* out) {
    int c0 = b[0] | (b[1] << 8), c1 = b[2] | (b[3] << 8);
    int r[4], g[4], bl[4], a[4] = {255, 255, 255, 255};
    auto split = [&](int c, int i) {
        int R = (c >> 11) & 31, G = (c >> 5) & 63, B = c & 31;
        r[i] = (R << 3) | (R >> 2); g[i] = (G << 2) | (G >> 4); bl[i] = (B << 3) | (B >> 2);
    };
    split(c0, 0);
    split(c1, 1);
    if (!threeColor || c0 > c1) {
        for (int i = 2; i < 4; i++) {
            int w0 = 4 - i, w1 = i - 1;
            r[i] = (r[0] * w0 + r[1] * w1) / 3; g[i] = (g[0] * w0 + g[1] * w1) / 3; bl[i] = (bl[0] * w0 + bl[1] * w1) / 3;
        }
    } else {
        r[2] = (r[0] + r[1]) / 2; g[2] = (g[0] + g[1]) / 2; bl[2] = (bl[0] + bl[1]) / 2;
        r[3] = g[3] = bl[3] = a[3] = 0;
    }
    uint32_t bits = uint32_t(b[4]) | (uint32_t(b[5]) << 8) | (uint32_t(b[6]) << 16) | (uint32_t(b[7]) << 24);
    for (int i = 0; i < 16; i++, bits >>= 2) { int k = bits & 3; out[i] = argb(a[k], r[k], g[k], bl[k]); }
}
}  // namespace

std::vector<uint8_t> encodeDds(const Image& img) {
    int w = (img.w + 3) & ~3, h = (img.h + 3) & ~3;
    std::vector<uint8_t> f(128 + size_t(w) * h, 0);
    put32(f, 0, 0x20534444);  // "DDS "
    put32(f, 4, 124);
    put32(f, 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x80000);  // caps, height, width, pixel format, linear size
    put32(f, 12, uint32_t(h));
    put32(f, 16, uint32_t(w));
    put32(f, 20, uint32_t(w * h));
    put32(f, 76, 32);
    put32(f, 80, 0x4);  // four-character code
    put32(f, 84, kDxt5);
    put32(f, 108, 0x1000);  // texture
    uint8_t* out = f.data() + 128;
    for (int by = 0; by < h; by += 4)
        for (int bx = 0; bx < w; bx += 4, out += 16) {
            uint8_t block[64];
            for (int i = 0; i < 16; i++) {
                Pixel p = img.row(std::min(by + i / 4, img.h - 1))[std::min(bx + i % 4, img.w - 1)];
                block[i * 4] = uint8_t(redOf(p)); block[i * 4 + 1] = uint8_t(greenOf(p));
                block[i * 4 + 2] = uint8_t(blueOf(p)); block[i * 4 + 3] = uint8_t(alphaOf(p));
            }
            stb_compress_dxt_block(out, block, 1, STB_DXT_HIGHQUAL);
        }
    return f;
}

bool decodeDds(const std::vector<uint8_t>& f, Image& out) {
    if (f.size() < 128 || get32(f, 0) != 0x20534444) return false;
    uint32_t h = get32(f, 12), w = get32(f, 16), code = get32(f, 84);
    if (!w || !h || w > 4096 || h > 4096) return false;
    size_t bw = (w + 3) / 4, bh = (h + 3) / 4;
    out = Image(int(w), int(h));
    if (code == kDxt5 || code == kDxt1) {
        size_t step = code == kDxt5 ? 16 : 8;
        if (f.size() < 128 + bw * bh * step) return false;
        const uint8_t* b = f.data() + 128;
        for (size_t by = 0; by < bh; by++)
            for (size_t bx = 0; bx < bw; bx++, b += step) {
                Pixel px[16];
                decodeColors(b + (step - 8), code == kDxt1, px);
                if (code == kDxt5) {
                    int a[8] = {b[0], b[1]};
                    for (int i = 2; i < 8; i++)
                        a[i] = a[0] > a[1] ? ((8 - i) * a[0] + (i - 1) * a[1]) / 7
                               : i < 6     ? ((6 - i) * a[0] + (i - 1) * a[1]) / 5
                                           : (i == 6 ? 0 : 255);
                    uint64_t bits = 0;
                    for (int i = 0; i < 6; i++) bits |= uint64_t(b[2 + i]) << (8 * i);
                    for (int i = 0; i < 16; i++, bits >>= 3) px[i] = (px[i] & 0xFFFFFF) | (uint32_t(a[bits & 7]) << 24);
                }
                for (size_t i = 0; i < 16; i++) {
                    size_t x = bx * 4 + i % 4, y = by * 4 + i / 4;
                    if (x < w && y < h) out.row(int(y))[x] = px[i];
                }
            }
    } else if ((get32(f, 80) & 0x40) && get32(f, 88) == 32) {
        if (f.size() < 128 + size_t(w) * h * 4) return false;
        bool rgba = get32(f, 92) == 0xFF;  // red in the first byte
        for (size_t i = 0; i < out.px.size(); i++) {
            const uint8_t* p = f.data() + 128 + i * 4;
            out.px[i] = rgba ? argb(p[3], p[0], p[1], p[2]) : argb(p[3], p[2], p[1], p[0]);
        }
    } else {
        return false;
    }
    out.updateOpaque();
    return true;
}

std::vector<uint8_t> encodePng(const Image& img) {
    std::vector<uint8_t> rgba(img.px.size() * 4);
    for (size_t i = 0; i < img.px.size(); i++) {
        Pixel p = img.px[i];
        rgba[i * 4] = uint8_t(redOf(p)); rgba[i * 4 + 1] = uint8_t(greenOf(p));
        rgba[i * 4 + 2] = uint8_t(blueOf(p)); rgba[i * 4 + 3] = uint8_t(alphaOf(p));
    }
    int n = 0;
    unsigned char* p = stbi_write_png_to_mem(rgba.data(), img.w * 4, img.w, img.h, 4, &n);
    std::vector<uint8_t> out;
    if (p) out.assign(p, p + n);
    free(p);
    return out;
}
}  // namespace av
