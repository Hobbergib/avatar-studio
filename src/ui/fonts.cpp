#include <algorithm>
#include <cmath>
#include <cstring>
#include "../core/decode.h"
#include "draw.h"

#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#include "stb_truetype.h"
#pragma clang diagnostic pop

extern "C" const unsigned char font_title[], font_text[], font_bold[];

namespace av {

struct Fonts::Impl {
    static constexpr int kOwn = 3, kMost = 8;
    stbtt_fontinfo face[kMost];
    std::vector<std::string> paths;  // of fallbacks not read yet
    std::vector<std::vector<uint8_t>> files;
    int count = kOwn;

    bool readNext() {
        if (paths.empty() || count == kMost) return false;
        std::vector<uint8_t> data;
        if (readFile(paths[0], data, 40u << 20) && data.size() > 1024) {
            int off = stbtt_GetFontOffsetForIndex(data.data(), 0);
            if (off >= 0 && stbtt_InitFont(&face[count], data.data(), off)) {
                files.push_back(std::move(data));  // moving keeps the bytes in place
                count++;
            }
        }
        paths.erase(paths.begin());
        return true;
    }
    // Which fallback has this character? Changes f and g if one does.
    void findElsewhere(int cp, int& f, int& g) {
        for (int i = kOwn;; i++) {
            while (i >= count) if (!readNext()) return;
            if (int alt = stbtt_FindGlyphIndex(&face[i], cp)) { f = i; g = alt; return; }
        }
    }
    std::unordered_map<uint64_t, std::unique_ptr<Glyph>> glyphs;
    std::unordered_map<std::string, std::shared_ptr<Run>> runs;
    uint64_t frame = 0, nextId = 1;

    const Glyph* glyph(int f, int size, int index, float scale) {
        uint64_t key = (uint64_t(f) << 56) | (uint64_t(size) << 32) | uint32_t(index);
        auto& slot = glyphs[key];
        if (!slot) {
            slot.reset(new Glyph);
            Glyph& g = *slot;
            int adv, lsb, x0, y0, x1, y1;
            stbtt_GetGlyphHMetrics(&face[f], index, &adv, &lsb);
            g.advance = float(adv) * scale;
            stbtt_GetGlyphBitmapBox(&face[f], index, scale, scale, &x0, &y0, &x1, &y1);
            g.w = std::max(0, x1 - x0); g.h = std::max(0, y1 - y0); g.left = x0; g.top = y0;
            if (g.w && g.h) {
                g.a.resize(size_t(g.w) * g.h);
                stbtt_MakeGlyphBitmap(&face[f], g.a.data(), g.w, g.h, g.w, scale, scale, index);
            }
        }
        return slot.get();
    }
};

// Next code point; broken UTF-8 becomes U+FFFD.
static int nextChar(const std::string& s, size_t& i) {
    auto c = static_cast<unsigned char>(s[i++]);
    if (c < 0x80) return c;
    int n = c >= 0xF0 && c < 0xF8 ? 3 : c >= 0xE0 ? 2 : c >= 0xC2 ? 1 : 0;
    if (c >= 0xF8 || !n) return 0xFFFD;
    int v = c & (0x3F >> n);
    for (int k = 0; k < n; k++) {
        if (i >= s.size() || (static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) return 0xFFFD;
        v = (v << 6) | (static_cast<unsigned char>(s[i++]) & 0x3F);
    }
    return v;
}

Fonts::Fonts() : d_(new Impl) {
    const unsigned char* f[] = {font_title, font_text, font_bold};
    for (int i = 0; i < Impl::kOwn; i++) stbtt_InitFont(&d_->face[i], f[i], 0);
}
Fonts::~Fonts() = default;

void Fonts::setFallbacks(std::vector<std::string> paths) { d_->paths = std::move(paths); }

std::shared_ptr<const Run> Fonts::layout(Face face, int size, const std::string& s) {
    std::string key = s;
    key.push_back(char(face));
    key.push_back(char(size));
    auto& slot = d_->runs[key];
    if (!slot) {
        slot = std::make_shared<Run>();
        Run& r = *slot;
        r.id = d_->nextId++;
        r.top = 0; r.bottom = 0; r.left = 0; r.right = 0;
        float x = 0;
        int prev = 0, prevFace = -1;
        for (size_t i = 0; i < s.size();) {
            int cp = nextChar(s, i);
            if (cp < 32) cp = ' ';
            int f = int(face), g = stbtt_FindGlyphIndex(&d_->face[f], cp);
            if (!g) d_->findElsewhere(cp, f, g);
            float scale = stbtt_ScaleForPixelHeight(&d_->face[f], float(size) * 1.2f);
            if (prevFace == f && prev) x += scale * float(stbtt_GetGlyphKernAdvance(&d_->face[f], prev, g));
            const Glyph* gl = d_->glyph(f, size, g, scale);
            int px = int(std::lround(x));
            if (gl->w) {
                r.items.push_back({gl, px});
                r.left = std::min(r.left, px + gl->left);
                r.right = std::max(r.right, px + gl->left + gl->w);
                r.top = std::min(r.top, gl->top);
                r.bottom = std::max(r.bottom, gl->top + gl->h);
            }
            x += gl->advance;
            prev = g;
            prevFace = f;
        }
        r.width = int(std::ceil(x));
    }
    slot->used = d_->frame;
    return slot;
}

std::string Fonts::ellipsize(Face f, int size, const std::string& s, int maxWidth) {
    if (width(f, size, s) <= maxWidth) return s;
    std::vector<size_t> cuts;  // character boundaries
    for (size_t i = 0; i < s.size(); i++)
        if ((static_cast<unsigned char>(s[i]) & 0xC0) != 0x80) cuts.push_back(i);
    size_t lo = 0, hi = cuts.size();
    while (lo < hi) {
        size_t mid = (lo + hi + 1) / 2;
        size_t end = mid < cuts.size() ? cuts[mid] : s.size();
        if (width(f, size, s.substr(0, end) + "\xE2\x80\xA6") <= maxWidth) lo = mid;
        else hi = mid - 1;
    }
    size_t end = lo < cuts.size() ? cuts[lo] : s.size();
    while (end > 0 && s[end - 1] == ' ') end--;
    return s.substr(0, end) + "\xE2\x80\xA6";
}

std::vector<std::string> Fonts::wrap(Face f, int size, const std::string& s, int maxWidth) {
    std::vector<std::string> out;
    std::string line;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = s.size();
        std::string word = s.substr(i, j - i), tryLine = line.empty() ? word : line + " " + word;
        if (!line.empty() && width(f, size, tryLine) > maxWidth) { out.push_back(line); line = word; }
        else line = tryLine;
        i = j + 1;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

void Fonts::endFrame() {
    d_->frame++;
    if (d_->runs.size() < 600) return;
    for (auto it = d_->runs.begin(); it != d_->runs.end();)
        it = it->second->used + 120 < d_->frame ? d_->runs.erase(it) : std::next(it);
}

}  // namespace av
