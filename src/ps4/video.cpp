#include "video.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <emmintrin.h>
#include <orbis/Sysmodule.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "../ui/layout.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "stb_easy_font.h"
#pragma clang diagnostic pop

namespace av {

constexpr size_t kAlign = 2 << 20;
constexpr size_t kFrame = (size_t(kScreenW) * kScreenH * 4 + kAlign - 1) & ~(kAlign - 1);

// The newest lines, if they don't all fit.
static void drawPlain(Pixel* out, const char* text) {
    constexpr int kScale = 3, kLine = 12 * kScale, kMargin = 60, kLines = (kScreenH - 2 * kMargin) / kLine;
    static char quads[64 * 2000];  // four corners of 16 bytes each
    std::fill_n(out, size_t(kScreenW) * kScreenH, kInk);
    int lines = 1;
    for (const char* p = text; *p; p++) lines += *p == '\n' && p[1];
    for (int i = 0, y = kMargin; *text; i++) {
        const char* end = strchr(text, '\n');
        const size_t length = end ? size_t(end - text) : strlen(text);
        if (i >= lines - kLines && y + kLine <= kScreenH - kMargin) {
            char line[112];
            const size_t n = std::min(length, sizeof line - 1);
            for (size_t k = 0; k < n; k++) line[k] = text[k] >= 32 && text[k] < 127 ? text[k] : '?';
            line[n] = 0;
            const int count = stb_easy_font_print(0, 0, line, nullptr, quads, sizeof quads);
            for (int q = 0; q < count; q++) {
                float c[10];  // the first corner's x and y, and from 8 on the opposite one's
                memcpy(c, quads + q * 64, sizeof c);
                const int left = kMargin + int(c[0]) * kScale, right = std::min(kMargin + int(c[8]) * kScale, kScreenW);
                for (int row = y + int(c[1]) * kScale; row < y + int(c[9]) * kScale; row++)
                    for (int x = left; x < right; x++) out[size_t(row) * kScreenW + size_t(x)] = kPaper;
            }
            y += kLine;
        }
        text += length + (end ? 1 : 0);
    }
    _mm_sfence();
}

void Video::showText(const char* text) {
    if (frozen_ || !buffers_[1]) return;
    waitForTurn();
    drawPlain(buffers_[next_], text);
    stale_[next_].assign(stale_[next_].size(), true);
    flip();
}

void Video::drawOver(const char* text) {
    frozen_ = true;
    if (!buffers_[1]) return;
    for (Pixel* b : buffers_) drawPlain(b, text);
    if (shown()) flip();  // in case neither buffer was on the TV yet; never waits
}

bool Video::open(std::string* problem, void (*say)(const std::string&)) {
    const auto failed = [&](const char* call, int code) {
        char hex[16];
        snprintf(hex, sizeof hex, " 0x%08x", unsigned(code));
        if (problem) *problem = std::string(call) + hex;
        return false;
    };
    const auto step = [&](const char* s) { if (say) say(s); };
    // The console loads system libraries by itself for games only. This app is
    // packaged as a non-game one, and there the first call into a library that
    // isn't loaded ends the app.
    const auto loaded = int(sceSysmoduleLoadModuleInternal(ORBIS_SYSMODULE_INTERNAL_VIDEO_OUT));
    if (loaded < 0) return failed("loading libSceVideoOut", loaded);
    step("display library loaded. Next: open the display");
    handle_ = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, nullptr);
    if (handle_ < 0) return failed("sceVideoOutOpen", handle_);
    step("display opened. Next: its memory");
    OrbisKernelEqueue q;
    int code = sceKernelCreateEqueue(&q, "avatar studio");
    if (code < 0) return failed("sceKernelCreateEqueue", code);
    events_ = q;
    sceVideoOutAddFlipEvent(q, handle_, nullptr);

    off_t physical = 0;
    void* at = nullptr;
    code = sceKernelAllocateDirectMemory(0, off_t(sceKernelGetDirectMemorySize()), kFrame * 2, kAlign, 3 /* write-combined */, &physical);
    if (code != 0) return failed("sceKernelAllocateDirectMemory", code);
    code = sceKernelMapDirectMemory(&at, kFrame * 2, 0x33 /* CPU and GPU, read and write */, 0, physical, kAlign);
    if (code != 0) return failed("sceKernelMapDirectMemory", code);
    for (int i = 0; i < 2; i++) {
        buffers_[i] = reinterpret_cast<Pixel*>(static_cast<char*>(at) + kFrame * size_t(i));
        stale_[i].assign(size_t(Renderer::kCols * Renderer::kRows), true);
    }
    step("display memory ready. Next: use it");
    OrbisVideoOutBufferAttribute attr = {};
    sceVideoOutSetBufferAttribute(&attr, 0x80000000 /* 8-bit sRGB */, 1 /* linear */, 0 /* 16:9 */, kScreenW, kScreenH, kScreenW);
    void* list[2] = {buffers_[0], buffers_[1]};
    code = sceVideoOutRegisterBuffers(handle_, 0, list, 2, &attr);
    if (code < 0) return failed("sceVideoOutRegisterBuffers", code);
    sceVideoOutSetFlipRate(handle_, 0);  // every refresh
    return true;
}

bool Video::shown() {
    if (!frame_) return true;
    OrbisVideoOutFlipStatus s;
    sceVideoOutGetFlipStatus(handle_, &s);
    return s.flipArg >= frame_;
}

void Video::waitForTurn() {
    while (!shown()) {
        OrbisKernelEvent e;
        int n = 0;
        OrbisKernelUseconds limit = 100000;  // look again now and then, in case an event was missed
        sceKernelWaitEqueue(events_, &e, 1, &n, &limit);
    }
}

void Video::show(const Pixel* canvas, const std::vector<int>& changed, Pool& pool) {
    if (frozen_) return;
    for (int t : changed) stale_[0][size_t(t)] = stale_[1][size_t(t)] = true;
    waitForTurn();
    work_.clear();
    for (size_t t = 0; t < stale_[next_].size(); t++)
        if (stale_[next_][t]) { work_.push_back(int(t)); stale_[next_][t] = false; }
    Pixel* out = buffers_[next_];
    pool.run(int(work_.size()), [&](int i) {
        // Tiles are 512 bytes wide, so every row starts on a 16-byte boundary.
        const Rect r = Renderer::tileRect(work_[size_t(i)]);
        for (int y = r.y; y < r.bottom(); y++) {
            const size_t at = size_t(y) * kScreenW + size_t(r.x);
            for (int x = 0; x < r.w; x += 4)
                _mm_stream_si128(reinterpret_cast<__m128i*>(out + at + x), _mm_loadu_si128(reinterpret_cast<const __m128i*>(canvas + at + x)));
        }
        _mm_sfence();
    });
    flip();
}

void Video::flip() {
    frame_++;
    sceVideoOutSubmitFlip(handle_, next_, ORBIS_VIDEO_OUT_FLIP_VSYNC, frame_);
    next_ ^= 1;
}

}  // namespace av
